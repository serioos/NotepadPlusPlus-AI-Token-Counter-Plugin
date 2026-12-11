#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace tokencount {

enum class Encoding {
    O200K_BASE = 0, // GPT-4o, GPT-4.1, o1, o3, o4-mini
    CL100K_BASE = 1 // GPT-4, GPT-3.5-turbo, text-embedding-3
};

struct TokenStats {
    size_t tokens = 0;
    size_t characters = 0; // Unicode code points
    size_t bytes = 0;
};

struct EncodingInfo {
    Encoding id;
    const char* name;
    const char* shortLabel;
    const char* displayLabel;
    const char* filename;
    const char* regexPattern;
};

const EncodingInfo& getEncodingInfo(Encoding enc);

// Decodes a standard Base64 string into raw bytes. Returns false on invalid input.
bool base64Decode(std::string_view input, std::string& output);

// Counts UTF-8 Unicode code points in a byte sequence.
size_t countUtf8CodePoints(std::string_view text);

// Checks whether a byte sequence is valid UTF-8.
bool isValidUtf8(std::string_view text);

class BpeTokenizer {
public:
    BpeTokenizer();
    ~BpeTokenizer();

    BpeTokenizer(const BpeTokenizer&) = delete;
    BpeTokenizer& operator=(const BpeTokenizer&) = delete;

    // Loads a .tiktoken vocabulary file from disk for the given encoding.
    bool loadFromFile(Encoding enc, const std::filesystem::path& filePath, std::string* errorOut = nullptr);

    // Loads .tiktoken formatted lines from memory (useful for unit tests).
    bool loadFromStreamData(Encoding enc, std::string_view data, std::string* errorOut = nullptr);

    bool isLoaded() const { return loaded_; }
    Encoding encoding() const { return encoding_; }
    size_t vocabSize() const { return ranks_.size(); }

    // Counts AI tokens using exact tiktoken encode_ordinary BPE semantics.
    size_t countTokens(std::string_view text) const;

    // Encodes text into exact token IDs (encode_ordinary semantics).
    std::vector<uint32_t> encodeOrdinary(std::string_view text) const;

    // Computes token count, Unicode character count, and UTF-8 byte count.
    TokenStats analyze(std::string_view text) const;

    // Low-level BPE merge on a single pre-tokenized byte piece.
    size_t countPieceTokens(std::string_view piece) const;
    void encodePiece(std::string_view piece, std::vector<uint32_t>& outTokens) const;

private:
    struct RegexImpl;

    struct TransparentStringHash {
        using is_transparent = void;
        size_t operator()(std::string_view sv) const noexcept {
            return std::hash<std::string_view>{}(sv);
        }
        size_t operator()(const std::string& s) const noexcept {
            return std::hash<std::string_view>{}(s);
        }
    };

    struct TransparentStringEqual {
        using is_transparent = void;
        bool operator()(std::string_view a, std::string_view b) const noexcept {
            return a == b;
        }
    };

    bool compileRegex(const char* pattern, std::string* errorOut);
    size_t countPieceTokensUncached(std::string_view piece) const;

    template <typename Callback>
    void forEachPiece(std::string_view text, Callback&& cb) const;

    Encoding encoding_ = Encoding::O200K_BASE;
    bool loaded_ = false;
    std::unordered_map<std::string, uint32_t, TransparentStringHash, TransparentStringEqual> ranks_;
    std::unique_ptr<RegexImpl> regex_;

    // Thread-safe cache of piece -> token count for fast repeated tokenization.
    mutable std::mutex cacheMutex_;
    mutable std::unordered_map<std::string, size_t, TransparentStringHash, TransparentStringEqual> pieceCountCache_;
    static constexpr size_t kMaxCacheEntries = 65536;
};

} // namespace tokencount
