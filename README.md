<img src="docs/brand-concepts/openit-logo.svg" alt="OPENiT" width="260">

# OPENiT Native

Read and edit documents locally on Windows and Linux, with an optional AI sidebar for asking questions, drafting Markdown, and working with sheets. Native development starts at **3.0.0** on the `native` branch. OPENiT Lite continues on the `main` branch as the WebView-based 2.x edition. [Native downloads](https://github.com/Amir3M/OPENiT/releases?q=Native) · [Lite downloads](https://github.com/Amir3M/OPENiT/releases/latest)

## Install 3.0.2

| Platform | Download | How to run |
| --- | --- | --- |
| Windows x64 | [Installer](https://github.com/Amir3M/OPENiT/releases/download/v3.0.2/OPENiT-3.0.2-windows-x64-setup.exe) | Save your open work, close OPENiT, and run Setup as your Windows user. |
| Windows x64 | [Portable ZIP](https://github.com/Amir3M/OPENiT/releases/download/v3.0.2/OPENiT-3.0.2-windows-x64.zip) | Extract the whole folder and run `Openit.exe`. |
| Linux x86-64 | [Portable archive](https://github.com/Amir3M/OPENiT/releases/download/v3.0.2/OPENiT-3.0.2-linux-x86_64.tar.xz) | Extract the archive and run `./Openit` inside `openit-linux-x86_64`. Requires glibc 2.38+ and OpenSSL 3. Tested on Ubuntu 24.04 x86-64. |

The Windows installer supports upgrading an existing per-user OPENiT installation. The native app uses its own profile for workspaces, settings, and draft recovery. Save any unsaved WebView drafts to files before switching editions. Native preview users keep their existing native profile. [Release notes and checksums](https://github.com/Amir3M/OPENiT/releases/tag/v3.0.2)

## Documents and AI

- Switch between Markdown source and preview, edit directly in the preview, mark passages, bookmark lines, and group tabs into workspaces and sessions. Ctrl+wheel zooms the preview. Bundled fonts support Persian and English. Your open tabs and unfinished edits are restored for each workspace session. A new text tab is titled from its first 20 characters until you save or rename it.
- Open source files, configuration files, static HTML, SVG, PDF, Word documents and Excel workbooks. Save Word text and workbook values and formulas to editable copies. Check the original for formatting, charts or macros. [PDF and Office features](docs/native-document-engines.md)
- Open the stars beside the workspace selector. Choose a provider, select text or attach files, and ask a question or generate content. Append a response, replace a source selection or create a Markdown file. Each workspace keeps its chats locally. Select **Set up GitHub Copilot**, choose the folder for the CLI, and sign in to GitHub from the setup dialog.
- The sidebar offers ChatGPT, GitHub Copilot, Gemini, Claude, Qwen, DeepSeek and local Ollama. Sign-in, API keys, model availability and file types vary by provider. Cloud requests send the prompt and included context to the selected service.

## Build from source

Use a C++20 compiler, CMake 3.21+, and Qt 6.8+ with Widgets, SVG, Network, PDF and PDF Widgets. Include Qt QML for source syntax highlighting and Qt Test to run the tests. Linux builds also need zlib and OpenSSL 3 development files.

```sh
cmake -S native -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/Qt/kit
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix stage
```

For the Windows installer, run `packaging/native-windows.ps1` with a deployed x64 runtime folder and the desired output directory. The script uses NSIS and reads the release version from `Openit.exe`.

## Publish a Native release

Set the native version in `native/CMakeLists.txt` and tag the tested `native` commit with `v3.x.y` or a later major. Include **Native** in the release title so the app’s Help menu can find it. When publishing the stable release on GitHub, leave **Set as the latest release** unchecked (`gh release create --latest=false`). Installed Lite 2.1.1 clients read the repository-wide `releases/latest` endpoint. After publishing, verify that this endpoint still returns a 2.x release.
