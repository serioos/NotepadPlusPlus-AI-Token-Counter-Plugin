# AI Token Counter for Notepad++

A native C++ Notepad++ plugin (`TokenCount.dll`) that displays **exact AI BPE token counts** (`tiktoken`-compatible `o200k_base` and `cl100k_base`) for:

- **Selected text** (including normal, rectangular, and multi-selection), or
- **The entire active tab** whenever nothing is selected.

## Features

- **Exact AI Tokenization**: Implements OpenAI's `tiktoken` Byte Pair Encoding (BPE) algorithm and Unicode regex pre-tokenization (via statically linked PCRE2).
  - `o200k_base` (default): GPT-4o, GPT-4.1, o1, o3, o4-mini
  - `cl100k_base`: GPT-4, GPT-3.5-turbo, text-embedding-3
- **Selection-First, Whole-Tab Fallback**: Automatically switches between `Sel: ... tokens` when text is highlighted and `Tab: ... tokens` when there is no selection.
- **Live Status Bar + Dockable Panel**:
  - Updates Notepad++'s status bar automatically (toggleable via `Plugins → AI Token Counter → Show in Status Bar`).
  - Includes a dockable panel (`Ctrl+Alt+T` or `Plugins → AI Token Counter → Toggle Token Panel`) showing Scope, exact Tokens, Characters, UTF-8 Bytes, and an Encoding switcher.
- **Non-Blocking & Offline**: Tokenization runs on a debounced background worker thread with piece caching so editing large files stays responsive. Vocabulary files are bundled alongside the DLL during the build for 100% offline use.
- **Zero Runtime Dependencies**: Statically links PCRE2 and the MSVC runtime (`/MT`).

## Building with GitHub Actions

Push this repository to GitHub and the workflow in `.github/workflows/build.yml` runs automatically:

1. **`test-tokenizer` (`ubuntu-latest`)**: Compiles the C++ BPE tokenizer with PCRE2, runs C++ unit tests, downloads and SHA-256 verifies the official `.tiktoken` vocabularies, and verifies 100% token-for-token parity against Python's `tiktoken`.
2. **`build-windows` (`windows-latest`)**: Builds `TokenCount.dll` for **`x64`**, **`x86` (Win32)**, and **`ARM64`**, bundles the verified `.tiktoken` files, and uploads ready-to-install zip artifacts (`TokenCount-x64.zip`, `TokenCount-x86.zip`, `TokenCount-arm64.zip`).
3. **`release`**: Pushing a tag like `v1.0.0` automatically creates a GitHub Release with all three architecture zips attached.

## Installation (Notepad++ v8.x)

1. Download the `TokenCount-x64.zip` (or `x86`/`arm64`) artifact from your GitHub Actions run.
2. Extract the `TokenCount` folder into your Notepad++ `plugins` directory:
   ```
   C:\Program Files\Notepad++\plugins\TokenCount\
   ├── TokenCount.dll
   └── encodings\
       ├── o200k_base.tiktoken
       └── cl100k_base.tiktoken
   ```
3. Restart Notepad++.

## Local Build (Windows / MSVC)

```powershell
cmake -B build -G "Visual Studio 17 2022" -A x64 -DTOKENCOUNT_BUILD_TESTS=OFF
cmake --build build --config Release --target TokenCount --parallel
cmake -DOUTPUT_DIR=build/Release/encodings -P cmake/download_encodings.cmake
```

## License

MIT
