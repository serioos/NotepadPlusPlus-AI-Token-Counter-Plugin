#include "BpeTokenizer.h"

#include <iostream>
#include <iterator>
#include <string>

int main(int argc, char* argv[]) {
    if (argc < 3) {
        std::cerr << "Usage: tokencount_cli <o200k_base|cl100k_base> <vocab_path> [--ids|--batch]\n";
        return 2;
    }

    const std::string encName = argv[1];
    const std::string vocabPath = argv[2];
    const std::string mode = (argc >= 4) ? argv[3] : "";
    const bool printIds = (mode == "--ids");
    const bool batchMode = (mode == "--batch");

    tokencount::Encoding enc = tokencount::Encoding::O200K_BASE;
    if (encName == "o200k_base") {
        enc = tokencount::Encoding::O200K_BASE;
    } else if (encName == "cl100k_base") {
        enc = tokencount::Encoding::CL100K_BASE;
    } else {
        std::cerr << "Unknown encoding: " << encName << "\n";
        return 2;
    }

    tokencount::BpeTokenizer tok;
    std::string err;
    if (!tok.loadFromFile(enc, vocabPath, &err)) {
        std::cerr << "Failed to load vocab: " << err << "\n";
        return 1;
    }

    if (batchMode) {
        // Each stdin line is a Base64-encoded UTF-8 test input; outputs "<count>\t<id0> <id1> ...\n".
        std::string line;
        std::string decoded;
        while (std::getline(std::cin, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (!tokencount::base64Decode(line, decoded)) {
                std::cerr << "Invalid Base64 input in --batch mode\n";
                return 1;
            }
            const size_t count = tok.countTokens(decoded);
            const auto ids = tok.encodeOrdinary(decoded);
            std::cout << count << '\t';
            for (size_t i = 0; i < ids.size(); ++i) {
                if (i > 0) std::cout << ' ';
                std::cout << ids[i];
            }
            std::cout << '\n';
        }
        return 0;
    }

    const std::string input((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());

    if (printIds) {
        const auto ids = tok.encodeOrdinary(input);
        for (size_t i = 0; i < ids.size(); ++i) {
            if (i > 0) std::cout << ' ';
            std::cout << ids[i];
        }
        std::cout << '\n';
    } else {
        std::cout << tok.countTokens(input) << '\n';
    }
    return 0;
}
