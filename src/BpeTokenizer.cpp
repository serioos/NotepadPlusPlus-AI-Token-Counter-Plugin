#include "BpeTokenizer.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <limits>
#include <queue>

#ifdef TOKENCOUNT_USE_PCRE2
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#endif

namespace tokencount {

namespace {

// Exact regex patterns from openai/tiktoken (tiktoken_ext/openai_public.py)
constexpr const char* kO200kPattern =
    R"([^\r\n\p{L}\p{N}]?[\p{Lu}\p{Lt}\p{Lm}\p{Lo}\p{M}]*[\p{Ll}\p{Lm}\p{Lo}\p{M}]+(?i:'s|'t|'re|'ve|'m|'ll|'d)?)"
    R"(|[^\r\n\p{L}\p{N}]?[\p{Lu}\p{Lt}\p{Lm}\p{Lo}\p{M}]+[\p{Ll}\p{Lm}\p{Lo}\p{M}]*(?i:'s|'t|'re|'ve|'m|'ll|'d)?)"
    R"(|\p{N}{1,3})"
    R"(| ?[^\s\p{L}\p{N}]+[\r\n/]*)"
    R"(|\s*[\r\n]+)"
    R"(|\s+(?!\S))"
    R"(|\s+)";

// Optimized possessive pattern from openai/tiktoken (prevents catastrophic backtracking)
constexpr const char* kCl100kPattern =
    R"('(?i:[sdmt]|ll|ve|re)|[^\r\n\p{L}\p{N}]?+\p{L}++|\p{N}{1,3}+| ?[^\s\p{L}\p{N}]++[\r\n]*+|\s++$|\s*[\r\n]|\s+(?!\S)|\s)";

constexpr EncodingInfo kEncodings[] = {
    {
        Encoding::O200K_BASE,
        "o200k_base",
        "o200k",
        "o200k_base (GPT-4o / GPT-4.1 / o1 / o3 / o4-mini)",
        "o200k_base.tiktoken",
        kO200kPattern
    },
    {
        Encoding::CL100K_BASE,
        "cl100k_base",
        "cl100k",
        "cl100k_base (GPT-4 / GPT-3.5)",
        "cl100k_base.tiktoken",
        kCl100kPattern
    }
};

constexpr std::array<int8_t, 256> makeBase64Table() {
    std::array<int8_t, 256> table{};
    for (auto& v : table) {
        v = -1;
    }
    for (int i = 'A'; i <= 'Z'; ++i) table[static_cast<size_t>(i)] = static_cast<int8_t>(i - 'A');
    for (int i = 'a'; i <= 'z'; ++i) table[static_cast<size_t>(i)] = static_cast<int8_t>(26 + (i - 'a'));
    for (int i = '0'; i <= '9'; ++i) table[static_cast<size_t>(i)] = static_cast<int8_t>(52 + (i - '0'));
    table[static_cast<size_t>('+')] = 62;
    table[static_cast<size_t>('/')] = 63;
    return table;
}

constexpr auto kBase64Table = makeBase64Table();

std::atomic<uint64_t> gNextTokenizerInstanceId{1};

// Lock-free thread-local cache with incremental eviction (avoids per-piece mutex contention & full-clear cliffs)
struct ThreadLocalPieceCache {
    struct Entry {
        std::string key;
        size_t count = 0;
    };

    static constexpr size_t kTableSize = 16384; // Power of 2 direct-mapped cache
    static constexpr size_t kMask = kTableSize - 1;

    uint64_t instanceId = 0;
    uint64_t loadGeneration = 0;
    std::vector<Entry> slots;

    void ensureSynced(uint64_t instId, uint64_t loadGen) {
        if (instanceId != instId || loadGeneration != loadGen || slots.size() != kTableSize) {
            instanceId = instId;
            loadGeneration = loadGen;
            slots.assign(kTableSize, Entry{});
        }
    }

    static size_t slotIndex(std::string_view piece) noexcept {
        return std::hash<std::string_view>{}(piece) & kMask;
    }

    bool lookup(uint64_t instId, uint64_t loadGen, std::string_view piece, size_t& outCount) {
        ensureSynced(instId, loadGen);
        const Entry& e = slots[slotIndex(piece)];
        if (!e.key.empty() && e.key == piece) {
            outCount = e.count;
            return true;
        }
        return false;
    }

