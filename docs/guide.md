# RevPad guide

**Preferences.** Open Preferences from the compact toolbar or press Ctrl+Alt+Comma (Command+Option+Comma on macOS). Type part of a setting name and click its checkbox to change it. Changes are saved immediately.

**Review changes.** Git markers in the workspace and tabs show which files changed. The editor highlights changes against HEAD, including unsaved edits. Use F9 and F10 to move between changes within the file without wrapping. Shift+F9 opens the next file in the workspace’s Git Changes list and Shift+F10 opens the previous one. Both wrap around and skip deleted files. Click a deletion marker to read the removed lines. Press F8 on a C/C++ file to explore incoming and outgoing include chains. Click a workspace path in the diagram to open it. [Watch the demo of Git change review, C++ definition lookup, and file dependencies](../RevPad-review.gif).

**Review code.** Main > Code Review checks saved files. C/C++ review reports duplicate function bodies, magic numbers in conditions, and selected Cppcheck diagnostics. Cargo projects use `cargo clippy --all-targets`; Go modules use `go vet ./...`. Git workspaces initially show findings on changed lines. Enable **Show all findings** to see the rest. Rust and Go use the toolchains on your PATH, including the Clippy component for Cargo review. Cargo runs the project's build scripts as part of analysis.

**Build a project.** Save your edits and press **F7** (Build Project). In a workspace containing multiple languages, open a source file to select its project. Rust uses `cargo build` and Go uses `go build ./...`. C/C++ supports CMake and Makefiles, and Windows also supports Visual Studio solutions with MSBuild on PATH. CMake reuses a configured `build/` directory or its single configured child, or configures `build/` on first use. For a standalone source file, RevPad can invoke the compiler directly. Double-click a diagnostic in **Build Output**, or select it and press Enter, to jump to the reported line.

**Navigate C and C++.** F12 opens a symbol's definition. Shift+F12 finds references across the workspace, including edits in open files. Use Alt+F12 or hold Ctrl while hovering over a C/C++ identifier to preview its definition in place. For accurate results, give clangd the project's compilation database (`compile_commands.json`) and SDK headers.

**Recover unsaved edits.** RevPad snapshots edited tabs every five seconds, including untitled tabs and files you have opened. On restart, you can continue editing where you left off. If the original file changed on disk or disappeared, your edits open in a separate recovered tab. Saving or explicitly discarding a draft clears its recovery copy. Installed copies normally keep drafts in `%APPDATA%\RevPad\drafts`. Portable copies keep them beside the executable in `drafts`.

**Switch workspaces.** Open or drop a folder to add it to the workspace pane. Select a folder header to move it below the other headers and show its files. Select the active header again to fold or expand it. Switching preserves open editor tabs. Git Changes and changed-file navigation use the active folder. RevPad restores existing workspace folders on startup and silently removes missing ones.

**Edit and browse.** Open a workspace file with one click, drop a folder to browse it, or reopen recent folders and files from the ribbon. RevPad starts in dark mode, highlights over 100 languages and file types, and supports large files and multiple encodings.

## Install

