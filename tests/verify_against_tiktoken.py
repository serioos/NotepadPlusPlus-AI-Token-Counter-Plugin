#!/usr/bin/env python3
"""Cross-verifies TokenCount's C++ BPE tokenizer against OpenAI's official tiktoken."""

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
]


def main() -> int:
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} <tokencount_cli_path> <encodings_dir>")
        return 2

    cli_path = sys.argv[1]
    enc_dir = sys.argv[2]

    for enc_name in ("o200k_base", "cl100k_base"):
        vocab_path = os.path.join(enc_dir, f"{enc_name}.tiktoken")
        ref_enc = tiktoken.get_encoding(enc_name)

        for idx, text in enumerate(TEST_CASES):
            expected_ids = ref_enc.encode_ordinary(text)
            expected_count = len(expected_ids)

            # Verify exact token IDs
            proc_ids = subprocess.run(
                [cli_path, enc_name, vocab_path, "--ids"],
                input=text.encode("utf-8"),
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                check=True,
            )
            raw_out = proc_ids.stdout.decode("utf-8").strip()
            actual_ids = [int(x) for x in raw_out.split()] if raw_out else []

            if actual_ids != expected_ids:
                print(f"MISMATCH [{enc_name}] case #{idx}: {text!r}")
                print(f"  expected ({expected_count}): {expected_ids[:20]}")
                print(f"  actual   ({len(actual_ids)}): {actual_ids[:20]}")
                return 1

            # Verify fast countTokens() path
            proc_cnt = subprocess.run(
                [cli_path, enc_name, vocab_path],
                input=text.encode("utf-8"),
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                check=True,
            )
            actual_count = int(proc_cnt.stdout.decode("utf-8").strip())
            if actual_count != expected_count:
                print(f"COUNT MISMATCH [{enc_name}] case #{idx}: expected {expected_count}, got {actual_count}")
                return 1

        print(f"PASS [{enc_name}]: all {len(TEST_CASES)} test cases matched tiktoken 100%!")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