    void insert(uint64_t instId, uint64_t loadGen, std::string_view piece, size_t count) {
        ensureSynced(instId, loadGen);
        Entry& e = slots[slotIndex(piece)];
        e.key.assign(piece.data(), piece.size());
        e.count = count;
    }
};

thread_local ThreadLocalPieceCache gThreadPieceCache;

} // namespace

const EncodingInfo& getEncodingInfo(Encoding enc) {
    return kEncodings[static_cast<size_t>(enc) < 2 ? static_cast<size_t>(enc) : 0];
}

bool base64Decode(std::string_view input, std::string& output) {
    output.clear();
    if (input.empty()) {
        return true;
    }
    if (input.size() % 4 != 0) {
        return false;
    }
    output.reserve((input.size() / 4) * 3);

    for (size_t i = 0; i < input.size(); i += 4) {
        const unsigned char c0 = static_cast<unsigned char>(input[i]);
        const unsigned char c1 = static_cast<unsigned char>(input[i + 1]);
        const unsigned char c2 = static_cast<unsigned char>(input[i + 2]);
        const unsigned char c3 = static_cast<unsigned char>(input[i + 3]);

        const int8_t v0 = kBase64Table[c0];
        const int8_t v1 = kBase64Table[c1];
        if (v0 < 0 || v1 < 0) {
            return false;
        }

        const bool pad2 = (c2 == '=');
        const bool pad3 = (c3 == '=');
        if ((pad2 || pad3) && (i + 4 < input.size())) {
            return false; // Padding is only legal in the final 4-char quantum
        }
        if (pad2 && !pad3) {
            return false;
        }

        const int8_t v2 = pad2 ? 0 : kBase64Table[c2];
        const int8_t v3 = pad3 ? 0 : kBase64Table[c3];
        if ((!pad2 && v2 < 0) || (!pad3 && v3 < 0)) {
            return false;
        }

        const uint32_t triple = (static_cast<uint32_t>(v0) << 18) |
                                (static_cast<uint32_t>(v1) << 12) |
                                (static_cast<uint32_t>(v2) << 6) |
                                static_cast<uint32_t>(v3);

        output.push_back(static_cast<char>((triple >> 16) & 0xFF));
        if (!pad2) {
            output.push_back(static_cast<char>((triple >> 8) & 0xFF));
        }
        if (!pad3) {
            output.push_back(static_cast<char>(triple & 0xFF));
        }
    }
    return true;
}

Utf8Inspection inspectUtf8(std::string_view text) {
    Utf8Inspection result{};
    const unsigned char* s = reinterpret_cast<const unsigned char*>(text.data());
    const size_t n = text.size();
    size_t i = 0;

    while (i < n) {
        const unsigned char c = s[i];
        if (c <= 0x7F) {
            ++i;
            ++result.codePoints;
        } else if (c >= 0xC2 && c <= 0xDF) {
            if (i + 1 < n && (s[i + 1] & 0xC0) == 0x80) {
                i += 2;
            } else {
                result.valid = false;
                ++i;
            }
            ++result.codePoints;
        } else if (c == 0xE0) {
            if (i + 2 < n && s[i + 1] >= 0xA0 && s[i + 1] <= 0xBF && (s[i + 2] & 0xC0) == 0x80) {
                i += 3;
            } else {
                result.valid = false;
                ++i;
            }
            ++result.codePoints;
        } else if ((c >= 0xE1 && c <= 0xEC) || (c >= 0xEE && c <= 0xEF)) {
            if (i + 2 < n && (s[i + 1] & 0xC0) == 0x80 && (s[i + 2] & 0xC0) == 0x80) {
                i += 3;
            } else {
                result.valid = false;
                ++i;
            }
            ++result.codePoints;
        } else if (c == 0xED) {
            if (i + 2 < n && s[i + 1] >= 0x80 && s[i + 1] <= 0x9F && (s[i + 2] & 0xC0) == 0x80) {
                i += 3;
            } else {
                result.valid = false;
                ++i;
            }
            ++result.codePoints;
        } else if (c == 0xF0) {
            if (i + 3 < n && s[i + 1] >= 0x90 && s[i + 1] <= 0xBF &&
                (s[i + 2] & 0xC0) == 0x80 && (s[i + 3] & 0xC0) == 0x80) {
                i += 4;
            } else {
                result.valid = false;
                ++i;
            }
            ++result.codePoints;
        } else if (c >= 0xF1 && c <= 0xF3) {
            if (i + 3 < n && (s[i + 1] & 0xC0) == 0x80 &&
                (s[i + 2] & 0xC0) == 0x80 && (s[i + 3] & 0xC0) == 0x80) {
                i += 4;
            } else {
                result.valid = false;
                ++i;
            }
            ++result.codePoints;
        } else if (c == 0xF4) {
            if (i + 3 < n && s[i + 1] >= 0x80 && s[i + 1] <= 0x8F &&
                (s[i + 2] & 0xC0) == 0x80 && (s[i + 3] & 0xC0) == 0x80) {
                i += 4;
            } else {
                result.valid = false;
                ++i;
            }
            ++result.codePoints;
        } else {
            result.valid = false;
            ++i;
            ++result.codePoints;
        }
    }
    return result;
}

size_t countUtf8CodePoints(std::string_view text) {
    return inspectUtf8(text).codePoints;
}

bool isValidUtf8(std::string_view text) {
    return inspectUtf8(text).valid;
}

struct BpeTokenizer::RegexImpl {
#ifdef TOKENCOUNT_USE_PCRE2
    pcre2_code* code = nullptr;
    bool jitCompiled = false;
    ~RegexImpl() {
        if (code) {
            pcre2_code_free(code);
        }
    }
#endif
};

BpeTokenizer::BpeTokenizer()
    : instanceId_(gNextTokenizerInstanceId.fetch_add(1, std::memory_order_relaxed)) {}

BpeTokenizer::~BpeTokenizer() = default;

std::unique_ptr<BpeTokenizer::RegexImpl> BpeTokenizer::compileRegex(const char* pattern, std::string* errorOut) {
    auto impl = std::make_unique<RegexImpl>();
#ifdef TOKENCOUNT_USE_PCRE2
    int errorCode = 0;
    PCRE2_SIZE errorOffset = 0;
    const uint32_t options = PCRE2_UTF | PCRE2_UCP | PCRE2_MATCH_INVALID_UTF;
    impl->code = pcre2_compile(
        reinterpret_cast<PCRE2_SPTR>(pattern),
        PCRE2_ZERO_TERMINATED,
        options,
        &errorCode,
        &errorOffset,
        nullptr);
    if (!impl->code) {
        if (errorOut) {
            PCRE2_UCHAR buffer[256];
            pcre2_get_error_message(errorCode, buffer, sizeof(buffer));
            *errorOut = "PCRE2 compile error at offset " + std::to_string(errorOffset) + ": " +
                        reinterpret_cast<const char*>(buffer);
        }
        return nullptr;
    }
    // Enable JIT compilation when supported by the target architecture (non-fatal if unavailable)
    impl->jitCompiled = (pcre2_jit_compile(impl->code, PCRE2_JIT_COMPLETE) == 0);
#else
    (void)pattern;
    (void)errorOut;
#endif
    return impl;
}

bool BpeTokenizer::loadFromFile(Encoding enc, const std::filesystem::path& filePath, std::string* errorOut) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) {
        if (errorOut) {
            *errorOut = "Could not open encoding file: " + filePath.string();
        }
        return false;
    }

    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size < 0) {
        if (errorOut) {
            *errorOut = "Could not read encoding file size.";
        }
        return false;
    }
    std::string content(static_cast<size_t>(size), '\0');
    in.seekg(0, std::ios::beg);
    if (size > 0 && !in.read(content.data(), size)) {
        if (errorOut) {
            *errorOut = "Failed while reading encoding file.";
        }
        return false;
    }

    return loadFromStreamData(enc, content, errorOut);
}