On Windows x64, choose **RevPad-1.8-x64-Setup.exe** and select **Install C/C++ navigation** if you want clangd. Standalone editor MSIs and portable ZIPs are available for x64, x86, and ARM64. Portable installations can use clangd on PATH or in `clangd/bin/` beside RevPad.exe. [Download RevPad](https://github.com/mandala-dev/RevPad/releases/latest)

## Build

Open `RevPad.sln` in Visual Studio 2022 and build Release x64. The editor is written to `bin/Release64/bin/RevPad.exe`. To index RevPad itself, run `tools/ClangDatabase.ps1` after building. To build the Windows distribution packages, run `create-release.bat --package-only` from a checkout with submodules and the x64, x86, and ARM64 C++ tools installed.

### Linux preview

Known tool and workflow differences are tracked in [Linux and Windows differences](../LINUX-DIFFERENCES.md).

The Linux x64 build artifact contains `RevPad-Linux.tar.gz`. Extract it and run `RevPad/bin/revpad` on a system with the GTK 3, json-c, Hunspell 1.7, and TinyXML-2 runtimes compatible with Ubuntu 24.04. Install a Hunspell dictionary for each spelling language you use. Keep the extracted directory together so Code Review can find its bundled Cppcheck engine.

Every command on the GTK ribbon has a keyboard shortcut that also works with the ribbon hidden. Hover over a command or open the command palette with Ctrl+Shift+P (Command+Shift+P on macOS) to see its default binding. Ctrl+F1 (Command+F1 on macOS) shows or hides the ribbon.

Open Recent lists folders first, then files, with pinned entries at the top of each group. At startup RevPad reopens the last workspace folder if it still exists. A folder supplied at launch takes precedence. Press Ctrl+R for **Open Recent** or Ctrl+Shift+O for **Open Folder** (use Command on macOS), or pass a folder on the command line. To open a file at a specific line, run `revpad --line 42 file.cpp` or `revpad /line:42 "/path:file.cpp"`. Pass `--multiple` or `/multiple` to open a separate RevPad instance. Use `--newifmissing` or `/newifmissing` to open a missing path as an unsaved document. For tools that launch an external editor, `revpad --wait FILE` (or `/wait`) returns after the requested tabs close. Alt+Shift+N toggles line numbers. Ctrl+Shift+D toggles the workspace pane (Command+Shift+D on macOS). Opening a folder selects **Git Changes** if that folder has staged or unstaged tracked changes, and **All Files** otherwise. Its **Git Changes** view groups staged, unstaged, and untracked files by their full workspace-relative folder. On Linux and macOS, choose **All Files** at the top to browse the complete tree. On Windows, **Other > File Tree > Git Changes Only** switches between the full tree and a list of changed files with workspace-relative paths. Ctrl+F searches the current document, Ctrl+H replaces text, and Ctrl+Shift+F searches saved workspace files with ripgrep. Enable **Regex** in the document search bar to match patterns and use capture groups such as `\1` in replacements.

The editor reads RevPad's syntax definitions, follows EditorConfig indentation settings, and preserves UTF-8, UTF-16, and UTF-32 byte-order marks. The gutter shows edits against Git HEAD, including unsaved changes. F9 and F10 navigate changes. F12 goes to a C/C++ definition, Alt+F12 previews a definition, and Shift+F12 lists references. Alt+Left and Alt+Right revisit navigation locations. **Main > Functions** lists signatures from the current buffer using RevPad’s language definitions, including unsaved edits. F4 switches between a source file and its header. F8 shows the current file’s include relationships. **Main > Code Review** checks saved C/C++, Rust, and Go code.

**Other > Document Format** changes the current document’s encoding and line endings. Saving honors EditorConfig trailing whitespace and final newline settings. Ctrl+P prints the current document or exports a PDF through the GTK print dialog.

**Other > Misc > Use System Theme** follows the desktop light or dark preference. The default is dark. **Other > Editor Font** sets the typeface and size for all tabs. The setting is remembered across restarts.

Ctrl+Shift+T reopens a closed tab. **Other > Load Last Session** restores the files, active tab, selections, and workspace from your last clean exit. Enable **Load Session on Start** to restore them when launching RevPad without file arguments.

Modified documents are snapshotted every five seconds under `$XDG_DATA_HOME/revpad/drafts` (normally `~/.local/share/revpad/drafts`). Choose **Keep Draft** on close to resume next time. Recovery opens a separate copy if the original changed on disk.

Install Clang, CMake, Ninja, Python 3, pkg-config, GLib’s `glib-compile-resources` tool, and the development packages for GTK 3, json-c, Hunspell 1.7, and TinyXML-2. The first Linux build downloads and builds the pinned Cppcheck engine. Incremental builds reuse it. Git, ripgrep, and clangd are used by their respective features at runtime. Build from the repository root:

```sh
git submodule update --init ext/lexilla ext/compact_enc_det ext/tinyexpr
CC=clang CXX=clang++ cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux
./build/linux/revpad path/to/file
```

To run the Linux regression suite, install Git and ripgrep, then build with tests enabled. The suite also exercises source/header navigation when clangd is on the path. On a headless machine, run CTest under Xvfb.

```sh
cmake -S . -B build/linux -DREVPAD_BUILD_TESTS=ON
cmake --build build/linux
xvfb-run -a ctest --test-dir build/linux --output-on-failure
```

To build the relocatable archive with the same Cppcheck revision as Windows, run `tools/BuildLinuxBundle.sh build/linux` after the CMake build.

To install the executable, desktop entry, and application icons for your account, run `cmake --install build/linux --prefix "$HOME/.local"`.

### macOS preview

RevPad shares the Linux GTK 3 editor and runs through GTK’s Quartz backend. The Apple Silicon build produces a Finder-launchable `RevPad.app` with a system menu bar and Open With support. Use ⌘ for standard shortcuts such as Open, Save, and Find. Replace uses ⌘⇧H. RevPad’s two-key editor shortcuts still use Control.

Install the Xcode Command Line Tools and Homebrew, then build and package the app:

```sh
brew install cmake pkgconf gtk+3 hunspell json-c tinyxml2 librsvg shared-mime-info
git submodule update --init ext/lexilla ext/compact_enc_det ext/tinyexpr
cmake -S . -B build/macos -DCMAKE_BUILD_TYPE=Release -DREVPAD_BUILD_TESTS=ON
cmake --build build/macos
cmake --install build/macos --prefix "$PWD/build/macos/package"
open build/macos/package/RevPad.app
```

The packaged app includes the GTK runtime and is ad hoc signed for local testing. The preview targets Apple Silicon on macOS 26. The app bundles Cppcheck 2.22.0 for C/C++ Code Review. Folder search uses ripgrep. Hunspell reads `.aff` and `.dic` pairs from `~/Library/Spelling`, `/Library/Spelling`, or `DICPATH`.

To open a file in the running app, use Finder’s **Open With** or `open -a /path/to/RevPad.app /path/to/file`. To pass a line number or wait for a newly launched editor’s tabs to close, invoke `RevPad.app/Contents/MacOS/RevPad` with `--line NUMBER` or `--wait`. Command-line invocations use a separate process when no GLib session bus is available.

Run the shared GTK regression tests from a logged-in macOS desktop with Git and ripgrep installed:

```sh
XDG_DATA_DIRS="$(brew --prefix)/share:/usr/local/share:/usr/share" \
  ctest --test-dir build/macos --output-on-failure
```

## Project

RevPad is independently maintained by mandala-dev and developed using OpenAI Codex. It is a fork of BowPad 2.9.6 by Stefan Küng and contributors and retains BowPad's GPLv3 license. [BowPad](https://github.com/stefankueng/BowPad/tree/2.9.6) · [Release history](../CHANGELOG.md) · [License](../LICENSE)

Code Review uses Cppcheck 2.22.0 by the Cppcheck team for C/C++ analysis. RevPad uses its token and symbol data to find possible duplicate functions and flag magic numbers in conditions. [Cppcheck source](https://github.com/cppcheck-opensource/cppcheck/tree/a436ca35ed1887bee789765122b65ed2d7a7e045)
