# RevPad

RevPad is a lightweight editor for reviewing C, C++, Rust, and Go changes in a local Git checkout. When a coding agent hands you a patch, open the folder and start with the first change. If you usually assemble your review tools from VS Code extensions, RevPad puts the diff, code navigation, and static analysis in one editor.

> [!NOTE]
> We proudly built RevPad with the help of **OpenAI Codex**.

**[Download RevPad for Windows, Linux, or Apple Silicon Macs](https://github.com/mandala-dev/RevPad/releases/latest)**

- **Read the patch in context.** Step between changed lines, click a deletion marker to see what was removed, and edit the surrounding code. The diff updates as you type.
- **Follow a change across files.** Peek at a C++ definition with clangd or open the include diagram to see which files depend on the header you just changed.
- **Check the code you touched.** Code Review checks C/C++ with Cppcheck, Rust with Cargo Clippy, and Go with `go vet`. Start with findings on changed lines, or show the whole workspace.
- **Build and fix.** Press F7 to build the active project, then double-click a diagnostic to open the source line.

![RevPad stepping through a Git diff, previewing a C++ definition, and exploring header dependencies](RevPad-review.gif)

[Setup, shortcuts, and build instructions](docs/guide.md) · [Release history](CHANGELOG.md) · [License](LICENSE)

RevPad builds on [BowPad](https://github.com/stefankueng/BowPad/tree/2.9.6) by Stefan Küng and contributors.