bool BpeTokenizer::loadFromStreamData(Encoding enc, std::string_view data, std::string* errorOut) {
    const auto& info = getEncodingInfo(enc);
    auto newRegex = compileRegex(info.regexPattern, errorOut);
    if (!newRegex) {
        return false;
    }

    struct RawEntry {
        size_t offset;
        size_t length;
        uint32_t rank;
    };

    const size_t expectedVocab = (enc == Encoding::O200K_BASE) ? 205000 : 105000;
    std::string newArena;
    newArena.reserve(data.size() / 2);
    std::vector<RawEntry> entries;
    entries.reserve(expectedVocab);

    size_t pos = 0;
    std::string decodedToken;
    while (pos < data.size()) {
        size_t lineEnd = data.find('\n', pos);
        if (lineEnd == std::string_view::npos) {
            lineEnd = data.size();
        }
        std::string_view line = data.substr(pos, lineEnd - pos);
        pos = (lineEnd < data.size()) ? lineEnd + 1 : data.size();

        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line.empty()) {
            continue;
        }

        const size_t spacePos = line.find(' ');
        if (spacePos == std::string_view::npos || spacePos == 0 || spacePos + 1 >= line.size()) {
            if (errorOut) {
                *errorOut = "Malformed line in .tiktoken vocabulary file.";
            }
            return false;
        }

        const std::string_view b64 = line.substr(0, spacePos);
        const std::string_view rankStr = line.substr(spacePos + 1);

        if (!base64Decode(b64, decodedToken)) {
            if (errorOut) {
                *errorOut = "Invalid Base64 token in .tiktoken vocabulary file.";
            }
            return false;
        }

        uint32_t rank = 0;
        const auto res = std::from_chars(rankStr.data(), rankStr.data() + rankStr.size(), rank);
        if (res.ec != std::errc{} || res.ptr != rankStr.data() + rankStr.size()) {
            if (errorOut) {
                *errorOut = "Invalid rank integer in .tiktoken vocabulary file.";
            }
            return false;
        }

        const size_t offset = newArena.size();
        newArena.append(decodedToken);
        entries.push_back({offset, decodedToken.size(), rank});
    }

    if (entries.empty()) {
        if (errorOut) {
            *errorOut = "Vocabulary file is empty.";
        }
        return false;
    }

    // Finalize arena before constructing string_view keys so pointers remain stable.
    newArena.shrink_to_fit();
    std::unordered_map<std::string_view, uint32_t> newRanks;
    newRanks.reserve(entries.size());
    const char* arenaBase = newArena.data();
    for (const auto& entry : entries) {
        newRanks.emplace(std::string_view(arenaBase + entry.offset, entry.length), entry.rank);
    }

    // Commit all state atomically after validation succeeds.
    vocabArena_ = std::move(newArena);
    ranks_ = std::move(newRanks);
    regex_ = std::move(newRegex);
    encoding_ = enc;
    loaded_ = true;
    ++loadGeneration_;
    return true;
}

