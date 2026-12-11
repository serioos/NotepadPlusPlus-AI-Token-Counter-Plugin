#include "BpeTokenizer.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace tokencount;

namespace {

int gFailureCount = 0;

#define CHECK(expr)                                                                     \
    do {                                                                                \
        if (!(expr)) {                                                                  \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": "      \
                      << #expr << std::endl;                                            \
            ++gFailureCount;                                                            \
        }                                                                               \
    } while (false)

void testBase64() {
    std::string out;
    CHECK(base64Decode("", out) && out.empty());
    CHECK(base64Decode("YQ==", out) && out == "a");
    CHECK(base64Decode("YWI=", out) && out == "ab");
    CHECK(base64Decode("YWJj", out) && out == "abc");
    CHECK(base64Decode("aGVsbG8=", out) && out == "hello");
    CHECK(!base64Decode("abc", out));       // bad length
    CHECK(!base64Decode("====", out));      // invalid padding
    CHECK(!base64Decode("ab=c", out));      // invalid padding order
    CHECK(!base64Decode("ab$c", out));      // invalid char
    CHECK(!base64Decode("YQ==YQ==", out));  // mid-string padding must fail
    CHECK(!base64Decode("YWI=YQ==", out));  // mid-string single padding must fail
}

void testUtf8Helpers() {
    CHECK(isValidUtf8(""));
    CHECK(isValidUtf8("Hello, world! 123"));
    CHECK(isValidUtf8("こんにちは世界 🌍🚀"));
    CHECK(!isValidUtf8(std::string("\xFF\xFE", 2)));
    CHECK(!isValidUtf8(std::string("\xC3\x28", 2)));

    CHECK(countUtf8CodePoints("") == 0);
    CHECK(countUtf8CodePoints("hello") == 5);
    CHECK(countUtf8CodePoints("café") == 4);
    CHECK(countUtf8CodePoints("こんにちは") == 5);
    CHECK(countUtf8CodePoints("🚀🌍") == 2);

    const Utf8Inspection bad = inspectUtf8(std::string("a\xFF\xFE" "b", 4));
    CHECK(!bad.valid);
    CHECK(bad.codePoints == 4);
}

void testBpeMergesAndRanks() {
    // Minimal synthetic .tiktoken vocabulary:
    // Single bytes 'a', 'b', 'c', 'd', ' ' plus merges:
    // "ab" -> rank 10
    // "bc" -> rank 5   (lower rank = higher priority!)
    // "abc" -> rank 20
    // "abcd" -> rank 30
    const std::string vocab =
        "YQ== 0\n"       // "a"
        "Yg== 1\n"       // "b"
        "Yw== 2\n"       // "c"
        "ZA== 3\n"       // "d"
        "IA== 4\n"       // " "
        "YmM= 5\n"       // "bc"
        "YWI= 10\n"      // "ab"
        "YWJj 20\n"      // "abc"
        "YWJjZA== 30\n"; // "abcd"

    BpeTokenizer tok;
    std::string err;
    CHECK(tok.loadFromStreamData(Encoding::O200K_BASE, vocab, &err));
    CHECK(tok.isLoaded());
    CHECK(tok.vocabSize() == 9);

    // Direct match fast-path: "abcd" is in vocab as rank 30 -> 1 token
    CHECK(tok.countPieceTokens("abcd") == 1);
    {
        std::vector<uint32_t> ids;
        tok.encodePiece("abcd", ids);
        CHECK(ids.size() == 1 && ids[0] == 30);
    }

    // "abbc": pairs are (a,b)=10, (b,b)=inf, (b,c)=5 -> merges (b,c) first -> [a, b, bc]
    // then pairs are (a,b)=10, (b,bc)=inf -> merges (a,b) -> [ab, bc] -> 2 tokens: [10, 5]
    CHECK(tok.countPieceTokens("abbc") == 2);
    {
        std::vector<uint32_t> ids;
        tok.encodePiece("abbc", ids);
        CHECK(ids.size() == 2 && ids[0] == 10 && ids[1] == 5);
    }

    // Verify piece cache returns consistent results on repeated calls
    CHECK(tok.countPieceTokens("abbc") == 2);
    CHECK(tok.countTokens("") == 0);
    CHECK(tok.countTokens("abcd") == 1);

    // Missing single byte in partial vocab must be consistent between count and encode
    CHECK(tok.countPieceTokens("z") == 0);
    {
        std::vector<uint32_t> ids;
        tok.encodePiece("z", ids);
        CHECK(ids.empty());
    }

    // Exercise the O(N log N) long-piece (> 64 bytes) merge path and verify exact parity
    std::string longPiece;
    for (int i = 0; i < 40; ++i) {
        longPiece += "abbc"; // 160 bytes -> 40 * [ab(10), bc(5)] = 80 tokens
    }
    std::vector<uint32_t> longIds;
    tok.encodePiece(longPiece, longIds);
    CHECK(longIds.size() == 80);
    CHECK(tok.countPieceTokens(longPiece) == longIds.size());
    for (size_t i = 0; i < longIds.size(); ++i) {
        CHECK(longIds[i] == ((i % 2 == 0) ? 10u : 5u));
    }

    // Failed reload must not corrupt previously loaded encoding/vocab
    std::string badErr;
    CHECK(!tok.loadFromStreamData(Encoding::CL100K_BASE, "BAD_LINE_WITHOUT_RANK\n", &badErr));
    CHECK(tok.isLoaded());
    CHECK(tok.encoding() == Encoding::O200K_BASE);
    CHECK(tok.vocabSize() == 9);
    CHECK(tok.countPieceTokens("abbc") == 2);

    // Cooperative cancellation test
    std::string bigText;
    bigText.reserve(50000);
    for (int i = 0; i < 10000; ++i) {
        bigText += "abcd ";
    }
    TokenStats stats{};
    const bool completed = tok.analyze(bigText, stats, []() { return true; });
    CHECK(!completed);
}

} // namespace

int main() {
    testBase64();
    testUtf8Helpers();
    testBpeMergesAndRanks();

    if (gFailureCount > 0) {
        std::cerr << gFailureCount << " unit test check(s) failed!" << std::endl;
        return 1;
    }
    std::cout << "All BPE tokenizer unit tests passed!" << std::endl;
    return 0;
}
