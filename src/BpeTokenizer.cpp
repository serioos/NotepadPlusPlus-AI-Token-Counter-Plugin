#include "BpeTokenizer.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <limits>
#include <sstream>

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

constexpr const char* kCl100kPattern =
    R"((?i:'s|'t|'re|'ve|'m|'ll|'d)|[^\r\n\p{L}\p{N}]?\p{L}+|\p{N}{1,3}| ?[^\s\p{L}\p{N}]+[\r\n]*|\s*[\r\n]+|\s+(?!\S)|\s+)";

constexpr EncodingInfo kEncodings[] = {
    {
        Encoding::O200K_BASE,
        "o200k_base",
        "o200k",
        "o200k_base (GPT-4o / o1 / o3)",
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
        const int8_t v2 = pad2 ? 0 : kBase64Table[c2];
        const int8_t v3 = pad3 ? 0 : kBase64Table[c3];
        if ((!pad2 && v2 < 0) || (!pad3 && v3 < 0)) {
            return false;
        }
        if (pad2 && !pad3) {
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

size_t countUtf8CodePoints(std::string_view text) {
    size_t count = 0;
    for (unsigned char c : text) {
        // Count non-continuation bytes
        if ((c & 0xC0) != 0x80) {
            ++count;
        }
    }
    return count;
}

bool isValidUtf8(std::string_view text) {
    const unsigned char* s = reinterpret_cast<const unsigned char*>(text.data());
    const size_t n = text.size();
    size_t i = 0;
    while (i < n) {
        const unsigned char c = s[i];
        if (c <= 0x7F) {
            ++i;
        } else if (c >= 0xC2 && c <= 0xDF) {
            if (i + 1 >= n || (s[i + 1] & 0xC0) != 0x80) return false;
            i += 2;
        } else if (c == 0xE0) {
            if (i + 2 >= n || s[i + 1] < 0xA0 || s[i + 1] > 0xBF || (s[i + 2] & 0xC0) != 0x80) return false;
            i += 3;
        } else if ((c >= 0xE1 && c <= 0xEC) || (c >= 0xEE && c <= 0xEF)) {
            if (i + 2 >= n || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80) return false;
            i += 3;
        } else if (c == 0xED) {
            if (i + 2 >= n || s[i + 1] < 0x80 || s[i + 1] > 0x9F || (s[i + 2] & 0xC0) != 0x80) return false;
            i += 3;
        } else if (c == 0xF0) {
            if (i + 3 >= n || s[i + 1] < 0x90 || s[i + 1] > 0xBF || (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80) return false;
            i += 4;
        } else if (c >= 0xF1 && c <= 0xF3) {
            if (i + 3 >= n || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80) return false;
            i += 4;
        } else if (c == 0xF4) {
            if (i + 3 >= n || s[i + 1] < 0x80 || s[i + 1] > 0x8F || (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

struct BpeTokenizer::RegexImpl {
#ifdef TOKENCOUNT_USE_PCRE2
    pcre2_code* code = nullptr;
    ~RegexImpl() {
        if (code) {
            pcre2_code_free(code);
        }
    }
#endif
};

BpeTokenizer::BpeTokenizer() = default;
BpeTokenizer::~BpeTokenizer() = default;

bool BpeTokenizer::compileRegex(const char* pattern, std::string* errorOut) {
    regex_ = std::make_unique<RegexImpl>();
#ifdef TOKENCOUNT_USE_PCRE2
    int errorCode = 0;
    PCRE2_SIZE errorOffset = 0;
    const uint32_t options = PCRE2_UTF | PCRE2_UCP;
    regex_->code = pcre2_compile(
        reinterpret_cast<PCRE2_SPTR>(pattern),
        PCRE2_ZERO_TERMINATED,
        options,
        &errorCode,
        &errorOffset,
        nullptr);
    if (!regex_->code) {
        if (errorOut) {
            PCRE2_UCHAR buffer[256];
            pcre2_get_error_message(errorCode, buffer, sizeof(buffer));
            *errorOut = "PCRE2 compile error at offset " + std::to_string(errorOffset) + ": " +
                        reinterpret_cast<const char*>(buffer);
        }
        return false;
    }
#else
    (void)pattern;
    (void)errorOut;
#endif
    return true;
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
    if (!compileRegex(info.regexPattern, errorOut)) {
        return false;
    }

    std::unordered_map<std::string, uint32_t, TransparentStringHash, TransparentStringEqual> newRanks;
    newRanks.reserve(enc == Encoding::O200K_BASE ? 205000 : 105000);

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

        newRanks.emplace(decodedToken, rank);
    }

    if (newRanks.empty()) {
        if (errorOut) {
            *errorOut = "Vocabulary file is empty.";
        }
        return false;
    }

    ranks_ = std::move(newRanks);
    encoding_ = enc;
    loaded_ = true;

    std::lock_guard<std::mutex> lock(cacheMutex_);
    pieceCountCache_.clear();
    return true;
}

template <typename Callback>
void BpeTokenizer::forEachPiece(std::string_view text, Callback&& cb) const {
    if (text.empty()) {
        return;
    }

#ifdef TOKENCOUNT_USE_PCRE2
    if (regex_ && regex_->code) {
        std::string sanitized;
        std::string_view subject = text;
        if (!isValidUtf8(text)) {
            // Replace invalid UTF-8 bytes with U+FFFD only for regex segmentation,
            // or fall back to direct byte-level BPE on invalid UTF-8 chunks.
            // To preserve exact byte counts for binary/non-UTF8 buffers, tokenize in
            // 256-byte chunks directly when invalid UTF-8 is present.
            constexpr size_t kChunk = 256;
            for (size_t offset = 0; offset < text.size(); offset += kChunk) {
                cb(text.substr(offset, std::min(kChunk, text.size() - offset)));
            }
            return;
        }

        pcre2_match_data* matchData = pcre2_match_data_create_from_pattern(regex_->code, nullptr);
        if (!matchData) {
            cb(subject);
            return;
        }

        const PCRE2_SPTR ptr = reinterpret_cast<PCRE2_SPTR>(subject.data());
        const PCRE2_SIZE len = subject.size();
        PCRE2_SIZE offset = 0;

        while (offset < len) {
            const int rc = pcre2_match(
                regex_->code,
                ptr,
                len,
                offset,
                PCRE2_NO_UTF_CHECK,
                matchData,
                nullptr);

            if (rc < 0) {
                // No more matches; consume remaining bytes as a fallback piece.
                if (offset < len) {
                    cb(subject.substr(offset));
                }
                break;
            }

            const PCRE2_SIZE* ovector = pcre2_get_ovector_pointer(matchData);
            const PCRE2_SIZE start = ovector[0];
            const PCRE2_SIZE end = ovector[1];

            if (start > offset) {
                cb(subject.substr(offset, start - offset));
            }
            if (end > start) {
                cb(subject.substr(start, end - start));
                offset = end;
            } else {
                // Safeguard against zero-length match infinite loop
                cb(subject.substr(offset, 1));
                offset += 1;
            }
        }

        pcre2_match_data_free(matchData);
        return;
    }
#endif

    // Fallback splitter (only used when built without PCRE2, e.g., minimal local unit tests)
    size_t i = 0;
    while (i < text.size()) {
        size_t j = i + 1;
        while (j < text.size() && text[j] != ' ' && text[j] != '\n' && text[j] != '\r') {
            ++j;
        }
        cb(text.substr(i, j - i));
        i = j;
    }
}

size_t BpeTokenizer::countPieceTokensUncached(std::string_view piece) const {
    if (piece.empty()) {
        return 0;
    }
    if (ranks_.find(piece) != ranks_.end()) {
        return 1;
    }
    if (piece.size() == 1) {
        return 1;
    }

    constexpr uint32_t kMaxRank = std::numeric_limits<uint32_t>::max();
    struct Part {
        size_t start;
        uint32_t rank;
    };

    const size_t n = piece.size();
    std::vector<Part> parts;
    parts.reserve(n + 1);

    auto getRank = [&](size_t start, size_t end) -> uint32_t {
        auto it = ranks_.find(piece.substr(start, end - start));
        return (it != ranks_.end()) ? it->second : kMaxRank;
    };

    for (size_t i = 0; i < n; ++i) {
        uint32_t rank = (i + 2 <= n) ? getRank(i, i + 2) : kMaxRank;
        parts.push_back({i, rank});
    }
    parts.push_back({n, kMaxRank});

    while (parts.size() > 2) {
        uint32_t minRank = kMaxRank;
        size_t minIdx = 0;
        const size_t limit = parts.size() - 2;
        for (size_t i = 0; i < limit; ++i) {
            if (parts[i].rank < minRank) {
                minRank = parts[i].rank;
                minIdx = i;
            }
        }
        if (minRank == kMaxRank) {
            break;
        }

        // Merge parts[minIdx] and parts[minIdx + 1]
        parts.erase(parts.begin() + static_cast<ptrdiff_t>(minIdx + 1));

        // Update rank at minIdx (spans parts[minIdx].start .. parts[minIdx + 2].start)
        if (minIdx + 2 < parts.size()) {
            parts[minIdx].rank = getRank(parts[minIdx].start, parts[minIdx + 2].start);
        } else {
            parts[minIdx].rank = kMaxRank;
        }

        // Update rank at minIdx - 1 (spans parts[minIdx - 1].start .. parts[minIdx + 1].start)
        if (minIdx > 0) {
            if (minIdx + 1 < parts.size()) {
                parts[minIdx - 1].rank = getRank(parts[minIdx - 1].start, parts[minIdx + 1].start);
            } else {
                parts[minIdx - 1].rank = kMaxRank;
            }
        }
    }

    return parts.size() - 1;
}

size_t BpeTokenizer::countPieceTokens(std::string_view piece) const {
    if (piece.empty()) {
        return 0;
    }
    if (ranks_.find(piece) != ranks_.end()) {
        return 1;
    }
    if (piece.size() == 1) {
        return 1;
    }

    if (piece.size() <= 64) {
        std::lock_guard<std::mutex> lock(cacheMutex_);
        auto it = pieceCountCache_.find(piece);
        if (it != pieceCountCache_.end()) {
            return it->second;
        }
    }

    const size_t count = countPieceTokensUncached(piece);

    if (piece.size() <= 64) {
        std::lock_guard<std::mutex> lock(cacheMutex_);
        if (pieceCountCache_.size() >= kMaxCacheEntries) {
            pieceCountCache_.clear();
        }
        pieceCountCache_.emplace(std::string(piece), count);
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

    constexpr uint32_t kMaxRank = std::numeric_limits<uint32_t>::max();
    struct Part {
        size_t start;
        uint32_t rank;
    };

    const size_t n = piece.size();
    std::vector<Part> parts;
    parts.reserve(n + 1);

    auto getRank = [&](size_t start, size_t end) -> uint32_t {
        auto it = ranks_.find(piece.substr(start, end - start));
        return (it != ranks_.end()) ? it->second : kMaxRank;
    };

    for (size_t i = 0; i < n; ++i) {
        uint32_t rank = (i + 2 <= n) ? getRank(i, i + 2) : kMaxRank;
        parts.push_back({i, rank});
    }
    parts.push_back({n, kMaxRank});

    while (parts.size() > 2) {
        uint32_t minRank = kMaxRank;
        size_t minIdx = 0;
        const size_t limit = parts.size() - 2;
        for (size_t i = 0; i < limit; ++i) {
            if (parts[i].rank < minRank) {
                minRank = parts[i].rank;
                minIdx = i;
            }
        }
        if (minRank == kMaxRank) {
            break;
        }

        parts.erase(parts.begin() + static_cast<ptrdiff_t>(minIdx + 1));

        if (minIdx + 2 < parts.size()) {
            parts[minIdx].rank = getRank(parts[minIdx].start, parts[minIdx + 2].start);
        } else {
            parts[minIdx].rank = kMaxRank;
        }

        if (minIdx > 0) {
            if (minIdx + 1 < parts.size()) {
                parts[minIdx - 1].rank = getRank(parts[minIdx - 1].start, parts[minIdx + 1].start);
            } else {
                parts[minIdx - 1].rank = kMaxRank;
            }
        }
    }

    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        const std::string_view tokenSlice = piece.substr(parts[i].start, parts[i + 1].start - parts[i].start);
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
    size_t total = 0;
    forEachPiece(text, [&](std::string_view piece) {
        total += countPieceTokens(piece);
    });
    return total;
}

std::vector<uint32_t> BpeTokenizer::encodeOrdinary(std::string_view text) const {
    std::vector<uint32_t> tokens;
    if (!loaded_ || text.empty()) {
        return tokens;
    }
    tokens.reserve(text.size() / 4 + 1);
    forEachPiece(text, [&](std::string_view piece) {
        encodePiece(piece, tokens);
    });
    return tokens;
}

TokenStats BpeTokenizer::analyze(std::string_view text) const {
    TokenStats stats;
    stats.bytes = text.size();
    stats.characters = countUtf8CodePoints(text);
    stats.tokens = countTokens(text);
    return stats;
}

} // namespace tokencount