template <typename Callback>
bool BpeTokenizer::forEachPiece(
    std::string_view text,
    bool validUtf8,
    Callback&& cb,
    const CancelCallback& shouldCancel) const {
    if (text.empty()) {
        return true;
    }

    size_t pieceCounter = 0;
    auto checkCancel = [&]() -> bool {
        return shouldCancel && ((++pieceCounter & 0xFFF) == 0) && shouldCancel();
    };

#ifdef TOKENCOUNT_USE_PCRE2
    if (regex_ && regex_->code) {
        pcre2_match_data* matchData = pcre2_match_data_create_from_pattern(regex_->code, nullptr);
        if (!matchData) {
            cb(text);
            return true;
        }

        const PCRE2_SPTR ptr = reinterpret_cast<PCRE2_SPTR>(text.data());
        const PCRE2_SIZE len = text.size();
        const uint32_t matchOpts = validUtf8 ? PCRE2_NO_UTF_CHECK : 0;
        PCRE2_SIZE offset = 0;
        bool cancelled = false;

        while (offset < len) {
            if (checkCancel()) {
                cancelled = true;
                break;
            }

            const int rc = (regex_->jitCompiled && validUtf8)
                ? pcre2_jit_match(regex_->code, ptr, len, offset, matchOpts, matchData, nullptr)
                : pcre2_match(regex_->code, ptr, len, offset, matchOpts, matchData, nullptr);

            if (rc < 0) {
                if (rc == PCRE2_ERROR_NOMATCH) {
                    // No more matches; consume remaining bytes in bounded chunks.
                    constexpr size_t kFallbackChunk = 256;
                    while (offset < len) {
                        if (checkCancel()) {
                            cancelled = true;
                            break;
                        }
                        const size_t chunkLen = std::min(kFallbackChunk, len - offset);
                        cb(text.substr(offset, chunkLen));
                        offset += chunkLen;
                    }
                    break;
                }
                // Match/depth limit or unexpected PCRE2 error: emit a bounded chunk and advance safely
                // rather than feeding the entire remaining document into BPE as one giant piece.
                constexpr size_t kErrorChunk = 256;
                const size_t chunkLen = std::min(kErrorChunk, len - offset);
                cb(text.substr(offset, chunkLen));
                offset += chunkLen;
                continue;
            }

            const PCRE2_SIZE* ovector = pcre2_get_ovector_pointer(matchData);
            const PCRE2_SIZE start = ovector[0];
            const PCRE2_SIZE end = ovector[1];

            if (start > offset) {
                cb(text.substr(offset, start - offset));
            }
            if (end > start) {
                cb(text.substr(start, end - start));
                offset = end;
            } else {
                // Safeguard against zero-length match infinite loop
                cb(text.substr(offset, 1));
                offset += 1;
            }
        }

        pcre2_match_data_free(matchData);
        return !cancelled;
    }
#else
    (void)validUtf8;
#endif

    // Fallback splitter (only used when built without PCRE2, e.g., minimal local unit tests)
    size_t i = 0;
    while (i < text.size()) {
        if (checkCancel()) {
            return false;
        }
        size_t j = i + 1;
        while (j < text.size() && text[j] != ' ' && text[j] != '\n' && text[j] != '\r') {
            ++j;
        }
        cb(text.substr(i, j - i));
        i = j;
    }
    return true;
}

