#include "BpeTokenizer.h"

#include <cassert>
#include <iostream>
#include <string>
#include <vector>

using namespace tokencount;

namespace {

void testBase64() {
    std::string out;
    assert(base64Decode("", out) && out.empty());
    assert(base64Decode("YQ==", out) && out == "a");
    assert(base64Decode("YWI=", out) && out == "ab");
    assert(base64Decode("YWJj", out) && out == "abc");
    assert(base64Decode("aGVsbG8=", out) && out == "hello");
    assert(!base64Decode("abc", out));       // bad length
    assert(!base64Decode("====", out));      // invalid padding
    assert(!base64Decode("ab=c", out));      // invalid padding order
    assert(!base64Decode("ab$c", out));      // invalid char
}

void testUtf8Helpers() {
    assert(isValidUtf8(""));
    assert(isValidUtf8("Hello, world! 123"));
    assert(isValidUtf8("こんにちは世界 🌍🚀"));
    assert(!isValidUtf8(std::string("\xFF\xFE", 2)));
    assert(!isValidUtf8(std::string("\xC3\x28", 2)));

    assert(countUtf8CodePoints("") == 0);
    assert(countUtf8CodePoints("hello") == 5);
    assert(countUtf8CodePoints("café") == 4);
    assert(countUtf8CodePoints("こんにちは") == 5);
    assert(countUtf8CodePoints("🚀🌍") == 2);
}

void testBpeMergesAndRanks() {
    // Minimal synthetic .tiktoken vocabulary:
    // Single bytes 'a', 'b', 'c', 'd', ' ' plus merges:
    // "ab" -> rank 10
    // "bc" -> rank 5   (lower rank = higher priority!)
    // "abc" -> rank 20
    // "abcd" -> rank 30
    const std::string vocab =
        "YQ== 0\n"    // "a"
        "Yg== 1\n"    // "b"
        "Yw== 2\n"    // "c"
        "ZA== 3\n"    // "d"
        "IA== 4\n"    // " "
        "YmM= 5\n"    // "bc"
        "YWI= 10\n"   // "ab"
        "YWJj 20\n"   // "abc"
        "YWJjZA== 30\n"; // "abcd"

    BpeTokenizer tok;
    std::string err;
    assert(tok.loadFromStreamData(Encoding::O200K_BASE, vocab, &err));
    assert(tok.isLoaded());
    assert(tok.vocabSize() == 9);

    // Direct match fast-path: "abcd" is in vocab as rank 30 -> 1 token
    assert(tok.countPieceTokens("abcd") == 1);
    {
        std::vector<uint32_t> ids;
        tok.encodePiece("abcd", ids);
        assert(ids.size() == 1 && ids[0] == 30);
    }

    // "abbc": pairs are (a,b)=10, (b,b)=inf, (b,c)=5 -> merges (b,c) first -> [a, b, bc]
    // then pairs are (a,b)=10, (b,bc)=inf -> merges (a,b) -> [ab, bc] -> 2 tokens: [10, 5]
    assert(tok.countPieceTokens("abbc") == 2);
    {
        std::vector<uint32_t> ids;
        tok.encodePiece("abbc", ids);
        assert(ids.size() == 2 && ids[0] == 10 && ids[1] == 5);
    }

    // Verify piece cache returns consistent results on repeated calls
    assert(tok.countPieceTokens("abbc") == 2);
    assert(tok.countTokens("") == 0);
    assert(tok.countTokens("abcd") == 1);
}

} // namespace

int main() {
    testBase64();
    testUtf8Helpers();
    testBpeMergesAndRanks();
    std::cout << "All BPE tokenizer unit tests passed!" << std::endl;
    return 0;
}
