# RevPad changelog

## Unreleased

- On Linux Wayland desktops such as GNOME, the editor window keeps its size between launches instead of growing each time it opens.

- Open or drop multiple workspace folders and switch between their foldable headers. RevPad restores the list on startup and silently prunes missing folders.

- The Apple Silicon app bundles Cppcheck 2.22.0 and its standard library configuration for C/C++ Code Review.

## v1.8

- Code Review now includes Rust and Go findings from Cargo Clippy and Go vet. Rust and Go syntax highlighting uses the exact colors from VS Code's Dark Modern theme.
- F7 builds the active C/C++, Rust, or Go project and opens a live build log with navigable source diagnostics.

- Closing the only pristine untitled tab leaves it open. Closing the last file starts a fresh Untitled 1.

- Search and toggle settings in Preferences, available from the compact toolbar or with Ctrl+Alt+Comma.

- Shift+F9 and Shift+F10 open the next or previous file in the workspace’s Git Changes list.

- On Linux and macOS, the active editor updates Git change markers after an external commit, including while it has unsaved edits.

- F9 goes to the next Git change and F10 to the previous one, stopping at either end of the file. Opening a workspace selects Git Changes for tracked edits and All Files for clean, untracked-only, or non-Git folders.

- Deleted Git lines appear in a transient popup. Scrolling, switching focus, or running another command dismisses it.

- Open Recent separates Folders and Files with labeled horizontal dividers and lists pinned items first in each group. Startup reopens the last workspace folder if it still exists.

- Linux development builds and local installs include the pinned Cppcheck engine used in the release archive.

- Ctrl+R opens Open Recent and Ctrl+Shift+O opens a workspace folder. On macOS, use Command in place of Ctrl. The old Ctrl+R launcher sequences have been removed.

- Every GTK ribbon command has a keyboard shortcut. Hover over a button or open the command palette to find its binding. Ctrl+F1 (Command+F1 on macOS) toggles the ribbon.

- On Linux and macOS, uncheck Ribbon to collapse it to a thin row that keeps the Command Palette button accessible. RevPad remembers the choice across launches.

- On Linux and macOS, Open Folder is the second Main ribbon button. The Git Changes view groups changed files by relative folder. Switch to All Files at the top to browse the entire workspace. Drag the highlighted divider to resize the pane.