void BpeTokenizer::mergePieceBounds(std::string_view piece, std::vector<size_t>& outStarts) const {
    outStarts.clear();
    const size_t n = piece.size();
    if (n == 0) {
        return;
    }

    constexpr uint32_t kMaxRank = std::numeric_limits<uint32_t>::max();
    auto getRank = [&](size_t start, size_t end) -> uint32_t {
        auto it = ranks_.find(piece.substr(start, end - start));
        return (it != ranks_.end()) ? it->second : kMaxRank;
    };

    // Fast stack-allocated path for typical pieces (<= 64 bytes): zero heap allocations during merging.
    constexpr size_t kSmallPieceThreshold = 64;
    if (n <= kSmallPieceThreshold) {
        struct Part {
            size_t start;
            uint32_t rank;
        };
        std::array<Part, kSmallPieceThreshold + 1> parts{};
        size_t count = n + 1;
        for (size_t i = 0; i < n; ++i) {
            parts[i] = {i, (i + 2 <= n) ? getRank(i, i + 2) : kMaxRank};
        }
        parts[n] = {n, kMaxRank};

        while (count > 2) {
            uint32_t minRank = kMaxRank;
            size_t minIdx = 0;
            const size_t limit = count - 2;
            for (size_t i = 0; i < limit; ++i) {
                if (parts[i].rank < minRank) {
                    minRank = parts[i].rank;
                    minIdx = i;
                }
            }
            if (minRank == kMaxRank) {
                break;
            }

            // Erase parts[minIdx + 1]
            for (size_t i = minIdx + 1; i + 1 < count; ++i) {
                parts[i] = parts[i + 1];
            }
            --count;

            if (minIdx + 2 < count) {
                parts[minIdx].rank = getRank(parts[minIdx].start, parts[minIdx + 2].start);
            } else {
                parts[minIdx].rank = kMaxRank;
            }
            if (minIdx > 0) {
                if (minIdx + 1 < count) {
                    parts[minIdx - 1].rank = getRank(parts[minIdx - 1].start, parts[minIdx + 1].start);
                } else {
                    parts[minIdx - 1].rank = kMaxRank;
                }
            }
        }

        outStarts.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            outStarts.push_back(parts[i].start);
        }
        return;
    }

    // O(N log N) doubly-linked list + min-heap path for long pieces (> 64 bytes)
    constexpr size_t kNone = std::numeric_limits<size_t>::max();
    std::vector<size_t> prev(n + 1, kNone);
    std::vector<size_t> next(n + 1, kNone);
    std::vector<uint32_t> rank(n + 1, kMaxRank);
    std::vector<uint8_t> alive(n + 1, 1);

    struct HeapEntry {
        uint32_t rank;
        size_t idx;
        bool operator>(const HeapEntry& other) const noexcept {
            if (rank != other.rank) return rank > other.rank;
            return idx > other.idx;
        }
    };
    std::priority_queue<HeapEntry, std::vector<HeapEntry>, std::greater<HeapEntry>> heap;

    for (size_t i = 0; i <= n; ++i) {
        if (i > 0) prev[i] = i - 1;
        if (i < n) next[i] = i + 1;
    }
    for (size_t i = 0; i + 1 < n; ++i) {
        const uint32_t r = getRank(i, i + 2);
        rank[i] = r;
        if (r != kMaxRank) {
            heap.push({r, i});
        }
    }

    while (!heap.empty()) {
        const auto top = heap.top();
        heap.pop();

        const size_t i = top.idx;
        if (!alive[i] || rank[i] != top.rank) {
            continue;
        }
        const size_t j = next[i];
        if (j >= n || !alive[j]) {
            continue;
        }
        const size_t k = next[j]; // Sentinel n is always alive and has next[n] == kNone

        // Merge [i, j) and [j, k) by removing node j
        alive[j] = 0;
        next[i] = k;
        prev[k] = i;

        // Recompute rank at i (pair [i, k) + [k, next[k]))
        const size_t kk = next[k];
        if (kk != kNone) {
            const uint32_t newRank = getRank(i, kk);
            rank[i] = newRank;
            if (newRank != kMaxRank) {
                heap.push({newRank, i});
            }
        } else {
            rank[i] = kMaxRank;
        }

        // Recompute rank at prev[i] (pair [prev[i], i) + [i, k))
        const size_t p = prev[i];
        if (p != kNone) {
            const uint32_t newRank = getRank(p, k);
            rank[p] = newRank;
            if (newRank != kMaxRank) {
                heap.push({newRank, p});
            }
        }
    }

    for (size_t cur = 0; cur != kNone; cur = next[cur]) {
        outStarts.push_back(cur);
    }
}

