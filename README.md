# InFact 虚拟机 / ShowCool 终端

一台自研指令集的 32 位虚拟机，配套一个纯终端环境。

- **InFact** —— 虚拟机本体：16 个通用寄存器 + PC/SP/FLAGS、变长字节码、异常向量表、系统调用。
- **ShowCool** —— 终端程序。它有两层：
  - 宿主端的**监视器**（汇编、反汇编、单步、断点、寄存器、内存、执行跟踪）
  - 跑在虚拟机里的 **ShowCool shell**（用 InFact 汇编写的内核 `os/kernel.inf`）

没有图形界面，全部交互都在终端里完成。C++17 实现，零第三方依赖。

```
ShowCool> boot
[booting G:\Code\Infact\disk/kernel.bin]
+----------------------------------------------+
|   InFact OS 1.1   //   ShowCool shell        |
+----------------------------------------------+
  type 'help' for commands, TAB completes them
ShowCool$ exec fib.bin
0 1 1 2 3 5 8 13 21 34 55 89
ShowCool$ halt
system halted.
```

## 目录结构

```
G:\Code\Infact\
  src\          虚拟机与终端的 C++ 源码
    infact.h      内存布局、指令码、系统调用号、VM 类
    vm.cpp        CPU 核心：取指/译码/执行、内存检查、异常、系统调用
    isa.cpp       指令集描述表
    asm.cpp       两遍汇编器
    disasm.cpp    反汇编器
    host.cpp      宿主服务：控制台、行编辑器、虚拟文件系统、时钟
    showcool.cpp  终端主程序（监视器 + 启动器）
  os\kernel.inf  InFact OS 内核（ShowCool shell，InFact 汇编）
  examples\      示例程序（hello / fib / echo / colors / crash）
  disk\          虚拟磁盘：客户机看到的文件系统根目录
  bin\           编译产物 showcool.exe
  build.bat      一键构建（编译 + 汇编内核 + 汇编示例）
  run.bat        启动并直接引导内核
  CMakeLists.txt CMake 构建
```

## 构建与运行

需要 MinGW-w64 的 g++（已用 g++ 16.2 验证）。

```bat
build.bat                  :: 编译 showcool，汇编内核和示例
bin\showcool.exe --boot    :: 启动并引导内核（等价于 run.bat）
bin\showcool.exe           :: 只进监视器，自己敲 boot
```

也可以用 CMake：

```bat
cmake -B build && cmake --build build
```

命令行选项：

| 选项 | 作用 |
| --- | --- |
| `--boot` | 启动后立即引导 `disk/kernel.bin` |
| `--image <file>` | 启动时载入映像 |
| `--run` | 载入后直接运行 |
| `--trace` | 运行时逐条显示指令 |
| `--fs <dir>` | 指定虚拟磁盘根目录（默认 `<exe目录>/disk`，找不到时试 `../disk`） |
| `--asm <src> [out]` | 汇编源文件后退出 |

环境变量：`INFACT_COLOR=1` 强制开颜色（输出被重定向时默认关闭），`INFACT_COLOR=0` 或 `NO_COLOR` 关闭颜色。

## Tab 自动补全

监视器和 shell 的行编辑器都支持 Tab：

- 第一个词补全命令名；有多个候选时先补到公共前缀，没有进展就把候选按多列列出来
- 参数按命令补全：磁盘文件名（`cat`、`cp`、`rm`、`exec`…）、宿主路径（`asm`、`load`、`source`、`fs`）、固定词表（`trace on|off`）；数值参数（地址、长度）不补全
- 唯一匹配时自动补完并加一个空格；没有任何候选时响铃
- shell 的命令表是内核启动时用 `SYS_CMDS` 注册给宿主的，所以补全和“did you mean”建议永远和内核里的命令一致

行编辑器另外支持：方向键移动、Home/End、Delete、Ctrl+U 清行、Ctrl+L 清屏、上下键翻历史。