Thanks to the Cppcheck team for [Cppcheck 2.22.0](https://github.com/cppcheck-opensource/cppcheck/tree/a436ca35ed1887bee789765122b65ed2d7a7e045). [RevPad v1.8 build script](https://github.com/mandala-dev/RevPad/blob/v1.8/tools/BuildReview.ps1)

## v1.7

- The Apple Silicon macOS preview shares the GTK 3 editor with Linux. It opens text and source files from Finder, provides a macOS menu bar and Command-key shortcuts, and supports syntax-highlighted clipboard content.

- The Linux ribbon wraps multiword button and group captions onto two lines and aligns large icons across groups. Compact commands use two rows. As the window narrows, secondary commands move into their group menus to keep the review controls visible.

- Linux regex replacements accept the same numeric byte escapes as Windows alongside captured groups. Capture Regex uses the Windows highlight colors and outline widths in both themes.

- Linux supports `--wait` and `/wait` for external-editor workflows. The caller resumes when all requested tabs close, including when RevPad was already open.

- The Linux launcher supports `/newifmissing` and `--newifmissing`. A missing path opens as a named unsaved tab and prompts for its destination on first save.

- The Linux launcher accepts `--multiple` and the Windows spelling `/multiple` to open an independent editor instance.

- In XML and HTML files, typing `</` in the Linux editor offers the enclosing tag name. The editor also completes local filenames in absolute paths and paths starting with `~/`.

- In the Linux editor, type an arithmetic expression followed by `=` to insert its result in decimal, hexadecimal, or octal.

- Linux recognizes Unicode line separators in languages whose lexers support them, including C++ and Python. EditorConfig whitespace trimming respects those line boundaries. Control characters use the same hexadecimal display labels as Windows.

- Linux now recognizes custom language names defined in .bplex files and includes the Windows simple lexer (bp_simple). Custom languages can supply their own extensions, keywords, comment and operator rules, and syntax styles.

- Linux loads .bplex configuration files for existing lexers. Lexer properties, keyword lists, comment delimiters, completion words, and function patterns can be customized. The Functions list uses the Windows Scintilla regex flags, displays normalized signatures, and sorts by function name.

- Linux now reads filename, extension, local path, and first-line syntax associations from Windows-format userconfig. Configure Styles lets you assign additional extensions and hide a language from the syntax selector while keeping it available for automatic detection.

- Linux now reads syntax style overrides from Windows-format userconfig files. Other → Misc → Configure Styles edits foreground and background colors, font family, size, bold, italic, and underline for a lexer style. Reset Style restores the built-in appearance.

- Linux folder search lists each occurrence, including multiple matches on one line. Opening a result selects its text in the editor. The results window stays available when there are more matches. Shift-opening a result closes it.

- Linux Find in Folder can list files by name, search only the selected directory, and match multiple filename patterns separated by semicolons. Searches include hidden and Git-ignored files and remember excluded folder names (initially .git and .svn).

- Main → Code → Configure Code Snippets on Linux lets you create, edit, and delete language-specific snippets. Changes are saved in the Windows autocomplete.ini format and apply to open tabs.

- Main → Spell Check on Linux underlines spelling errors using installed Hunspell dictionaries. Select a language, limit checks to comments and strings, include or skip uppercase words, and use the editor context menu to correct, ignore, or add a word to your personal dictionary.

- On Linux, Other → Misc → Keyboard Shortcuts opens shortcuts.ini. The editor reads Windows-style single-key bindings and chords for supported commands at startup, including cmdCodeReview and cmdNothing. It also accepts custom virtual-key names from the [virtkeys] section and hexadecimal character codes.

- Linux recognizes extensionless files from the same first-line markers as Windows, including Bash scripts and XML documents.

- Linux can reopen, edit, and save files in additional Windows code pages, including Cyrillic Windows-1251, Japanese CP932, and Chinese GB18030. Linux now uses the same Compact Encoding Detection library as Windows for ambiguous input. The encoding menus show locally available converters and include UTF-32 without a byte-order mark.

- On Linux, `revpad --line 42 file.cpp` opens the file at line 42, including in an already running editor. The launcher also accepts the Windows spellings `/path:FILE` and `/line:NUMBER`.

- Main → Code → Syntax Language remembers a choice for the current file, or for its extension when that extension has no built-in language. Automatic clears the override.

- The Linux Code group now has the Windows Comment and Uncomment buttons. They use the language’s line markers for whole lines and paired markers for partial selections. Ctrl+/ uses the same comment spacing on both platforms.

- The Linux font chooser supports bold and italic faces. Other → Font → Font Smoothing controls editor text antialiasing and remembers the setting across restarts.

- The Linux editor context menu now includes case conversion and folding controls. Delete works at the caret. Hiding the folding margin expands collapsed lines and saves the preference for future tabs.

- Linux session restoration now preserves Undo and Redo for saved files and recovery drafts, including grouped edits and each document’s save point. RevPad checks the buffer contents before restoring its history.

- Closing the Linux window now preserves unsaved edits as recovery drafts by default. Other → Workspace → Auto-save on Close controls this for named files. Untitled drafts are always retained on exit. Session restoration also runs when opening files from the command line, and preserves tab order, selections, folded sections and horizontal scrolling.

- On Linux, the Find dropdown now includes Capture Regex. Extract matches into a selectable result pane with numbered groups, ignore-case and multiline options, saved search and format histories, and capture highlights in the source.

- Auto Save in the Linux Save dropdown writes modified named files when the editor loses focus, switches tabs, or closes. Conflicts leave the buffer dirty and report the save error in the status bar.

- Linux tabs now offer Move File to Trash from their context menu and the command palette. Modified tabs offer Save, Keep Draft, Discard, and Cancel before the file moves.

- Linux completion offers snippets alongside keywords. Accepting one selects its first placeholder. The snippet picker and manual completion read Windows-format overrides from `$XDG_CONFIG_HOME/revpad/autocomplete.ini` (normally `~/.config/revpad/autocomplete.ini`).

- On Linux, Other → Print → Page Setup saves paper size, orientation, and margins for subsequent print jobs.

- Linux now uses the Windows syntax highlighters for AutoHotkey, log files, and snippets. Uppercase and Lowercase convert the current line when the selection is empty.

- Linux Code Review previews both source locations for duplicate findings, shows visible and total counts, and displays all findings outside Git. Linux CI now packages the editor with the same engine as Windows. Thanks to the Cppcheck team for [Cppcheck 2.22.0](https://github.com/cppcheck-opensource/cppcheck/tree/a436ca35ed1887bee789765122b65ed2d7a7e045). [Linux bundle build script](tools/BuildLinuxBundle.sh)

- The Linux Run menu opens the file manager or terminal and supports ten named custom commands with document, selection, and cursor substitutions. Ctrl+R followed by Ctrl+E, Ctrl+C, or Ctrl+0–9 runs the corresponding entry.

- On Linux, File → New Document Defaults sets the encoding and line endings for new tabs. EditorConfig settings at the destination still apply on first save.

- Linux now uses the Windows automatic-braces behavior in code files. Type a curly brace to insert a pair, or select text and type an opening bracket to surround it. Toggle Automatic Braces on the Other tab.

- On Windows and Linux, Main starts with Open Recent, Open, and Save, followed by Code Review, File Dependencies, and Git change navigation. Save As and Save All are in the Save dropdown.

- The Linux ribbon now uses the classic Windows layout and artwork, with larger primary commands and group menus for additional actions.

- In the Linux editor, hold Ctrl and press E then W for word wrap, K then K for a bookmark, or K then O for the corresponding header or source file.

- Ctrl+Shift+S saves all modified Linux tabs, matching Windows. Save All becomes available when any tab has unsaved changes.

- Selecting text on one line in Linux highlights its other visible case-sensitive matches. These highlights clear when the selection collapses and leave manual mark styles intact.

- Edit All Occurrences on Linux matches whole words when invoked on a word. Explicitly selecting a word fragment also finds it inside other words. The original selection stays primary.

- Linux printing defaults to selected text when present and prints partial lines and multiple selections. Print to Default Printer is available from the command palette.

- Linux gives untitled documents distinct numbered names. Ctrl+Tab shows the parent directory for open files with matching names.

- Linux Recent Files and Recent Folders can pin frequently used entries to the top or clear the displayed history, including its pins. Remove from List forgets one entry and keeps the file or folder on disk.

- Ctrl+Tab on Linux previews tabs in most-recently-used order. Keep Control held to cycle, add Shift to reverse direction, release Control to switch, or press Escape to cancel.

- The Linux Open dialog starts in the active document’s directory. Untitled tabs use the workspace folder for Open and Save As.

- Linux restores the editor window size, maximized state, and workspace divider width on the next launch. Saved dimensions are limited to the available display area.

- Show Git Changes on the Linux Review ribbon toggles the Git gutter and inline change highlights while preserving bookmarks. Hidden overlays suspend Git comparisons.

- Linux bookmarks have a dedicated clickable gutter beside the fold controls. Bookmark navigation reveals folded lines, and the navigation commands are available when the tab has bookmarks.

- Linux Go to Line shows the valid line range and opens folded destinations. Search, function navigation, and review results also reveal their destinations inside folds.

- The Linux editor outlines the current line across wrapped rows. The outline follows light and dark themes and stays visible when focus moves to the ribbon or Find bar.

- Click the Linux status bar’s line and column to go to a line, INS/OVR to switch typing mode, or the document format and language buttons to change those settings.

- The Linux status bar displays the current zoom percentage and offers presets from 25% to 200%. Mouse-wheel zoom also updates the saved preference.

- Linux shows indentation guides and highlights the guide connecting matching brackets at the caret. Their visibility can be toggled under Other → View and persists after restart.

- New Copy in the Linux tab menu makes an independent, unsaved copy with the current edits, syntax language, document format, and caret selection.

- Ctrl+Shift+C and Ctrl+Shift+X on Linux copy or cut with syntax highlighting for pasting into rich-text applications. Plain-text paste is also supported. Copy and Cut use the current line when nothing is selected.

- Ctrl+B jumps to the matching bracket on Linux. Ctrl+Shift+B selects the enclosed text and both brackets, including when selecting backwards.

- Closing the last Linux document or choosing Close All Tabs leaves an empty editor in the same window. Reopen Closed Tab also works for the last file.

- On Linux, Ctrl+1 through Ctrl+8 select tabs by position and Ctrl+9 selects the last tab. The numeric keypad also works. Ctrl+Page Up and Ctrl+Page Down cycle through adjacent tabs.

- The Linux editor can highlight four selected phrases at once. Mark Selection in the context menu assigns a style to all case-insensitive matches across open tabs.

- The Linux editor context menu offers clipboard commands, symbol navigation, and Open Path at Cursor. Linux can open a selected path or a quoted include under the caret. Relative paths resolve against the document folder and workspace.

- The Linux status bar shows total lines, selection size and line count, multiple selections, and insert or overwrite mode. Its tooltip includes buffer size and caret byte offset.

- Linux adds a searchable Syntax Language selector for the active tab. The selected language controls highlighting, comments, completions, and the Functions list.

- Linux comment commands use RevPad’s language-specific line and block delimiters. Ctrl+/ also works for XML, HTML, and CSS.

- Alt+W on Linux opens a searchable list of open tabs with their file paths.

- Linux can turn off suggestions while typing while keeping Ctrl+Space available for explicit completion.

- Indent Wrapped Lines on Linux uses the same continuation indentation and wrap markers as Windows and remembers the setting across launches.

- Ctrl+F3 and Ctrl+Shift+F3 on Linux jump between literal occurrences of the selected text.

- Linux adds Use System Theme. GTK controls and editor colors can follow desktop appearance changes while the editor is open.

- The Linux Edit ribbon can join selected lines and split long lines at the editor width.

- Linux Follow File tracks appended and replaced log files, keeping the caret at the end and protecting the tab while following.

- Clear Bookmarks removes the active Linux document’s bookmarks from the gutter and saved preferences.

- Linux Sort Lines supports ordinary and rectangular selections, descending order, case-insensitive comparison, numeric ordering, and duplicate removal.

- Linux adds tabs-to-spaces and spaces-to-tabs conversion at the document’s tab stops. Trailing whitespace can be trimmed from a selection or the whole file in one undo step.

- Linux Document Format now controls tab width, indentation width, and whether indentation uses tabs or spaces for the active document.

- Linux adds a persistent right-margin guide under Other → Right Margin. Set the column to zero to hide it.

- The Linux Edit ribbon can toggle the current fold and collapse or expand all folds. The command palette can toggle a specific nesting level.

- Ctrl+Shift+V opens Linux clipboard history to paste one of the last 20 distinct text entries. The history is kept in memory while RevPad is open.

- Show in File Tree reveals the active Linux document, expanding nested folders as they load.

- Linux adds per-tab read-only mode for browsing files. Reloading a protected tab preserves its protection.

- The Linux View ribbon shows which display options are active. Line numbers can be toggled across tabs and the setting persists across launches.

- Linux can reopen a file with a chosen encoding, including Windows-1252, Latin-1, and BOM-less UTF-16. Subsequent reloads remember the choice for that tab.

- The Linux tab menu can copy a file’s name, full path, or directory and display its size, type, and modification time.

- Linux can restore the previous session’s files, workspace, active tab, and selections on demand or at startup.

- Ctrl+Shift+T on Linux reopens the most recently closed tab with its selection and scroll position. The tab context menu can also close the other tabs or close the window.

- Linux now shares the Windows C++ dark syntax palette and uses RevPad’s language-specific foreground and background colors in both themes.

- The Linux Functions command lists definitions from the active document and jumps to a selected signature, including unsaved functions.

- Linux folder search adds regular expressions, case and whole-word options, and include or exclude file patterns. The Edit ribbon can remove blank lines and place a caret at each selected line ending.

- Linux Find and Replace supports regular expressions, capture groups in replacements, and zero-width matches such as line starts.

- Switch between a C/C++ source file and its header with F4 on Linux. Choose a persistent editor font in the Other ribbon.

- Linux adds document encoding and line-ending conversion, EditorConfig save formatting, printing, snippet completion, and clangd definition previews with back and forward navigation.

- Linux adds an F8 include diagram, an Edit ribbon, a searchable command palette (Ctrl+Shift+P), bookmarks, folding, and persistent dark/light, zoom, and display preferences.
- Linux supports opening multiple files, recent files and folders, drag and drop, Save All, and reload (F5). Changed or deleted files show a notice in their open tab.

- Linux now opens documents in tabs with a workspace tree, line numbers, syntax highlighting, Go to Line, and a line/column indicator. Find in Folder opens matching lines across the workspace, and Replace All supports case and whole-word matching.
- Linux preserves Unicode byte-order marks and line endings, applies EditorConfig indentation settings, and recovers unsaved edits after a crash or **Keep Draft**.
- Review C/C++ on Linux with live Git change markers, F7 change navigation, clangd definition and reference lookup, and Cppcheck findings filtered to changed lines.

- Find text in the Linux editor with Ctrl+F. F3 and Shift+F3 move between matches and wrap at the ends of the document.

- Linux users can save edits, save a copy under a new name, and save modified documents when closing them.

- The Linux preview now starts in dark mode, with a dark editor, contrasting caret and selection, and dark GTK controls on themes that provide a dark variant.

- Added a Linux GTK 3 editor preview with file opening and Undo and Redo ribbon actions and shortcuts.

The downloads include Cppcheck 2.22.0 by the Cppcheck team. [Cppcheck source used in v1.7](https://github.com/cppcheck-opensource/cppcheck/tree/a436ca35ed1887bee789765122b65ed2d7a7e045) ? [RevPad v1.7 build script](https://github.com/mandala-dev/RevPad/blob/v1.7/tools/BuildReview.ps1)

## v1.6

- Ctrl+Shift+F opens Find All in Folder with the search field focused. An empty search folder defaults to the workspace root. F9 toggles the workspace pane.

- Recover unsaved edits in untitled and named tabs. RevPad snapshots changes every five seconds and, by default, on exit. If the original file changed on disk or disappeared, the draft opens separately so you can compare or save it.

The downloads include Cppcheck 2.22.0 by the Cppcheck team. [Cppcheck source used in v1.6](https://github.com/cppcheck-opensource/cppcheck/tree/a436ca35ed1887bee789765122b65ed2d7a7e045) ? [RevPad v1.6 build script](https://github.com/mandala-dev/RevPad/blob/v1.6/tools/BuildReview.ps1)

## v1.5

FastPad is now **RevPad**. The new name reflects its focus on reviewing C/C++ changes in a local Git checkout. It also distinguishes the project from another Windows editor named FastPad. The repository and project website have moved to RevPad, and their previous addresses redirect. This is the first release with the new name on the executable and installers. Existing installed profiles are recognized after upgrading.

- Choose **Other > Code Review** to scan saved C/C++ workspace files with bundled Cppcheck 2.22.0. It reports possible duplicate function bodies across files, numeric literals in conditions, and selected diagnostics such as null-pointer dereferences.
- Duplicate detection ignores formatting, comments, and consistent renaming of parameters and local variables. Preview both locations and open either one in the editor.
- In a Git workspace, the initial view shows findings that overlap changes against HEAD, including new files. Select **Show all findings** to see the rest of the workspace.
- The review window uses native C++ and Win32 controls, with distinct text colors for enabled and disabled actions in the dark theme.

The downloads include Cppcheck 2.22.0 by the Cppcheck team. [Cppcheck source used in v1.5](https://github.com/cppcheck-opensource/cppcheck/tree/a436ca35ed1887bee789765122b65ed2d7a7e045) ? [RevPad v1.5 build script](https://github.com/mandala-dev/RevPad/blob/v1.5/tools/BuildReview.ps1)

## v1.4

- Reduce dependency diagram flicker during hover, panning, and zooming.

- Press F8 or choose Other > File Dependencies for a native diagram of incoming and outgoing C/C++ include chains. Click a workspace path to open it. The diagram shows resolved workspace files by default and remembers the Show unresolved includes checkbox.

- Turn spell checking off by default. The ribbon toggle remembers your preference.

## v1.3

- Center Clear All in the Open Recent header row. Give Open Recent and Open separate large ribbon buttons, and use the same folder-and-clock icon for Open Recent on the ribbon and File menu.

- Make Open Recent group headings and dividers follow the list text color and keep selection on files and folders.

- Pin or unpin a recent file or folder in its row, or click × to remove it from Open Recent.

- Press Alt+F12 again to dismiss the open definition preview.
- Keep an Alt+F12 definition preview open when a delayed mouse-hover timer fires after scrolling or moving the pointer.

- Show a temporary dialog with a horizontally moving indicator during slow clangd lookups.
- Default the editor font to Courier New and use the VS Code Dark 2026 palette for dark C/C++ syntax highlighting.

- Preview a C/C++ definition in a call tip with Alt+F12 or Ctrl+hover. F12 opens the definition and Shift+F12 lists references.
- Find Files and Find in Files remember excluded folder names. Separate names with semicolons (for example, `.git;.svn;build;node_modules`). They match whole directory names, ignoring case.
- Update the document’s modified state before notifying Save and Save All of an edit or undo.
- Workspace context menus forward only menu messages to Explorer handlers. Folder rename and removal notifications now check that the tree still owns an item before removing it.
- Track CMake bracket highlighting for future Lexilla updates with a [sample file](tools/fixtures/cmake-brackets.cmake). [Lexilla issue 400](https://github.com/ScintillaOrg/lexilla/issues/400)

- Single-click a folder in the workspace tree to expand or collapse it. Click `..` to go up one folder.

## v1.2

### C/C++ navigation

- Press F12 to open the definition of the symbol under the caret, or Shift+F12 to find references. FastPad starts clangd on demand and sends it the active buffer and other modified C/C++ tabs before lookup. Multiple matches appear in a file-and-line picker.
- Go to Symbol falls back to the existing name search when semantic lookup is unavailable. A project's compilation database and installed headers improve accuracy. Loose files use fallback compiler flags, and workspace results grow as background indexing progresses.
- Added a compilation database generator for FastPad's own Release x64 editor project. Run `tools/ClangDatabase.ps1` after building to capture Visual Studio's include paths and definitions.

### Editing and navigation shortcuts

- Ctrl+/ toggles comments on the current line or selected lines using the active language's comment syntax. Each toggle is one undo step. Removed the default Ctrl+K, C and Ctrl+K, U chords.
- Alt+O opens the corresponding file, replacing Alt+I. F4 and the Ctrl+K, O chord also work. Find File remains available as a command and gives up its Alt+O binding.

### Windows setup and releases

- On Windows x64, choose **FastPad-1.2-x64-Setup.exe**. Select **Install C/C++ navigation** for an optional download of about 23 MB. Setup places clangd and its builtin headers beside FastPad. Leaving the option unchecked allows an offline editor-only installation.
- Portable users can use clangd on PATH or extract the optional 29.7 MB Windows x64 clangd 23.1.0 ZIP beside FastPad.exe so the executable is at `clangd/bin/clangd.exe`. FastPad checks this local copy first. Packaging verifies the upstream ZIP's SHA-256 checksum and retains the LLVM license.
- GitHub release notes now come from the matching version in this changelog. Earlier notes remain in the repository after release assets are retired. The README now opens with a screenshot and a short guide to review, navigation, and installation.

## v1.1

- Added an editor overlay comparing the buffer with HEAD. Green marks additions, blue marks modified lines and changed words, and a red arrow outlined in yellow opens a deletion preview. F7 and Shift+F7 move between changes. The overlay includes staged, unstaged, and unsaved edits and defaults on for buffers up to 8 MiB and 150,000 lines. Untracked files show a New badge on their tabs.
- Grouped Open Recent into folders first and files second, with a divider and up to 20 entries per group. The File menu and ribbon show the same list. Recent folders reopen in the workspace, dropped folders are recorded once, and startup prunes missing paths.
- Added Scheme highlighting for .scm files using the Lisp lexer with Scheme keywords. Lua highlighting for .lua files was already available.
- Brightened dark syntax colors with orchid keywords, mint strings, and amber numbers. Improved dark ribbon field readability and refreshed the application and document icons.
- Removed Open Random File, Document Summary, browser launch commands, Search Wikipedia, Search Web, Paste HTML, and Title Case, along with associated shortcuts, resources, and translation strings. Explorer, console, and custom launch commands remain.
- Renamed BowPad project and resource files for FastPad, retained upstream attribution, and removed obsolete Coverity tooling. Paused the hosted build, CodeQL, and draft-release workflows in favor of local release preparation. Publishing verifies the replacement and its assets before retiring older GitHub releases and preserves Git tags.

## v1.0

- Forked BowPad 2.9.6 as FastPad, an independently maintained Windows editor. Introduced FastPad application, document, and administrator icons and a separate Windows taskbar identity.
- Made dark mode the first-launch default and added a Dark+-inspired C/C++ palette. Theme selection persists across sessions. Font smoothing defaults off and can be changed immediately from the ribbon.
- Added Git status markers to the workspace tree and tabs when Git is on PATH. Folder dots identify changed descendants, and tooltips distinguish staged and unstaged changes.
- Added single-click opening in the workspace. Dropping a folder on the workspace browses it. Dropping it on the editor opens its immediate files, with confirmation above 20 files.
- Preserved existing line endings on open even when EditorConfig specifies a different convention. The first newline determines what Enter inserts.
- Shipped Windows x64, x86, and ARM64 MSIs and portable ZIPs, a latest-release update manifest, and draft-release tooling. MSIs install for all users with Start menu and classic Explorer context-menu entries. Packages are unsigned.
