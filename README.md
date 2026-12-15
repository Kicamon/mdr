# markread

English | [简体中文](README-ZH.md)

markread is a read-only Markdown viewer for Linux on X11. The executable is `mdr`. It renders documents natively with Qt 6 Widgets, uses a fixed Gruvbox dark theme, and requires no browser engine. It displays local and remote images. Use `--offline` to disable network requests.

Open a local file directly, or use the [local control interface](#source-lines-and-reloading) to follow your editor’s cursor and refresh the preview on save. markread reads the file from disk and never writes to it.

## Demo

![markread displaying a Markdown table and shell commands in the Gruvbox dark theme](https://i1.hdslb.com/bfs/new_dyn/01d86f8821b2375dfb02758302838b21389928486.png@1052w_!web-dynamic.avif)

## Build and run

You need a C++20 compiler, CMake 3.20 or later, pkg-config, and the following development libraries:

- Qt 6.4 or later: Core, Gui, Widgets, Svg, and Network. The GUI uses the XCB platform plugin by default. Qt Network handles image downloads and local Unix domain sockets.
- cmark-gfm and its extensions library, Tree-sitter, and the C grammar (`tree-sitter-c`).
- Optional: Qt Image Formats adds support for WebP and other formats. If CMake finds libavif 1.0 or later, markread can decode AVIF without a Qt AVIF plugin. The demo image may be served as either WebP or AVIF, so both packages are recommended.
- Qt Test for the tests and benchmark, which are enabled by default. To build only the viewer, append `-DBUILD_TESTING=OFF` to the CMake configuration command.

On Arch Linux, install the dependencies with the following commands. The build instructions use Ninja.

```sh
sudo pacman -S --needed gcc cmake ninja pkgconf qt6-base qt6-svg cmark-gfm tree-sitter tree-sitter-c
# Optional: WebP and AVIF support
sudo pacman -S --needed qt6-imageformats libavif
```

From the project root, build markread and open this README:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
./build/mdr README.md
```

After building, run `sh install.sh` to install `mdr` in `~/.local/bin`.

Run `mdr` without a path to open the file picker, or use `mdr --help` to list the command-line options. markread accepts local UTF-8 files with the extensions `.md`, `.markdown`, `.mdown`, `.mkdn`, and `.mkd`, regardless of case.

markread uses system fonts. It does not download fonts or load external themes. Recommended fonts are PT Serif for body text, Maple Mono or JetBrains Mono for code, DejaVu Math TeX Gyre for math, and Source Han Sans or Noto Sans CJK SC for Chinese. See [DesignSystem.cpp](src/DesignSystem.cpp) and [DesignSystem.h](src/DesignSystem.h) for the font and color definitions.

## Controls

The status bar shows the filename on the left and reading progress plus the current block’s source line and column on the right. The outline is collapsed by default. It hides automatically when the window is narrower than 740 pixels or the document has no headings.

| Action | Result |
|--------|--------|
| `Ctrl+O`, click the filename in the status bar, or drop a single file | Open a local Markdown file |
| `Ctrl+B` | Toggle the outline. Click a heading to jump to it. |
| `Ctrl+F` / `Esc` | Open or close case-insensitive search |
| `Enter` / `Shift+Enter` or `F3` / `Shift+F3` | Go to the next or previous match |
| Drag, double-click, `Ctrl+A`, `Ctrl+C` | Select text, select a word, select all, or copy. Formulas copy as TeX source. |
| Mouse wheel, `Space` / `Shift+Space`, `Home` / `End` | Scroll, page down or up, or jump to the start or end |
| Click the upper-right corner of a code block | Copy the entire block |
| Hold `Shift` and scroll inside a code block, or drag its bottom scrollbar | Scroll that block horizontally |

markread follows links to local Markdown files and heading anchors, such as [Typora extensions](#typora-extensions). Relative paths resolve from the current document’s directory. Ordinary web links do not open.

## Remote images

Use standard Markdown image syntax, such as `![Cover](https://example.org/cover.png)`. Images download when they enter the viewport and retain their original aspect ratio. markread detects the format from the image data, not the URL extension. If a download or decode fails, the viewer shows a message and the alt text. Reload the document to retry.

**Use offline mode for untrusted documents** to prevent requests to image servers. Local images and the local control interface still work:

```sh
./build/mdr --offline README.md
```

markread only downloads images over `http://` and `https://`. It sends neither cookies nor a `Referer` header. Each request times out after 15 seconds. The viewer follows up to five redirects and rejects redirects from HTTPS to HTTP.

## Source lines and reloading

To open a file at a specific line, use `--line`. No control socket is required.

```sh
./build/mdr README.md --line 40
```

To control a running window, give it an instance name with `--listen`. Once the window opens, send commands with `--remote`:

```sh
./build/mdr README.md --listen preview --line 40 &

# Jump in the same window without rereading the file
./build/mdr --remote preview --line 80

# Reload from disk and try to keep the top of the viewport in place
./build/mdr --remote preview --reload

# Reload first, then jump to the requested line
./build/mdr --remote preview --reload --line 60
```

- Line numbers start at 1 and refer to physical lines in the source file, not wrapped screen lines or offsets within a code block. The viewer tries to place the target one-third of the way down the viewport. For a blank line, it selects the nearest visible content, preferring the preceding line in a tie. A line past the end of the file maps to the last available content.
- Reloading runs in the background. The new document replaces the old one only on success. If reading fails, the current document stays visible and no dialog appears. If you open another file in the same window, subsequent commands apply to the **current file**.
- Instance names must be 1–64 characters long and may contain ASCII letters, digits, `_`, `-`, and `.`. They cannot start with a dot. Use a different name for each window. `--remote` does not open a window, steal focus, or require `DISPLAY`. It exits with status 0 on success and a nonzero status on failure.

### Local control protocol

Only `--listen NAME` enables the Unix domain socket. Its default path is `$XDG_RUNTIME_DIR/markread/NAME.sock`, with Qt selecting the runtime directory. Only the current user can access the socket. The viewer does not open a network port.

For frequent editor updates, reuse one connection. Send `goto` when the cursor moves to a different line and `reload` with the current line number after saving. Each request and response is a single UTF-8 JSON object followed by a newline. Each request is limited to 4096 bytes, including the newline.

```jsonl
{"cmd":"goto","line":80}
{"cmd":"reload"}
{"cmd":"reload","line":60}
```

Requests on the same connection run in order. A successful `reload` response is sent only after the document has loaded and any requested jump is complete. Later navigation requests wait for loading to finish. `--remote` prints the response to standard output, for example `{"ok":true}` or `{"ok":false,"error":"invalid_line"}`.

| Error code | Meaning |
|------------|---------|
| `invalid_json`, `unknown_command` | The request is not a JSON object, or the command is unknown. |
| `invalid_line` | A required line number is missing, or the value is not a positive integer. |
| `no_document` | No file is open in the window. |
| `reload_failed`, `superseded` | Reloading failed, or opening another file took precedence. |
| `request_too_large` | The request exceeds the size limit. The server closes the connection. |

## Typora extensions

| Markdown | Rendered in markread |
|----------|----------------------|
| `==Highlighted **bold** text==` | ==Highlighted **bold** text== |
| `H~2~O`, `x^2^`, `~~deleted~~` | H~2~O, x^2^, ~~deleted~~ |
| `<u>Underline</u>`, `<kbd>Ctrl</kbd>` | <u>Underline</u>, <kbd>Ctrl</kbd> |
| `:smile:`, `:rocket:`, `:heart:` | :smile:, :rocket:, :heart: |

- Put `[toc]` or `[TOC]` in its own paragraph to insert a clickable table of contents, independent of the sidebar.
- Reference a footnote with `[^id]` and define it in a separate paragraph with `[^id]: Footnote text`. Hover over the reference to preview the note, click to jump to it, and click ↩ to return to the first reference.
- Escape spaces in subscripts and superscripts with a backslash, as in `X~long\ text~`. To display literal markup, use inline code or escape the opening marker, as in `\==literal==`.
- markread recognizes a small set of inline formatting tags without attributes, including `<mark>`, `<sub>`, `<sup>`, `<u>`, `<kbd>`, and `<br>`. It does not execute HTML, scripts, or styles. It supports common emoji shortcodes and leaves unknown names unchanged.

## Implementation and limitations

- **Parsing:** A worker thread uses cmark-gfm to build a block model. Supported elements include headings, inline formatting, blockquotes, nested lists, task lists, thematic breaks, code, and GFM tables. Tables are laid out one row at a time. Images in body text become separate blocks.
- **Layout and rendering:** `LayoutEngine` uses a Fenwick tree to track estimated and measured heights, locate blocks by scroll position, and cache `QTextLayout` objects near the viewport. `RenderEngine` paints only visible blocks and code lines, without creating a widget for every paragraph. Very long paragraphs are split into smaller pieces. Search does not span blocks or splits.
- **Syntax highlighting:** The build detects Tree-sitter grammars through pkg-config. C is required. C++, Lua, Python, JavaScript, TypeScript, JSON, Rust, Go, and Bash are optional. C++ falls back to the C grammar. Other missing grammars fall back to basic token coloring or plain text. Blocks over 16 Ki UTF-16 code units are highlighted in the background. Blocks over 512 Ki skip highlighting but still support scrolling and copying.
- **Images:** `ImageManager` downloads up to three images at once. Local and remote images share background decoding and a 64 MiB memory cache. The size limit is 32 MiB per image and 4 MiB for SVG. SVGs containing external references, DTDs, or embedded images are rejected. Opening or reloading a document cancels outstanding requests. When an image finishes decoding, only the blocks that use it need a new layout.
- **Math and diagrams:** The local math renderer draws `$...$` and `$$...$$` directly from vector paths and also supports SVG output. It supports subscripts, superscripts, fractions, radicals, sums, limits, piecewise functions, and common symbols. It is not a full LaTeX engine and runs neither macros nor external commands. Unsupported commands remain as text where possible. Mermaid fences display as code.

## Tests and benchmarks

The default build produces `reader-tests` and `reader-bench`. CTest uses Qt’s offscreen backend, so it does not need a graphical session:

```sh
ctest --test-dir build --output-on-failure
```

Use Xvfb to test X11 rendering or run benchmarks. On Arch Linux, install `xorg-server-xvfb` and `xorg-xauth`. If you already have an X11 session, omit `xvfb-run -a`.

```sh
QT_QPA_PLATFORM=xcb xvfb-run -a ./build/reader-tests
QT_QPA_PLATFORM=xcb xvfb-run -a ./build/reader-bench README.md
QT_QPA_PLATFORM=xcb xvfb-run -a ./build/reader-bench
```

`reader-bench` accepts a local Markdown file. Without a path, it generates a mixed-content document of about 10 MiB in a temporary directory. It reports the time from entry into `main` to window initialization, the time from opening the file to the first content paint, the 95th-percentile latency for 120 scrolls and 120 jumps measured separately, and peak process RSS.

The measurements include Qt and parse-tree overhead. They exclude executable loading, the file picker, and display presentation latency. They do not represent a guaranteed cold-start time.