## 报错反馈

所有报错都带颜色和修复建议：

```
error: unknown command 'lss'
       did you mean 'ls' or 'cls'?
hint:  type 'help' to see the 37 available commands
```

- **监视器 / shell**：参数个数不对会打印 `usage:` 行；数字写错会说明“期望十进制或十六进制”；未知命令用编辑距离给出最接近的命令；文件错误区分 `no such file` / `is a directory` / `path escapes the virtual disk` / `absolute paths are not allowed`
- **汇编器**：给出 `文件:行:列`、出错的源码行、红色插入符和 `hint:`（拼错的指令建议正确写法、未定义符号列出已知符号、寄存器/内存操作数写法提示）；两遍都会跑完，一次报出全部错误
- **虚拟机异常**：说明具体原因（例如 `read of 4 bytes at 0x0000000A is inside the null guard page`），并附上出错指令的反汇编、寄存器现场和排查提示
- **内核 panic**：打印异常号和名称（divide by zero / invalid instruction / memory fault / stack overflow）、出错 PC 与地址，并提示 shell 仍然存活
- shell 的报错统一走 `SYS_DIAG` 系统调用，由宿主格式化并着色，内核只负责传“错误种类 + 主体 + 细节”

## ShowCool 监视器（宿主端）

| 命令 | 作用 |
| --- | --- |
| `boot [image]` | 载入 `disk/kernel.bin`（或指定映像）并运行 |
| `asm <src> [out]` | 把 `.inf` 汇编成映像 |
| `load <image>` | 载入映像但不运行 |
| `loadbin <file> <addr>` | 把磁盘上的原始字节装到指定地址 |
| `save <addr> <len> <file>` | 把一段内存写成磁盘文件 |
| `run [addr]` | 从 PC（或指定地址）开始运行 |
| `cont` | 从断点 / 中断 / `mon` 请求处继续 |
| `step [n]` | 单步 n 条指令 |
| `trace [on\|off]` | 运行时打印每条指令 |
| `regs` | 寄存器与标志位 |
| `set <reg> <value>` | 修改寄存器（`r0`–`r15`、`pc`、`sp`、`flags`） |
| `mem <addr> [len]` | 十六进制内存转储 |
| `dis [addr] [n]` | 反汇编 |
| `stack [n]` | 转储栈上的 n 个字（是代码地址时附带反汇编） |
| `poke <addr> <value>` | 写一个 32 位字 |
| `fill <addr> <len> <byte>` | 用一个字节填充一段内存 |
| `search <text\|0xhex> [addr] [len]` | 在内存里搜索文本或十六进制字节串 |
| `break <addr>` / `breaks` / `del <addr>` | 断点管理 |
| `reset` | 复位机器 |
| `fs [dir]` | 查看/切换虚拟磁盘根目录 |
| `ls` / `cat <file>` | 查看虚拟磁盘上的文件 |
| `echo <text...>` | 输出文本 |
| `source <file>` | 逐行执行脚本文件里的监视器命令 |
| `history` | 命令历史 |
| `isa` | 列出全部指令、编码和别名 |
| `syscalls` | 列出全部系统调用及参数约定 |
| `map` / `colors` | 内存布局 / 16 种前景色示例 |
| `info` / `cls` / `ver` / `help` / `quit` | 杂项 |

客户机运行过程中按 **Ctrl+C** 会立刻回到监视器，机器状态保留，可以用 `regs` / `dis` / `step` 检查后 `cont` 继续。

## ShowCool shell（跑在虚拟机里）

