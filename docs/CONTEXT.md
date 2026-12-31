# 代码上下文压缩：项目地图

- 范围: `G:/Code/Infact`（InFact 虚拟机 + ShowCool 终端）
- 文件数: 16 个源文件（C++ 10 个、InFact 汇编 6 个）  语言: C++17 / InFact 汇编
- 压缩: 原始约 49,000 tokens → 压缩后约 1,200 tokens（压缩比 ≈ 41x）

## 整体结构

单进程、零依赖的终端虚拟机。`src/` 里的宿主程序既实现 32 位 CPU（8 MB RAM、自研变长指令集、异常向量表、系统调用），也提供终端 I/O、行编辑/补全、虚拟文件系统和诊断输出。`ShowCool` 有两种形态：宿主端的调试监视器，以及用 InFact 汇编写的客户机内核 `os/kernel.inf`（表格驱动的 shell）。两者共用同一个行编辑器，客户机通过系统调用把命令表注册给宿主，补全永远与内核一致。

## 模块职责

| 模块/文件 | 职责 | 关键导出 |
|-----------|------|----------|
| `src/infact.h` | 内存布局常量、操作码、异常号、系统调用号、诊断种类、`Image`、`VM` | `VM` `Image` `SYS_*` `DIAG_*` |
| `src/vm.cpp` | CPU 取指/译码/执行、内存检查、异常分发、系统调用实现、`IFB1` 映像读写、`exec` 帧管理 | `VM::step/run/reset/loadImage` `Image::read/parse/save` |
| `src/isa.cpp` `src/isa.h` | 指令描述表、助记符/操作码双向查找、别名、反汇编单条指令 | `opInfoByName/ByOp` `disasmOne` |
| `src/asm.cpp` `src/asm.h` | 两遍汇编器：第一遍定长度与符号，第二遍求值并输出；结构化诊断（行列+提示） | `assemble(...)` `AsmDiag` |
| `src/host.cpp` `src/host.h` | 控制台输出与列跟踪、原始按键/行编辑、Tab 补全、虚拟文件系统沙箱、彩色诊断、宿主路径补全 | `Host` `makeCompleter` `CompletionSpec` |
| `src/showcool.cpp` | 入口、命令行参数、监视器命令分发、运行循环与异常展示、自动补全规格 | `main`（约 50 个监视器命令） |
| `os/kernel.inf` | InFact OS 内核：启动、异常处理、shell 主循环、命令表、全部 shell 命令 | `start` `shell` `cmdtable` `cmdlist` |
| `examples/*.inf` | 示例用户程序（hello/fib/echo/colors/crash），加载地址 `0x00040000` | `start:` 入口 |
| `build.bat` `CMakeLists.txt` | 构建：g++ 编译 + 调 `--asm` 汇编内核与示例 | — |

## 公共 API（签名）

- `VM::Stop VM::step() / run()`：单步 / 连续执行，返回停机原因（Halt/Exit/Break/Monitor/Exception/Interrupted）。
- `bool VM::loadImage(const Image&, std::string* err)` 与 `Image::parse/read/save`：`IFB1` 映像（16 字节头 + 负载）。
- `bool assemble(const std::string& src, const std::string& name, Image* out, std::vector<AsmDiag>* diags, std::string* err)`。
- `std::string disasmOne(const uint8_t* mem, size_t size, uint32_t addr, uint32_t* len)`。
- `Host::lineEdit(prompt, echo, hist, intr, const Completer*)`：交互输入；`makeCompleter(Host*, const CompletionSpec&)`。
- `Host::diag(kind, subject, detail)` / `suggest(word, words, max)`：统一彩色诊断与纠错建议。
- 客户机 → 宿主：`syscall n`，参数 `r0`–`r3`，返回值 `r0`。`SYS_CMDS(24)` 注册命令表，`SYS_DIAG(25)` 输出诊断，`SYS_HIST(26)`/`SYS_DATE(27)`。

## 外部依赖

- 无第三方库。仅 C++17 标准库与平台控制台 API（Windows：`conio.h`/`windows.h`；其他平台：`termios.h`）。
- 构建需要 MinGW-w64 g++（`-static-libgcc -static-libstdc++`），或用 CMake。

## 入口与数据流

- 入口: `src/showcool.cpp:main` → 解析 `--boot/--asm/--image/--run/--trace/--fs` → `Host::init` → 监视器循环或 `doLoad` + `runVM`。
- 数据流: 终端按键 → `Host::lineEdit`（补全来自 `CompletionSpec`）→ 监视器命令 / `SYS_GETS` → 内核 `shell` 解析命令行 → `cmdtable` 分发到 `do_xxx` → 系统调用（`SYS_FOPEN`/`READ`/`WRITE`/`LIST`/`PUTS`…）→ `Host` 落到 `disk/`、`outBuf` 或宿主文件。
- 用户程序：`exec` 把 `disk/*.bin` 载入 `0x00040000`，压入 `EXEC_RETURN` 哨兵并记录 `ExecFrame`；`ret` 或异常退出后由 `popExecFrame` 恢复内核栈。Ctrl+C 经 `Host::interrupted` 让 `run()` 以 `Stop::Interrupted` 返回，状态保留可 `cont`。

## 值得注意的实现

- 内存映射硬编码：`0x00–0x3F` 空指针保护、`0x40` 向量表、`0x80` 系统信息块、`0x1000` 内核、`0x40000` 用户程序、`0x80000` 内核工作区、`0x100000` 堆、`0x400000` 栈下界。
- 异常无嵌套：`raise()` 把异常号/PC/地址写入系统信息块并跳向量，`inHandler` 防止重入；内核处理完后用 `SYS_EXCDONE` 重新武装。
- 内核命令表与 `cmdlist` 字符串需同时维护；`cmdlist` 里带 `*` 后缀表示参数是文件名，供补全与 did-you-mean 使用。
- 所有 shell 报错走 `SYS_DIAG`，由宿主格式化着色，汇编里不拼错误文本。
- 颜色默认仅 tty 开启，受 `INFACT_COLOR=1/0`、`NO_COLOR` 控制；宿主跟踪光标列以便原地重绘提示符。

## 开放问题 / 技术债

- 无 MMU 和内存保护，内核与用户程序共享地址空间。
- 文件系统是宿主半虚拟化服务（`disk/`），不是块设备。
- `exec` 只接受加载地址 `0x00040000` 的映像。
- 行编辑/历史/补全由宿主提供，不是内核自身实现；管道输入时不启用。
- 汇编器不支持宏、条件汇编、多源文件；`.equ` 须先定义后使用。
- 非 ASCII 路径在报错信息里可能乱码（控制台编码差异，不影响读写）。
- 仓库尚未包含自动化测试；验证依赖管道脚本与临时 tty 钩子。
