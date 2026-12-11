#!/usr/bin/env python3
"""Cross-verifies TokenCount's C++ BPE tokenizer against OpenAI's official tiktoken."""

import base64
import os
import subprocess
import sys

import tiktoken

TEST_CASES = [
    "",
    "hello world",
    "Hello, world! It's 2026 — let's count AI tokens accurately.",
    "don't, won't, I've, we're, they'll, you'd, I'm, SHE'S, THEY'RE",
    "123 1234 1234567890 3.1415926535",
    "   leading and trailing spaces   \r\n\r\n\tindented line\n",
    "int main() {\n    std::vector<int> v = {1, 2, 3};\n    return static_cast<int>(v.size());\n}\n",
    '{"model": "gpt-4o", "messages": [{"role": "user", "content": "Hi!"}]}',
    "こんにちは世界！これはトークンテストです。",
    "مرحبا بالعالم! كيف حالك؟",
    "Emoji test: 🚀🔥👨‍👩‍👧‍👦🎉✨",
    "<|endoftext|> should be encoded as ordinary text without crashing",
    "a" * 500 + " " + "token " * 200,
    " " * 200 + "\r\n\r\n" + "!" * 150 + "   ",
]


def main() -> int:
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} <tokencount_cli_path> <encodings_dir>")
        return 2

    cli_path = sys.argv[1]
    enc_dir = sys.argv[2]

    batch_input = "\n".join(
        base64.b64encode(text.encode("utf-8")).decode("ascii")
        for text in TEST_CASES
    ) + "\n"

    for enc_name in ("o200k_base", "cl100k_base"):
        vocab_path = os.path.join(enc_dir, f"{enc_name}.tiktoken")
        ref_enc = tiktoken.get_encoding(enc_name)

        proc = subprocess.run(
            [cli_path, enc_name, vocab_path, "--batch"],
            input=batch_input.encode("ascii"),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=True,
        )
        lines = proc.stdout.decode("utf-8").splitlines()
        if len(lines) != len(TEST_CASES):
            print(f"OUTPUT LINE MISMATCH [{enc_name}]: expected {len(TEST_CASES)}, got {len(lines)}")
            return 1

        for idx, (text, line) in enumerate(zip(TEST_CASES, lines)):
            expected_ids = ref_enc.encode_ordinary(text)
            expected_count = len(expected_ids)

            count_str, _, ids_str = line.partition("\t")
            actual_count = int(count_str.strip())
            actual_ids = [int(x) for x in ids_str.split()] if ids_str.strip() else []

            if actual_ids != expected_ids:
                print(f"MISMATCH [{enc_name}] case #{idx}: {text!r}")
                print(f"  expected ({expected_count}): {expected_ids[:20]}")
                print(f"  actual   ({len(actual_ids)}): {actual_ids[:20]}")
                return 1

            if actual_count != expected_count:
                print(f"COUNT MISMATCH [{enc_name}] case #{idx}: expected {expected_count}, got {actual_count}")
                return 1

        print(f"PASS [{enc_name}]: all {len(TEST_CASES)} test cases matched tiktoken 100%!")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