| 命令 | 作用 |
| --- | --- |
| `help` / `?` | 命令列表 |
| `echo <text>` | 输出文本 |
| `ver` / `sysinfo` / `banner` | 版本、版本+运行时间+内存布局、启动横幅 |
| `clear` / `cls` | 清屏 |
| `ls` / `dir` | 列出磁盘文件及大小 |
| `cat <file>` | 输出文件内容 |
| `head <file> [n]` | 输出前 n 行（默认 10） |
| `grep <text> <file>` | 输出包含 text 的行 |
| `wc <file>` | 统计行数、词数、字节数 |
| `hexdump <file>` | 十六进制 + ASCII 转储 |
| `stat <file>` | 文件大小 |
| `touch <file>` | 创建空文件（不截断已有内容） |
| `write <file>` | 逐行写入，单独一行 `.` 结束 |
| `cp <src> <dst>` / `mv <src> <dst>` | 复制 / 移动文件 |
| `rm <file>` | 删除文件 |
| `exec <image>` | 载入并运行一个用户程序映像 |
| `mem` | 内存布局 |
| `dump <addr> [len]` | 十六进制转储内存 |
| `peek <addr>` / `poke <addr> <value>` | 读写一个 32 位字 |
| `calc <a> <op> <b>` | 四则运算（`+ - * / %`，除数为 0 会报错而不是 panic） |
| `uptime` / `date` / `sleep <ms>` | 运行秒数 / 墙上时钟 / 暂停 |
| `rand` / `history` | 随机数 / 命令历史 |
| `color <0-15>` | 设置前景色（不带参数复位） |
| `mon` | 挂起并回到宿主监视器 |
| `reboot` | 热重启内核 |
| `halt` / `exit` / `quit` | 关机 |

用户程序通过 `exec` 运行时像一个函数调用：程序用 `ret` 返回，`r0` 是退出码（非 0 时 shell 会打印 `exit code N`）。程序里调用 `SYS_EXIT` 同样只是返回 shell。

## 机器架构

- 32 位字长，小端，字节寻址，默认 8 MB RAM
- 寄存器：`r0`–`r15`、`pc`、`sp`、标志位 `Z N C V`（汇编里 `sp` 可以当寄存器用）
- 指令变长，1–7 字节：`[opcode][操作数…]`，立即数/地址一律 32 位
- 空指针保护：访问 `0x00`–`0x3F` 触发内存异常
- 异常通过中断向量表分发；向量为 0 或处理中再次异常 → 机器停机

### 内存布局

| 地址 | 用途 |
| --- | --- |
| `0x00000000`–`0x0000003F` | 空指针保护区（访问即异常） |
| `0x00000040` | 中断向量表，16 项 × 4 字节 |
| `0x00000080` | 系统信息块：最近异常号 / 出错 PC / 出错地址 |
| `0x00001000` | 内核映像 |
| `0x00040000` | 用户程序映像（`exec` 强制要求加载地址为此） |
| `0x00080000` | 内核工作区（命令行、argv、I/O 缓冲） |
| `0x00100000` | 堆（`SYS_MALLOC`，4 MB 上限） |
| `0x00400000` | 栈下界（越界报栈溢出） |
| `0x00800000` | 栈顶 |

### 异常

| 号 | 名称 | 触发条件 |
| --- | --- | --- |
| 0 | divide by zero | 除法/取模除数为 0 |
| 1 | invalid opcode | 未知指令码、非法系统调用号 |
| 2 | memory fault | 空指针、越界读写、字符串越界 |
| 3 | stack overflow | 栈指针跌破 `0x00400000` |

内核启动时把 `exc_handler` 写进全部 16 个向量。异常发生时硬件把异常号、出错 PC、出错地址写进系统信息块并跳到处理程序；处理程序打印 `kernel panic` 后调用 `SYS_EXCDONE` 重新武装向量并回到 shell。如果异常发生时正在 `exec` 用户程序，虚拟机会先丢弃该程序的栈帧并恢复内核栈。

### 指令集