size_t BpeTokenizer::countPieceTokensUncached(std::string_view piece) const {
    std::vector<size_t> starts;
    mergePieceBounds(piece, starts);
    size_t count = 0;
    for (size_t i = 0; i + 1 < starts.size(); ++i) {
        const std::string_view tokenSlice = piece.substr(starts[i], starts[i + 1] - starts[i]);
        if (ranks_.find(tokenSlice) != ranks_.end()) {
            ++count;
        }
    }
    return count;
}

size_t BpeTokenizer::countPieceTokens(std::string_view piece) const {
    if (piece.empty()) {
        return 0;
    }
    if (ranks_.find(piece) != ranks_.end()) {
        return 1;
    }
    if (piece.size() == 1) {
        return 0; // Single byte not in vocab (consistent with encodePiece)
    }

    size_t cached = 0;
    if (piece.size() <= 64 && gThreadPieceCache.lookup(instanceId_, loadGeneration_, piece, cached)) {
        return cached;
    }

    const size_t count = countPieceTokensUncached(piece);

    if (piece.size() <= 64) {
        gThreadPieceCache.insert(instanceId_, loadGeneration_, piece, count);
    }

    return count;
}

void BpeTokenizer::encodePiece(std::string_view piece, std::vector<uint32_t>& outTokens) const {
    if (piece.empty()) {
        return;
    }
    auto direct = ranks_.find(piece);
    if (direct != ranks_.end()) {
        outTokens.push_back(direct->second);
        return;
    }
    if (piece.size() == 1) {
        return;
    }

    std::vector<size_t> starts;
    mergePieceBounds(piece, starts);
    for (size_t i = 0; i + 1 < starts.size(); ++i) {
        const std::string_view tokenSlice = piece.substr(starts[i], starts[i + 1] - starts[i]);
        auto it = ranks_.find(tokenSlice);
        if (it != ranks_.end()) {
            outTokens.push_back(it->second);
        }
    }
}

size_t BpeTokenizer::countTokens(std::string_view text) const {
    if (!loaded_ || text.empty()) {
        return 0;
    }
    const bool validUtf8 = isValidUtf8(text);
    size_t total = 0;
    forEachPiece(text, validUtf8, [&](std::string_view piece) {
        total += countPieceTokens(piece);
    }, {});
    return total;
}

std::vector<uint32_t> BpeTokenizer::encodeOrdinary(std::string_view text) const {
    std::vector<uint32_t> tokens;
    if (!loaded_ || text.empty()) {
        return tokens;
    }
    const bool validUtf8 = isValidUtf8(text);
    tokens.reserve(text.size() / 4 + 1);
    forEachPiece(text, validUtf8, [&](std::string_view piece) {
        encodePiece(piece, tokens);
    }, {});
    return tokens;
}

bool BpeTokenizer::analyze(std::string_view text, TokenStats& outStats, const CancelCallback& shouldCancel) const {
    outStats = {};
    outStats.bytes = text.size();
    if (text.empty()) {
        return true;
    }

    const Utf8Inspection utf8 = inspectUtf8(text);
    outStats.characters = utf8.codePoints;

    if (!loaded_) {
        return true;
    }

    size_t total = 0;
    const bool completed = forEachPiece(text, utf8.valid, [&](std::string_view piece) {
        total += countPieceTokens(piece);
    }, shouldCancel);

    if (!completed) {
        return false;
    }
    outStats.tokens = total;
    return true;
}

TokenStats BpeTokenizer::analyze(std::string_view text) const {
    TokenStats stats{};
    analyze(text, stats, {});
    return stats;
}

} // namespace tokencount
