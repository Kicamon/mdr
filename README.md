# markread

markread 是面向 Linux X11 的只读 Markdown 阅读器，可执行文件名为 `mdr`。它用 Qt 6 Widgets 原生绘制文档，固定使用 Gruvbox 深色配色，不依赖浏览器内核。支持本地图片和 HTTP/HTTPS 图片，使用 `--offline` 可禁止网络请求。

可以直接打开本地文件，也可以让编辑器通过[本地控制接口](#行号定位与刷新)同步光标行号、保存后刷新预览。阅读器只读取磁盘上的内容，不会写回文件。

## Demo
![mdr](https://i1.hdslb.com/bfs/new_dyn/01d86f8821b2375dfb02758302838b21389928486.png@1052w_!web-dynamic.avif)

## 构建与运行

需要支持 C++20 的编译器、CMake 3.20+、pkg-config，以及以下开发库：

- Qt 6.4+：Core、Gui、Widgets、Svg、Network。图形界面默认使用 XCB 平台插件；Qt Network 用于下载图片和本地 Unix 域套接字。
- cmark-gfm 及其 extensions 库、Gumbo（`gumbo-parser`，解析内嵌 HTML）、Tree-sitter 和 C 语法库（`tree-sitter-c`）。
- 可选：Qt Image Formats 提供 WebP 等格式支持；构建时如找到 libavif 1.0+，即使没有 Qt AVIF 插件也能解码 AVIF。本 README 顶部的图片可能返回 WebP 或 AVIF，建议安装这两个依赖。
- 默认启用测试和基准程序，需要 Qt Test。只构建阅读器时，在 CMake 配置命令末尾加 `-DBUILD_TESTING=OFF`。

在 Arch Linux 上安装依赖（以下构建命令使用 Ninja）：

```sh
sudo pacman -S --needed gcc cmake ninja pkgconf qt6-base qt6-svg cmark-gfm gumbo-parser tree-sitter tree-sitter-c
# 可选：WebP、AVIF
sudo pacman -S --needed qt6-imageformats libavif
```

在项目根目录构建，直接用本 README 试读：

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
./build/mdr README.md
```

也可以用 `sh install.sh`直接安装到`~/.local/bin`


不传文件路径时会弹出文件选择器。`--help` 可查看命令行参数。支持本地 UTF-8 文件，扩展名为 `.md`、`.markdown`、`.mdown`、`.mkdn` 或 `.mkd`，不区分大小写。

程序使用系统字体，不下载字体或加载外部主题。中文可用思源黑体或 Noto Sans CJK SC，正文、代码和公式分别推荐 PT Serif、Maple Mono 或 JetBrains Mono、DejaVu Math TeX Gyre。配色和字体定义见 [DesignSystem.cpp](src/DesignSystem.cpp) 和 [DesignSystem.h](src/DesignSystem.h)。

## 常用操作

底部状态栏左侧是文件名，右侧是阅读进度和当前内容块在源文件中的行列。目录默认收起；窗口宽度不足 740 像素或文档没有标题时，侧栏自动隐藏。

| 操作                                       | 功能                                              |
|--------------------------------------------|---------------------------------------------------|
| `Ctrl+O`、点击状态栏文件名、拖入单个文件   | 打开本地 Markdown                                 |
| `Ctrl+B`                                   | 显示或隐藏目录，点击标题跳转                      |
| `Ctrl+F`、`Esc`                            | 打开或关闭查找，匹配时忽略大小写                  |
| `Enter` / `Shift+Enter`、`F3` / `Shift+F3` | 查找下一处 / 上一处                               |
| 拖选、双击、`Ctrl+A`、`Ctrl+C`             | 选择文字、选择词、全选、复制；公式复制为 TeX 源文 |
| 滚轮、空格 / `Shift+空格`、`Home` / `End`  | 滚动、翻页、跳到开头 / 末尾                       |
| 点击代码块右上角                           | 复制整块代码                                      |
| 在代码块内按住 `Shift` 滚动或拖动底部滑块  | 独立横向滚动该代码块                              |

支持本地 Markdown 链接和标题锚点，例如[跳到扩展语法示例](#typora-扩展语法)。相对路径基于当前文档所在目录解析。不打开普通远程链接。

## 远程图片

使用标准 Markdown 图片语法，例如 `![封面](https://example.org/cover.png)`。图片进入视口时自动下载，完成后按原始宽高比显示。图片格式按实际内容识别，不依赖网址后缀。下载或解码失败时显示提示和替代文字，重新加载文档可重试。

**打开不受信任的文档时，建议使用离线模式**，避免图片服务器收到请求。离线模式仍可显示本地图片，也不影响本地控制接口：

```sh
./build/mdr --offline README.md
```

只下载使用 `http://` 或 `https://` 的图片，不发送 Cookie 或 Referer。单次请求限时 15 秒，最多跟随 5 次重定向，不允许从 HTTPS 降级到 HTTP。

## 行号定位与刷新

只需打开文件并定位时，无需启动控制接口：

```sh
./build/mdr README.md --line 40
```

要控制已打开的窗口，先用 `--listen` 指定实例名。窗口打开后再执行 `--remote` 命令：

```sh
./build/mdr README.md --listen preview --line 40 &

# 在同一窗口中跳转，不重新读取文件
./build/mdr --remote preview --line 80

# 重读磁盘文件，尽量保留视口顶部的位置
./build/mdr --remote preview --reload

# 等新文档载入后，定位到指定行
./build/mdr --remote preview --reload --line 60
```

- 行号从 1 开始，指源文件的物理行，不是屏幕换行后的行号，也不是代码块内的相对行号。目标尽量显示在视口高度的 1/3 处。空行取最近的可定位内容，等距时取前一行；超过文件末尾时取最后一条可定位内容。
- 刷新在后台进行，成功后替换文档。读取失败时保留原文档，不弹出对话框。若在阅读器中打开了其他文件，后续命令作用于窗口中的**当前文件**。
- 实例名可用 1–64 个 ASCII 字母、数字、`_`、`-` 或 `.`，不能以点开头。多个窗口使用不同实例名。`--remote` 不创建窗口、不抢占焦点，也不需要 `DISPLAY`。成功时退出码为 0，失败时非零。

### 本地控制协议

仅 `--listen NAME` 启用 Unix 域套接字，默认路径为 `$XDG_RUNTIME_DIR/markread/NAME.sock`（运行目录由 Qt 选择）。仅限当前用户访问，不开放网络端口。

编辑器需要频繁同步行号时，建议复用一条连接，光标换行时发送 `goto`，保存后发送带行号的 `reload`。请求和响应各占一行 UTF-8 JSON，以换行符结束。每条请求含换行最多 4096 字节。

```jsonl
{"cmd":"goto","line":80}
{"cmd":"reload"}
{"cmd":"reload","line":60}
```

同一连接上的请求按顺序执行。刷新成功响应在新文档载入并完成定位后发出，后续定位请求会等待加载结束。`--remote` 将收到的响应写到标准输出，例如 `{"ok":true}` 或 `{"ok":false,"error":"invalid_line"}`。

| 错误码                            | 含义                                     |
|-----------------------------------|------------------------------------------|
| `invalid_json`、`unknown_command` | 请求不是 JSON 对象，或命令无法识别       |
| `invalid_line`                    | 缺少必填行号，或行号不是有效的正整数     |
| `no_document`                     | 窗口还没有打开文件                       |
| `reload_failed`、`superseded`     | 刷新失败，或刷新被打开其他文件的操作取代 |
| `request_too_large`               | 请求超长，服务端将断开连接               |

## Typora 扩展语法

| 写法                               | 阅读效果                       |
|------------------------------------|--------------------------------|
| `==重点 **加粗**==`                | ==重点 **加粗**==              |
| `H~2~O`、`x^2^`、`~~删除~~`        | H~2~O、x^2^、~~删除~~          |
| `<u>下划线</u>`、`<kbd>Ctrl</kbd>` | <u>下划线</u>、<kbd>Ctrl</kbd> |
| `:smile:`、`:rocket:`、`:heart:`   | :smile:、:rocket:、:heart:     |

- 单独一段写 `[toc]` 或 `[TOC]`，可在文内生成可点击目录，与侧栏独立。
- 正文用 `[^id]` 引用脚注，另起一段写 `[^id]: 脚注内容`。悬停可预览，点击可跳转，点击脚注后的 ↩ 返回首次引用。
- 上下标内的空格用反斜杠转义，如 `X~long\ text~`。若要显示原始标记可使用行内代码或反斜杠转义，如 `\==原样显示==`。
- 表情短码支持常用子集，未知名称保留原文。

## 内嵌 HTML

Markdown 中可以混用常见 HTML 标签。例如，下面的标题会进入目录，图片居中显示，点击图片可跳转到本地文档：

```html
<h2 id="preview">预览</h2>
<p align="center">
  <a href="guide.md"><img src="preview.png" alt="使用指南" width="60%"></a>
</p>
```

- 行内格式：`strong/b`、`em/i`、`u/ins`、`del/s/strike`、`code/tt/samp`、`kbd`、`mark`、`sub/sup`、`br`。链接和图片沿用 Markdown 的路径及离线规则；图片的 `width` 可用像素数或百分比限制最大宽度。
- 块级排版：`h1`–`h6`、`p`、`div`、`center`、`hr`、`blockquote`、`ul/ol/li`、`pre/code` 和等列数的简单表格。支持 `align="left|center|right"`；`details` 的内容始终展开，`summary` 加粗。
- 按 CommonMark 规则划分 HTML 块，建议与相邻 Markdown 用空行分隔。代码围栏内的 HTML 保持原文。不会执行脚本、事件处理器或 CSS；不支持的块（例如合并单元格的表格）按源码显示。

## 实现与边界

- 工作线程用 cmark-gfm 生成块模型，支持标题、行内格式、引用、嵌套列表、任务列表、分隔线、代码和 GFM 表格。表格以行为单位布局，图片在正文中独立成块。
- `LayoutEngine` 用树状数组维护估计高度和实测高度，按滚动位置查找块，缓存视口附近的 `QTextLayout`。`RenderEngine` 只绘制可见块和代码行，不会为每段创建控件。极长段落分片排版，搜索不跨块或分片。
- Tree-sitter 语法在构建时通过 pkg-config 检测。除 C 外可选 C++、Lua、Python、JavaScript、TypeScript、JSON、Rust、Go 和 Bash。未安装 C++ 语法时近似使用 C；其余缺失语法时使用简单词法着色或纯文本。超过 16 Ki 个 UTF-16 码元的代码块在后台高亮；超过 512 Ki 则跳过高亮，仍可滚动和复制。
- `ImageManager` 最多同时下载 3 张图片，本地和远程图片共用后台解码与 64 MiB 内存缓存。单张图片上限为 32 MiB，SVG 上限为 4 MiB。拒绝含外部引用、DTD 或嵌套图片的 SVG。切换或刷新文档时取消旧请求，图片解码后仅重新布局关联的内容块。
- `$...$` 和 `$$...$$` 由本地数学排版器直接绘制矢量路径，也可输出 SVG，支持上下标、分式、根式、求和、极限、分段函数和常用符号。它不是完整的 LaTeX 引擎；不执行宏或外部命令。不支持的命令尽量保留为文本，Mermaid 围栏按代码显示。

## 测试与性能复测

默认构建会生成 `reader-tests` 和 `reader-bench`。CTest 使用 Qt 的 offscreen 后端，无需图形会话：

```sh
ctest --test-dir build --output-on-failure
```

要验证 X11 绘制或复测性能，可使用 Xvfb（Arch Linux：`xorg-server-xvfb` 和 `xorg-xauth`）。已有 X11 会话时可以省去 `xvfb-run -a`。

```sh
QT_QPA_PLATFORM=xcb xvfb-run -a ./build/reader-tests
QT_QPA_PLATFORM=xcb xvfb-run -a ./build/reader-bench README.md
QT_QPA_PLATFORM=xcb xvfb-run -a ./build/reader-bench
```

基准程序可接受一个本地 Markdown 文件路径；不传路径时在临时目录生成约 10 MiB 的混合文档。它输出从进入 `main` 到窗口初始化的时间、打开文件至正文首次绘制的时间、各 120 次连续滚动和跨页跳转的 P95 耗时，以及进程峰值 RSS。数据包含 Qt 和解析树开销，不包含程序装载、文件选择器或显示器呈现延迟，不等同于冷启动保证。