| 类别 | 指令 |
| --- | --- |
| 传送 | `mov rd, rs`　`li rd, imm`　`lea rd, [base+off]` |
| 访存 | `ld8` `ld16` `ld32` `lds8` `lds16`（零扩展/符号扩展）　`st8` `st16` `st32` |
| 栈 | `push rs`　`pop rd` |
| 算术 | `add` `sub` `mul` `div` `mod` `neg` `inc` `dec` |
| 逻辑/移位 | `and` `or` `xor` `not` `shl` `shr` `sar` |
| 立即数版 | `addi` `subi` `andi` `ori` `xori` `shli` `shri` `muli` `divi` `modi` |
| 比较 | `cmp ra, rb`　`cmpi ra, imm`　`tst ra, rb` |
| 跳转 | `jmp` `jeq` `jne` `jlt` `jle` `jgt` `jge` `jltu` `jgeu`（目标为地址）　`jmpr rd` |
| 调用 | `call addr`　`callr rd`　`ret` |
| 系统 | `syscall n` |
| 其他 | `nop`　`halt`　`break` |

别名：`je`/`jz`=`jeq`，`jne`/`jnz`，`jl`=`jlt`，`jg`=`jgt`，`jb`=`jltu`，`jae`=`jgeu`，`la`=`li`，`b`=`break`。

标志位：`Z` 结果为 0，`N` 最高位为 1，`C` 加法进位 / 减法借位，`V` 有符号溢出。`cmp` 只改标志位。`jlt/jle/jgt/jge` 是有符号比较，`jltu/jgeu` 是无符号比较。

访存操作数写法：`[r1]`、`[r1+8]`、`[r1-8]`、`[sp+4]`，以及绝对地址 `[0x1000]`。允许非对齐访问。

### 系统调用

参数在 `r0`–`r3`，返回值在 `r0`（负数表示出错）。除 `exec` 会额外写 `r1` 作为成功标志外，系统调用只改 `r0`。

| 号 | 名称 | 说明 |
| --- | --- | --- |
| 0 | `exit` | `r0` = 退出码；在 `exec` 的程序里等于返回 shell |
| 1 | `putc` | 输出一个字符 |
| 2 | `puts` | 输出以 0 结尾的字符串 |
| 3 | `getc` | 读一个字符（EOF/中断返回 -1） |
| 4 | `gets` | `r0`=缓冲区 `r1`=容量 → 长度（中断返回 -1） |
| 5 | `clear` | 清屏 |
| 6 | `millis` | 开机以来的毫秒数 |
| 7 | `sleep` | 睡眠 `r0` 毫秒 |
| 8 | `rand` | 随机数 |
| 9 | `putn` | `r0`=值 `r1`=进制（10 进制按有符号打印） |
| 10 | `color` | `r0`=0–15 前景色，255 复位 |
| 11 | `malloc` | `r0`=字节数 → 指针（失败返回 0） |
| 12 | `free` | 空操作 |
| 13 | `open` | `r0`=路径 `r1`=模式（0 读 / 1 写 / 2 追加）→ fd |
| 14 | `read` | `r0`=fd `r1`=缓冲 `r2`=长度 → 字节数 |
| 15 | `write` | 同上；fd 1/2 是控制台 |
| 16 | `close` | 关闭 fd |
| 17 | `size` | 文件大小（不存在返回 -1） |
| 18 | `list` | `r0`=序号 `r1`=缓冲 `r2`=容量 → 1 有 / 0 结束 |
| 19 | `remove` | 删除文件 |
| 20 | `exists` | 文件是否存在 |
| 21 | `monitor` | 挂起，回到宿主监视器 |
| 22 | `exec` | `r0`=路径 → `r0`=退出码，`r1`=0 成功 / -1 失败 |
| 23 | `excdone` | 异常处理结束，重新武装向量 |
| 24 | `cmds` | `r0`=以 `\n` 分隔的命令表；名字后带 `*` 表示参数是文件名，`name#2` 表示只描述第 2 个参数。宿主用它做 Tab 补全和“did you mean” |
| 25 | `diag` | `r0`=错误种类 `r1`=主体 `r2`=细节（0 表示没有）→ 宿主打印带颜色和提示的诊断 |
| 26 | `hist` | `r0`=序号 `r1`=缓冲 `r2`=容量 → 1 有 / 0 结束（读取 shell 的输入历史） |
| 27 | `date` | `r0`=缓冲 `r1`=容量 → 写入墙上时钟文本，返回长度 |

