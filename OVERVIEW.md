# InFact 虚拟机 · 项目简介

**InFact** 是一台从指令集开始自己设计的 32 位虚拟机，配套的终端程序叫 **ShowCool**。
没有图形界面，所有操作都在终端里完成；C++17 编写，零第三方依赖。

它由三部分组成：

| 部分 | 是什么 |
| --- | --- |
| **InFact** | 虚拟机本体。自研 32 位指令集（58 条指令，变长 1–7 字节）、16 个通用寄存器 + `pc`/`sp`/标志位、8 MB 内存、4 类异常、28 个系统调用，自带两遍汇编器和反汇编器 |
| **ShowCool** | 终端程序。既是宿主端的调试监视器（汇编、反汇编、单步、断点、寄存器/内存、执行跟踪），也是跑在虚拟机里的那个 shell |
| **InFact OS** | 用 InFact 汇编写的内核 `os/kernel.inf`，也就是 ShowCool shell 本身：文件管理、文本处理、计算器、Tab 补全、彩色报错都在这里 |

## 30 秒上手

需要 MinGW-w64 的 `g++`（用 g++ 16.2 验证过）。在仓库根目录执行：

```bat
build.bat
run.bat
```

`build.bat` 会编译 `bin\showcool.exe`，再汇编内核和示例程序。启动后直接进 shell：

```
ShowCool$ help
ShowCool$ ls
ShowCool$ cat readme.txt
ShowCool$ exec fib.bin
0 1 1 2 3 5 8 13 21 34 55 89
ShowCool$ halt
```

运行中按 **Ctrl+C** 会回到宿主监视器，机器状态保留；`regs`、`dis`、`step` 检查完再 `cont` 继续。

## 能做些什么

- **终端补全**：按 Tab 补命令名、虚拟磁盘文件名或宿主路径；多个候选会先补公共前缀，再分列列出
- **讲人话的报错**：统一彩色输出，带修复建议。汇编器报到 `文件:行:列` 并画出插入符，虚拟机异常附上出错指令的反汇编和寄存器现场，文件错误区分"不存在 / 是目录 / 路径越界"
- **调试**：断点、单步、逐条跟踪、寄存器与内存查看、反汇编、内存搜索、代码段保存与加载
- **虚拟磁盘**：`disk\` 目录就是客户机看到的文件系统，`ls` `cat` `cp` `mv` `rm` `wc` `head` `grep` `hexdump` 等一应俱全
- **示例程序**：`hello` `fib` `echo` `colors` `crash`，其中 `crash` 故意触发异常，用来演示内核 panic 后 shell 依然存活

## 仓库结构

```
src\            虚拟机与终端的 C++ 源码
  infact.h        内存布局、指令码、系统调用号、VM 类
  vm.cpp          CPU 核心：取指/译码/执行、内存检查、异常、系统调用
  isa.cpp         指令集描述表
  asm.cpp         两遍汇编器（结构化诊断）
  disasm.cpp      反汇编器
  host.cpp        宿主服务：控制台、行编辑器与补全、虚拟文件系统、诊断
  showcool.cpp    终端主程序（监视器 + 启动器）
os\kernel.inf   InFact OS 内核（ShowCool shell，InFact 汇编）
examples\       示例程序源码（InFact 汇编）
disk\           虚拟磁盘根目录（内核与示例的 .bin 是构建产物）
build.bat       一键构建
run.bat         启动并引导内核
```

## 更多文档

- [README.md](README.md) — 完整文档：构建方式、指令集、系统调用表、汇编语法、内存布局、已知限制
- [docs/CONTEXT.md](docs/CONTEXT.md) — 压缩版项目地图，适合快速了解代码结构或作为上下文交接