`SYS_DIAG` 的错误种类：0 未知命令、1 缺少参数、2 文件错误、3 数字格式错误、4 `exec` 失败、5 用法错误、6 内核 panic、7 提示信息。

fd 0/1/2 是控制台（读一行 / 写 / 写），其余 3–15 是虚拟磁盘上的文件。

## 汇编语法

```asm
        .org    0x40000          ; 起始地址
        .entry  start            ; 入口（可写在文件任意位置）

        .equ    SYS_PUTS, 2      ; 常量（必须先定义后使用）

start:
        li      r0, msg
        syscall SYS_PUTS
        li      r0, 0
        ret

msg:    .asciz  "hello\n"
```

| 伪指令 | 作用 |
| --- | --- |
| `.org addr` | 设置当前地址 |
| `.entry expr` | 入口地址（缺省为映像起始地址） |
| `.equ NAME, expr` | 定义符号常量 |
| `.byte` / `.word` | 字节 / 32 位字数据 |
| `.ascii` / `.asciz` | 字符串（后者补 0） |
| `.space n` | n 个零字节 |
| `.align n` | 对齐到 n 字节 |

- 注释用 `;` 或 `//`
- 表达式支持十进制、`0x` 十六进制、字符字面量（`'a'`、`'\n'`）、符号、`+` `-`
- 标签可前向引用
- 字符串转义：`\n \t \r \0 \e \\ \"`

汇编器是两遍的：第一遍定长度和符号，第二遍求值。`.org`/`.equ`/`.align`/`.space` 必须在第一遍就能算出值；指令里的立即数和 `.byte`/`.word` 可以引用后面才定义的标签。即使第一遍有错也会继续跑第二遍，两遍的错误会合并后按行号一起报出来。

## 映像格式（IFB1）

```
偏移 0   "IFB1"
偏移 4   入口地址   u32
偏移 8   加载地址   u32
偏移 12  数据长度   u32
偏移 16  数据
```

## 虚拟磁盘

客户机看到的文件系统就是宿主上的 `disk\` 目录（可用 `--fs` 或监视器 `fs` 切换）。路径做了沙箱：不允许绝对路径、盘符、`..` 以及控制字符，只能访问根目录内部。

## 示例程序

| 文件 | 说明 |
| --- | --- |
| `examples/hello.inf` | 最小程序 |
| `examples/fib.inf` | 循环打印前 12 个斐波那契数 |
| `examples/echo.inf` | 读一行再打印出来 |
| `examples/colors.inf` | 遍历 16 种前景色 |
| `examples/crash.inf` | 故意除零，演示内核 panic |

写一个新程序：

```asm
        .org    0x40000
        .entry  start
start:
        li      r0, msg
        syscall 2                ; puts
        li      r0, 0
        ret
msg:    .asciz  "hi\n"
```

```bat
bin\showcool.exe --asm my.inf disk\my.bin
bin\showcool.exe --boot
:: 然后在 ShowCool$ 里执行  exec my.bin
```

## 已知限制

- 没有 MMU 和内存保护（只有空指针页保护），内核和用户程序共享同一地址空间
- 文件系统是宿主提供的半虚拟化服务，不是真正的块设备
- `exec` 只接受加载地址为 `0x00040000` 的映像
- 客户机的行编辑（历史记录、方向键、Tab 补全）由宿主行编辑器提供，不是内核自己实现的
- Tab 补全和方向键只在真正的终端里有效；输入被重定向（管道、脚本）时按普通行读取
- 汇编器不支持宏、条件汇编和多个源文件
- 含中文等非 ASCII 字符的路径在报错信息里可能显示成乱码（控制台编码差异，不影响读写）
