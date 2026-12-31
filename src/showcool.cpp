// ShowCool - the InFact virtual machine terminal (monitor + launcher)
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "asm.h"
#include "host.h"
#include "infact.h"
#include "isa.h"

using namespace infact;

static const char* kVersion = "1.1";

// ------------------------------------------------------------------
// command table (drives help, usage, completion and suggestions)
// ------------------------------------------------------------------
struct CmdInfo {
  const char* name;
  const char* usage;
  const char* help;
};

static const CmdInfo kCmds[] = {
    {"boot", "boot [image]", "load disk/kernel.bin (or image) and run it"},
    {"asm", "asm <source> [output]", "assemble a .inf source file into an image"},
    {"load", "load <image>", "load an image into memory without running it"},
    {"loadbin", "loadbin <file> <addr>", "load raw bytes from a disk file at an address"},
    {"save", "save <addr> <len> <file>", "write a memory range to a file on the disk"},
    {"run", "run [addr]", "run from pc (or from addr)"},
    {"cont", "cont", "resume after a break / interrupt / monitor request"},
    {"step", "step [n]", "single step n instructions (default 1)"},
    {"trace", "trace [on|off]", "show every instruction while running"},
    {"regs", "regs", "show registers and flags"},
    {"set", "set <reg> <value>", "change a register (r0..r15, pc, sp, flags)"},
    {"mem", "mem <addr> [len]", "hex dump memory (default 64 bytes)"},
    {"dis", "dis [addr] [n]", "disassemble n instructions (default at pc)"},
    {"stack", "stack [n]", "dump n words of the stack (default 16)"},
    {"poke", "poke <addr> <value>", "write a 32-bit word to memory"},
    {"fill", "fill <addr> <len> <byte>", "fill a memory range with one byte"},
    {"search", "search <text|0xhex> [addr] [len]", "search memory for text or hex bytes"},
    {"break", "break <addr>", "set a breakpoint"},
    {"breaks", "breaks", "list breakpoints"},
    {"del", "del <addr>", "remove a breakpoint"},
    {"reset", "reset", "reset the machine"},
    {"fs", "fs [dir]", "show or change the virtual disk root"},
    {"ls", "ls", "list files on the virtual disk"},
    {"cat", "cat <file>", "print a file from the virtual disk"},
    {"echo", "echo <text...>", "print text"},
    {"source", "source <file>", "run monitor commands from a script file"},
    {"history", "history", "show the command history"},
    {"isa", "isa", "list every instruction and its encoding"},
    {"syscalls", "syscalls", "list the system calls"},
    {"map", "map", "show the memory map"},
    {"colors", "colors", "show the 16 console colours"},
    {"info", "info", "machine information"},
    {"cls", "cls", "clear the screen"},
    {"ver", "ver", "version"},
    {"help", "help", "this text"},
    {"quit", "quit", "leave ShowCool"},
};
static const int kCmdCount = (int)(sizeof(kCmds) / sizeof(kCmds[0]));

static const char* kAliases[] = {"?", "dir", "clear", "exit", "version"};

struct SysInfo {
  int n;
  const char* name;
  const char* sig;
};

static const SysInfo kSys[] = {
    {SYS_EXIT, "exit", "r0 = exit code"},
    {SYS_PUTC, "putc", "r0 = character"},
    {SYS_PUTS, "puts", "r0 = pointer to an asciiz string"},
    {SYS_GETC, "getc", "-> r0 = character (-1 on eof / ctrl-c)"},
    {SYS_GETS, "gets", "r0 = buffer, r1 = max -> r0 = length (-1 interrupted)"},
    {SYS_CLEAR, "clear", "clear the screen"},
    {SYS_MILLIS, "millis", "-> r0 = milliseconds since boot"},
    {SYS_SLEEP, "sleep", "r0 = milliseconds"},
    {SYS_RAND, "rand", "-> r0 = random word"},
    {SYS_PUTN, "putn", "r0 = value, r1 = base"},
    {SYS_COLOR, "color", "r0 = 0..15, 255 = reset"},
    {SYS_MALLOC, "malloc", "r0 = bytes -> r0 = pointer (0 on failure)"},
    {SYS_FREE, "free", "r0 = pointer (no-op)"},
    {SYS_FOPEN, "open", "r0 = path, r1 = mode (0 read, 1 write, 2 append) -> fd"},
    {SYS_READ, "read", "r0 = fd, r1 = buffer, r2 = count -> bytes read"},
    {SYS_WRITE, "write", "r0 = fd, r1 = buffer, r2 = count -> bytes written"},
    {SYS_CLOSE, "close", "r0 = fd"},
    {SYS_SIZE, "size", "r0 = path -> size (-1 when missing)"},
    {SYS_LIST, "list", "r0 = index, r1 = buffer, r2 = max -> 1 / 0"},
    {SYS_REMOVE, "remove", "r0 = path -> 0 / -1"},
    {SYS_EXISTS, "exists", "r0 = path -> 1 / 0"},
    {SYS_MONITOR, "monitor", "drop into the ShowCool monitor"},
    {SYS_EXEC, "exec", "r0 = path -> r0 = exit code, r1 = 0 ok / -1 error"},
    {SYS_EXCDONE, "excdone", "leave the exception handler, re-arm the vectors"},
    {SYS_CMDS, "cmds", "r0 = '\\n' separated command list ('name*' = file arguments)"},
    {SYS_DIAG, "diag", "r0 = kind, r1 = subject, r2 = detail -> coloured diagnostic"},
    {SYS_HIST, "hist", "r0 = index, r1 = buffer, r2 = max -> 1 / 0"},
    {SYS_DATE, "date", "r0 = buffer, r1 = max -> length"},
};
static const int kSysCount = (int)(sizeof(kSys) / sizeof(kSys[0]));

// ------------------------------------------------------------------
// small helpers
// ------------------------------------------------------------------
static void outf(Host& h, const char* fmt, ...) {
  char buf[2048];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  h.write(buf);
}

static bool parseNum(const std::string& s, uint32_t* out) {
  if (s.empty()) return false;
  char* end = nullptr;
  unsigned long long v = strtoull(s.c_str(), &end, 0);
  if (!end || *end != 0) return false;
  *out = (uint32_t)v;
  return true;
}

static std::vector<std::string> tokenize(const std::string& line) {
  std::vector<std::string> t;
  size_t i = 0;
  while (i < line.size()) {
    while (i < line.size() && isspace((unsigned char)line[i])) i++;
    if (i >= line.size()) break;
    if (line[i] == '"' || line[i] == '\'') {
      char q = line[i++];
      std::string cur;
      while (i < line.size() && line[i] != q) {
        if (line[i] == '\\' && i + 1 < line.size()) {
          i++;
          char e = line[i++];
          switch (e) {
            case 'n': cur.push_back('\n'); break;
            case 't': cur.push_back('\t'); break;
            case 'r': cur.push_back('\r'); break;
            case '0': cur.push_back('\0'); break;
            default: cur.push_back(e); break;
          }
        } else {
          cur.push_back(line[i++]);
        }
      }
      if (i < line.size()) i++;  // closing quote
      t.push_back(cur);
      continue;
    }
    size_t j = i;
    while (j < line.size() && !isspace((unsigned char)line[j])) j++;
    t.push_back(line.substr(i, j - i));
    i = j;
  }
  return t;
}

static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static std::string lowerStr(const std::string& s) {
  std::string r = s;
  for (auto& c : r) c = (char)tolower((unsigned char)c);
  return r;
}

static const CmdInfo* findCmd(const std::string& name) {
  for (int i = 0; i < kCmdCount; i++)
    if (name == kCmds[i].name) return &kCmds[i];
  return nullptr;
}

static std::vector<std::string> commandNames() {
  std::vector<std::string> v;
  for (int i = 0; i < kCmdCount; i++) v.push_back(kCmds[i].name);
  for (const char* a : kAliases) v.push_back(a);
  return v;
}

// candidates for "did you mean": symbols such as '?' are never suggested
static std::vector<std::string> suggestNames() {
  std::vector<std::string> v;
  for (int i = 0; i < kCmdCount; i++) v.push_back(kCmds[i].name);
  for (const char* a : kAliases)
    if (isalnum((unsigned char)a[0])) v.push_back(a);
  return v;
}

static CompletionSpec monitorSpec() {
  CompletionSpec s;
  s.commands = commandNames();
  s.hostFileCmds = {"asm", "load", "source", "fs", "loadbin#1", "asm#1", "asm#2"};
  s.fileCmds = {"cat", "save#3"};
  s.wordArgs = {{"trace", {"on", "off"}}, {"trace#1", {"on", "off"}}};
  s.numCmds = {"mem",   "dis",    "stack", "poke",  "fill",   "break", "del",
               "step",  "run",    "set",   "search", "loadbin#2", "save#1", "save#2"};
  s.filesForUnknown = false;
  return s;
}

// ------------------------------------------------------------------
// coloured diagnostics
// ------------------------------------------------------------------
static void diagErr(Host& h, const std::string& msg, const std::string& hint = std::string(),
                    const std::string& usage = std::string()) {
  h.setColor(12);
  h.setBold(true);
  h.write("error:");
  h.setBold(false);
  h.write(" ");
  h.setColor(15);
  h.write(msg + "\n");
  if (!usage.empty()) {
    h.setColor(11);
    h.write("usage: ");
    h.setColor(15);
    h.write(usage + "\n");
  }
  if (!hint.empty()) {
    h.setColor(14);
    h.write("hint:  ");
    h.setColor(7);
    h.write(hint + "\n");
  }
  h.setColor(-1);
  h.flush();
}

static void note(Host& h, const std::string& msg, int color = 10) {
  h.setColor(color);
  h.write(msg + "\n");
  h.setColor(-1);
  h.flush();
}

static void usageErr(Host& h, const std::string& cmd) {
  const CmdInfo* ci = findCmd(cmd);
  diagErr(h, "'" + cmd + "' got the wrong number of arguments",
          "arguments are separated by spaces; use quotes for text with spaces",
          ci ? ci->usage : cmd);
}

static bool needArgs(Host& h, const std::vector<std::string>& t, size_t n) {
  if (t.size() >= n + 1) return true;
  usageErr(h, t[0]);
  return false;
}

static bool numArg(Host& h, const std::string& tok, const char* what, uint32_t* out) {
  if (parseNum(tok, out)) return true;
  diagErr(h, "'" + tok + "' is not a valid " + what,
          "write decimal (4096) or hexadecimal (0x1000)");
  return false;
}

static void unknownCommand(Host& h, const std::string& c) {
  std::vector<std::string> all = suggestNames();
  std::vector<std::string> s = h.suggest(c, all, 3);
  diagErr(h, "unknown command '" + c + "'");
  if (!s.empty()) {
    h.setColor(11);
    h.write("       did you mean ");
    for (size_t i = 0; i < s.size(); i++) {
      if (i) h.write(i + 1 == s.size() ? " or " : ", ");
      h.write("'" + s[i] + "'");
    }
    h.write("?\n");
    h.setColor(-1);
  }
  h.setColor(14);
  h.write("hint:  ");
  h.setColor(7);
  h.write("type 'help' to list the " + std::to_string(kCmdCount) + " monitor commands\n");
  h.setColor(-1);
  h.flush();
}

static void printAsmDiags(Host& h, const std::string& srcName,
                          const std::vector<AsmDiag>& diags) {
  size_t shown = 0;
  for (const AsmDiag& d : diags) {
    if (shown++ >= 12) break;
    h.setColor(15);
    h.write(srcName);
    if (d.line > 0) {
      outf(h, ":%d", d.line);
      if (d.col > 0) outf(h, ":%d", d.col);
    }
    h.write(": ");
    h.setColor(12);
    h.setBold(true);
    h.write("error: ");
    h.setBold(false);
    h.setColor(15);
    h.write(d.message + "\n");
    if (d.line > 0 && !d.text.empty()) {
      char gutter[24];
      snprintf(gutter, sizeof gutter, "%4d | ", d.line);
      h.setColor(8);
      h.write(gutter);
      h.setColor(7);
      h.write(d.text + "\n");
      h.setColor(8);
      h.write("     | ");
      h.setColor(12);
      int col = d.col > 0 ? d.col : 1;
      h.write(std::string((size_t)(col - 1), ' ') + "^\n");
    }
    if (!d.hint.empty()) {
      h.setColor(8);
      h.write("     = ");
      h.setColor(14);
      h.write("hint: ");
      h.setColor(7);
      h.write(d.hint + "\n");
    }
    h.setColor(-1);
  }
  if (diags.size() > 12)
    note(h, "... and " + std::to_string(diags.size() - 12) + " more error(s)", 14);
  h.setColor(12);
  h.setBold(true);
  outf(h, "assembly failed: %u error(s) in %s\n", (unsigned)diags.size(), srcName.c_str());
  h.setBold(false);
  h.setColor(-1);
  h.flush();
}

// ------------------------------------------------------------------
// inspection helpers
// ------------------------------------------------------------------
static void showRegs(Host& h, VM& vm) {
  outf(h, "PC=0x%08X  SP=0x%08X  FLAGS=%c%c%c%c   [%c Z  %c N  %c C  %c V]\n", vm.pc,
       vm.sp, (vm.flags & FLAG_Z) ? 'Z' : '-', (vm.flags & FLAG_N) ? 'N' : '-',
       (vm.flags & FLAG_C) ? 'C' : '-', (vm.flags & FLAG_V) ? 'V' : '-',
       (vm.flags & FLAG_Z) ? '*' : ' ', (vm.flags & FLAG_N) ? '*' : ' ',
       (vm.flags & FLAG_C) ? '*' : ' ', (vm.flags & FLAG_V) ? '*' : ' ');
  for (int i = 0; i < 16; i += 4)
    outf(h, "R%-2d=0x%08X  R%-2d=0x%08X  R%-2d=0x%08X  R%-2d=0x%08X\n", i, vm.r[i],
         i + 1, vm.r[i + 1], i + 2, vm.r[i + 2], i + 3, vm.r[i + 3]);
  h.flush();
}

static void hexDump(Host& h, VM& vm, uint32_t addr, uint32_t len) {
  for (uint32_t i = 0; i < len; i += 16) {
    uint32_t a = addr + i;
    outf(h, "0x%08X  ", a);
    std::string ascii;
    for (uint32_t j = 0; j < 16; j++) {
      uint32_t p = a + j;
      if ((uint64_t)p < vm.ram.size()) {
        uint8_t c = vm.ram[p];
        outf(h, "%02X ", c);
        ascii.push_back((c >= 32 && c < 127) ? (char)c : '.');
      } else {
        h.write("   ");
        ascii.push_back(' ');
      }
    }
    outf(h, " |%s|\n", ascii.c_str());
  }
  h.flush();
}

static void disasmList(Host& h, VM& vm, uint32_t addr, uint32_t count) {
  for (uint32_t i = 0; i < count; i++) {
    uint32_t len = 0;
    std::string t = disasmOne(vm.ram.data(), vm.ram.size(), addr, &len);
    if (len == 0) {
      outf(h, "0x%08X  ??\n", addr);
      return;
    }
    if (addr == vm.pc) h.setColor(11);
    outf(h, "0x%08X  %s\n", addr, t.c_str());
    if (addr == vm.pc) h.setColor(-1);
    addr += len;
  }
  h.flush();
}

static const char* excName(int e) {
  switch (e) {
    case EXC_DIV_ZERO: return "divide by zero";
    case EXC_INVALID_OP: return "invalid instruction";
    case EXC_MEM_FAULT: return "memory fault";
    case EXC_STACK: return "stack overflow";
    default: return "unknown";
  }
}

static void reportStop(Host& h, VM& vm, VM::Stop s) {
  switch (s) {
    case VM::Stop::Running: break;
    case VM::Stop::Halt:
      h.setColor(10);
      outf(h, "[machine halted at 0x%08X]\n", vm.pc);
      h.setColor(-1);
      break;
    case VM::Stop::Exit:
      h.setColor(10);
      outf(h, "[program exited with code %d]\n", vm.exitCode);
      h.setColor(-1);
      break;
    case VM::Stop::Break:
      h.setColor(14);
      outf(h, "[stopped at breakpoint 0x%08X]\n", vm.pc);
      h.setColor(-1);
      break;
    case VM::Stop::Monitor:
      h.setColor(14);
      outf(h, "[monitor request at 0x%08X]\n", vm.pc);
      h.setColor(-1);
      break;
    case VM::Stop::Interrupted:
      h.setColor(14);
      outf(h, "[interrupted at 0x%08X]\n", vm.pc);
      h.setColor(-1);
      break;
    case VM::Stop::Exception: {
      h.setColor(12);
      h.setBold(true);
      outf(h, "!! exception %d (%s)\n", vm.exception, excName(vm.exception));
      h.setBold(false);
      h.setColor(15);
      outf(h, "   %s\n", vm.excDetail.c_str());
      h.setColor(7);
      outf(h, "   pc=0x%08X  addr=0x%08X\n", vm.excPC, vm.excAddr);
      uint32_t len = 0;
      std::string t = disasmOne(vm.ram.data(), vm.ram.size(), vm.excPC, &len);
      h.setColor(11);
      outf(h, "   instruction: %s\n", t.c_str());
      h.setColor(-1);
      showRegs(h, vm);
      h.setColor(14);
      h.write("hint:  ");
      h.setColor(7);
      h.write("the guest kernel installs handlers in the interrupt vector table at "
              "0x00000040; use 'dis 0x");
      outf(h, "%08X' to look at the code around the fault\n", vm.excPC);
      h.setColor(-1);
      break;
    }
  }
  h.flush();
}

static void runVM(Host& h, VM& vm, bool trace) {
  if (trace) {
    vm.onStep = [](VM& v) {
      uint32_t len = 0;
      std::string t = disasmOne(v.ram.data(), v.ram.size(), v.pc, &len);
      char b[256];
      snprintf(b, sizeof b, "0x%08X  %s\n", (unsigned)v.pc, t.c_str());
      v.host->write(b);
    };
  } else {
    vm.onStep = nullptr;
  }
  h.interrupted = false;
  VM::Stop s = vm.run();
  vm.onStep = nullptr;
  h.flush();
  reportStop(h, vm, s);
}

// ------------------------------------------------------------------
// commands
// ------------------------------------------------------------------
static bool doAsm(Host& h, const std::string& src, const std::string& outPath) {
  FILE* f = fopen(src.c_str(), "rb");
  if (!f) {
    diagErr(h, "cannot open source file '" + src + "'",
            "the path is relative to the current directory; kernel sources live in "
            "os/ and examples in examples/");
    return false;
  }
  std::string text;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
  fclose(f);

  Image img;
  std::vector<AsmDiag> diags;
  std::string err;
  if (!assemble(text, src, &img, &diags, &err)) {
    printAsmDiags(h, src, diags);
    return false;
  }
  std::string outp = outPath;
  if (outp.empty()) {
    size_t dot = src.find_last_of('.');
    size_t slash = src.find_last_of("/\\");
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
      outp = src.substr(0, dot) + ".bin";
    else
      outp = src + ".bin";
  }
  if (!img.save(outp, &err)) {
    diagErr(h, err, "check that the directory exists and is writable");
    return false;
  }
  h.setColor(10);
  outf(h, "assembled %u bytes -> %s  (load 0x%08X, entry 0x%08X)\n",
       (unsigned)img.data.size(), outp.c_str(), img.load, img.entry);
  h.setColor(-1);
  h.flush();
  return true;
}

static bool doLoad(Host& h, VM& vm, const std::string& path, bool quiet) {
  Image img;
  std::string err;
  if (!Image::read(path, &img, &err)) {
    diagErr(h, "cannot load '" + path + "': " + err,
            "assemble a source file first: asm <source.inf> [output.bin]");
    return false;
  }
  if (!vm.loadImage(img, &err)) {
    diagErr(h, "cannot load '" + path + "': " + err,
            "images must fit into the 8 MB of RAM and may not start below 0x00000040");
    return false;
  }
  if (!quiet) {
    h.setColor(10);
    outf(h, "loaded %s: %u bytes at 0x%08X, entry 0x%08X\n", path.c_str(),
         (unsigned)img.data.size(), img.load, img.entry);
    h.setColor(-1);
  }
  h.flush();
  return true;
}

static void doBoot(Host& h, VM& vm, const std::string& img, bool trace) {
  std::string path = img.empty() ? (h.fsRoot + "/kernel.bin") : img;
  vm.reset();
  if (!doLoad(h, vm, path, true)) {
    h.setColor(14);
    h.write("hint:  ");
    h.setColor(7);
    h.write("build the kernel with  asm os/kernel.inf disk/kernel.bin\n");
    h.setColor(-1);
    h.flush();
    return;
  }
  h.setColor(10);
  outf(h, "[booting %s]\n", path.c_str());
  h.setColor(-1);
  h.flush();
  runVM(h, vm, trace);
}

static void showMap(Host& h) {
  h.write(
      "  0x00000040  interrupt vector table (16 entries)\n"
      "  0x00000080  system info block\n"
      "  0x00001000  kernel image\n"
      "  0x00040000  user program image (exec)\n"
      "  0x00080000  kernel scratch memory\n"
      "  0x00100000  heap (sys_malloc)\n"
      "  0x00400000  stack limit\n"
      "  0x00800000  stack top\n");
}

static void doInfo(Host& h, VM& vm) {
  h.setColor(11);
  outf(h, "InFact VM %s   ShowCool terminal %s\n", kVersion, kVersion);
  h.setColor(-1);
  outf(h, "RAM: %u bytes (%.1f MB)\n", (unsigned)vm.ram.size(),
       (double)vm.ram.size() / (1024.0 * 1024.0));
  showMap(h);
  outf(h, "disk root: %s\n", h.fsRoot.c_str());
  outf(h, "instructions executed: %llu\n", (unsigned long long)vm.insnCount);
  outf(h, "breakpoints: %u   stop reason: %s\n", (unsigned)vm.breakpoints.size(),
       vm.halted ? "halted" : "running");
  h.flush();
}

static void showHelp(Host& h) {
  h.setColor(11);
  h.write("ShowCool monitor commands\n");
  h.setColor(-1);
  for (int i = 0; i < kCmdCount; i++) {
    h.setColor(15);
    outf(h, "  %-34s", kCmds[i].usage);
    h.setColor(7);
    outf(h, "%s\n", kCmds[i].help);
  }
  h.setColor(-1);
  h.setColor(14);
  h.write("\ntab completes commands, file names and addresses; ");
  h.setColor(7);
  h.write("ctrl-c interrupts the guest and returns here\n");
  h.setColor(-1);
  h.flush();
}

static bool parsePattern(const std::string& s, std::vector<uint8_t>* out) {
  out->clear();
  if (s.size() >= 4 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
    std::string hx = s.substr(2);
    if (hx.size() % 2) return false;
    auto hexv = [](char c) -> int {
      if (c >= '0' && c <= '9') return c - '0';
      if (c >= 'a' && c <= 'f') return c - 'a' + 10;
      if (c >= 'A' && c <= 'F') return c - 'A' + 10;
      return -1;
    };
    for (size_t i = 0; i < hx.size(); i += 2) {
      int hi = hexv(hx[i]), lo = hexv(hx[i + 1]);
      if (hi < 0 || lo < 0) return false;
      out->push_back((uint8_t)(hi * 16 + lo));
    }
    return !out->empty();
  }
  for (char c : s) out->push_back((uint8_t)c);
  return !out->empty();
}

static int encLen(int cls) {
  switch (cls) {
    case C_NONE: return 1;
    case C_R: return 2;
    case C_RR: return 3;
    case C_RI: return 6;
    case C_LD:
    case C_ST: return 7;
    case C_J:
    case C_SYS: return 5;
    default: return 1;
  }
}

static bool monitorCommand(Host& h, VM& vm, const std::string& line, bool* trace, int depth) {
  std::vector<std::string> t = tokenize(line);
  if (t.empty()) return true;
  const std::string c = lowerStr(t[0]);

  if (c == "help" || c == "?") {
    showHelp(h);
  } else if (c == "boot") {
    doBoot(h, vm, t.size() > 1 ? t[1] : "", *trace);
  } else if (c == "asm") {
    if (!needArgs(h, t, 1)) return true;
    doAsm(h, t[1], t.size() > 2 ? t[2] : "");
  } else if (c == "load") {
    if (!needArgs(h, t, 1)) return true;
    doLoad(h, vm, t[1], false);
  } else if (c == "loadbin") {
    if (!needArgs(h, t, 2)) return true;
    uint32_t a = 0;
    if (!numArg(h, t[2], "address", &a)) return true;
    std::vector<uint8_t> data;
    std::string err;
    if (!h.readFile(t[1], &data, &err)) {
      diagErr(h, "cannot read '" + t[1] + "': " + err,
              "the file must live on the virtual disk (" + h.fsRoot + "); try 'ls'");
      return true;
    }
    if (a < NULL_GUARD || (uint64_t)a + data.size() > vm.ram.size()) {
      diagErr(h, "the file does not fit at that address",
              "RAM is 0x00000040..0x007FFFFF; the file is " +
                  std::to_string(data.size()) + " bytes");
      return true;
    }
    if (!data.empty()) memcpy(&vm.ram[a], data.data(), data.size());
    h.setColor(10);
    outf(h, "loaded %u bytes from %s at 0x%08X\n", (unsigned)data.size(), t[1].c_str(), a);
    h.setColor(-1);
    h.flush();
  } else if (c == "save") {
    if (!needArgs(h, t, 3)) return true;
    uint32_t a = 0, len = 0;
    if (!numArg(h, t[1], "address", &a)) return true;
    if (!numArg(h, t[2], "length", &len)) return true;
    if (len == 0) {
      diagErr(h, "the length must be at least 1 byte");
      return true;
    }
    if (a < NULL_GUARD || (uint64_t)a + len > vm.ram.size()) {
      diagErr(h, "the range runs past the end of RAM",
              "RAM is 0x00000040..0x007FFFFF");
      return true;
    }
    std::string err;
    if (!h.writeFile(t[3], &vm.ram[a], len, &err)) {
      diagErr(h, "cannot write '" + t[3] + "': " + err,
              "files are written inside " + h.fsRoot);
      return true;
    }
    h.setColor(10);
    outf(h, "wrote %u bytes from 0x%08X to %s\n", len, a, t[3].c_str());
    h.setColor(-1);
    h.flush();
  } else if (c == "run") {
    if (t.size() > 1) {
      uint32_t a;
      if (!numArg(h, t[1], "address", &a)) return true;
      vm.pc = a;
    }
    vm.halted = false;
    vm.stopReason = VM::Stop::Running;
    if (vm.frames.empty()) vm.armReturn();
    runVM(h, vm, *trace);
  } else if (c == "cont") {
    vm.skipBreakOnce = true;
    vm.halted = false;
    vm.stopReason = VM::Stop::Running;
    runVM(h, vm, *trace);
  } else if (c == "step") {
    uint32_t n = 1;
    if (t.size() > 1 && !numArg(h, t[1], "step count", &n)) return true;
    if (n < 1) n = 1;
    if (n > 100000) n = 100000;
    for (uint32_t i = 0; i < n; i++) {
      uint32_t len = 0;
      std::string txt = disasmOne(vm.ram.data(), vm.ram.size(), vm.pc, &len);
      outf(h, "0x%08X  %s\n", vm.pc, txt.c_str());
      VM::Stop s = vm.step();
      if (s != VM::Stop::Running) {
        reportStop(h, vm, s);
        break;
      }
    }
    showRegs(h, vm);
  } else if (c == "trace") {
    if (t.size() > 1 && (t[1] == "on" || t[1] == "off")) {
      *trace = (t[1] == "on");
    } else if (t.size() > 1) {
      diagErr(h, "'" + t[1] + "' is not a trace mode", "use 'trace on' or 'trace off'");
      return true;
    }
    outf(h, "trace %s\n", *trace ? "on" : "off");
    h.flush();
  } else if (c == "regs") {
    showRegs(h, vm);
  } else if (c == "set") {
    if (!needArgs(h, t, 2)) return true;
    uint32_t v = 0;
    if (!numArg(h, t[2], "value", &v)) return true;
    std::string r = lowerStr(t[1]);
    uint32_t* target = nullptr;
    if (r == "pc") target = &vm.pc;
    else if (r == "sp") target = &vm.sp;
    else if (r == "flags") target = &vm.flags;
    else if (r.size() >= 2 && r[0] == 'r') {
      bool digits = true;
      for (size_t i = 1; i < r.size(); i++)
        if (!isdigit((unsigned char)r[i])) digits = false;
      int n = digits ? atoi(r.c_str() + 1) : -1;
      if (n >= 0 && n <= 15) target = &vm.r[n];
    }
    if (!target) {
      diagErr(h, "unknown register '" + t[1] + "'", "use r0..r15, pc, sp or flags");
      return true;
    }
    uint32_t old = *target;
    *target = v;
    h.setColor(10);
    outf(h, "%s: 0x%08X -> 0x%08X\n", r.c_str(), old, v);
    h.setColor(-1);
    h.flush();
  } else if (c == "mem") {
    uint32_t a = 0, len = 64;
    if (t.size() < 2) {
      usageErr(h, "mem");
      return true;
    }
    if (!numArg(h, t[1], "address", &a)) return true;
    if (t.size() > 2 && !numArg(h, t[2], "length", &len)) return true;
    if (len > 4096) {
      note(h, "note: showing the first 4096 bytes", 14);
      len = 4096;
    }
    if ((uint64_t)a + len > vm.ram.size()) {
      diagErr(h, "the range runs past the end of RAM", "RAM is 0x00000040..0x007FFFFF");
      return true;
    }
    hexDump(h, vm, a, len);
  } else if (c == "dis") {
    uint32_t a = vm.pc, n = 16;
    if (t.size() > 1 && !numArg(h, t[1], "address", &a)) return true;
    if (t.size() > 2 && !numArg(h, t[2], "instruction count", &n)) return true;
    if (n > 512) n = 512;
    disasmList(h, vm, a, n);
  } else if (c == "stack") {
    uint32_t n = 16;
    if (t.size() > 1 && !numArg(h, t[1], "word count", &n)) return true;
    if (n > 256) n = 256;
    outf(h, "sp = 0x%08X   the stack grows down from 0x%08X to 0x%08X\n", vm.sp,
         (unsigned)vm.ram.size(), (unsigned)HEAP_LIMIT);
    for (uint32_t i = 0; i < n; i++) {
      uint32_t a = vm.sp + i * 4;
      if ((uint64_t)a + 4 > vm.ram.size()) break;
      uint32_t v = rd32(&vm.ram[a]);
      outf(h, "  [sp+%-3u] 0x%08X = 0x%08X", i * 4, a, v);
      if (v >= KERNEL_BASE && v < KDATA_BASE) {
        uint32_t len = 0;
        std::string d = disasmOne(vm.ram.data(), vm.ram.size(), v, &len);
        if (len > 1) {
          h.setColor(8);
          outf(h, "   ; %s", d.c_str());
          h.setColor(-1);
        }
      }
      h.write("\n");
    }
    h.flush();
  } else if (c == "poke") {
    if (!needArgs(h, t, 2)) return true;
    uint32_t a = 0, v = 0;
    if (!numArg(h, t[1], "address", &a)) return true;
    if (!numArg(h, t[2], "value", &v)) return true;
    if (a < NULL_GUARD || (uint64_t)a + 4 > vm.ram.size()) {
      char b[80];
      snprintf(b, sizeof b, "address 0x%08X is not writable", a);
      diagErr(h, b, "RAM is 0x00000040..0x007FFFFF (the first 64 bytes always trap)");
      return true;
    }
    uint32_t old = rd32(&vm.ram[a]);
    vm.ram[a + 0] = (uint8_t)(v & 0xFF);
    vm.ram[a + 1] = (uint8_t)((v >> 8) & 0xFF);
    vm.ram[a + 2] = (uint8_t)((v >> 16) & 0xFF);
    vm.ram[a + 3] = (uint8_t)((v >> 24) & 0xFF);
    h.setColor(10);
    outf(h, "0x%08X: 0x%08X -> 0x%08X\n", a, old, v);
    h.setColor(-1);
    h.flush();
  } else if (c == "fill") {
    if (!needArgs(h, t, 3)) return true;
    uint32_t a = 0, len = 0, b = 0;
    if (!numArg(h, t[1], "address", &a)) return true;
    if (!numArg(h, t[2], "length", &len)) return true;
    if (!numArg(h, t[3], "byte value", &b)) return true;
    if (b > 255) {
      diagErr(h, "the fill value must be a single byte (0..255)",
              "for a 32-bit pattern use 'poke' four times");
      return true;
    }
    if (len == 0) {
      diagErr(h, "the length must be at least 1 byte");
      return true;
    }
    if (a < NULL_GUARD || (uint64_t)a + len > vm.ram.size()) {
      diagErr(h, "the range runs past the end of RAM", "RAM is 0x00000040..0x007FFFFF");
      return true;
    }
    memset(&vm.ram[a], (int)b, len);
    h.setColor(10);
    outf(h, "filled %u bytes at 0x%08X with 0x%02X\n", len, a, b);
    h.setColor(-1);
    h.flush();
  } else if (c == "search") {
    if (!needArgs(h, t, 1)) return true;
    std::vector<uint8_t> pat;
    if (!parsePattern(t[1], &pat)) {
      diagErr(h, "cannot read the search pattern '" + t[1] + "'",
              "write plain text (use quotes for spaces) or hex bytes like 0x1F2E3F");
      return true;
    }
    uint32_t a = NULL_GUARD, len = (uint32_t)(vm.ram.size() - NULL_GUARD);
    if (t.size() > 2 && !numArg(h, t[2], "start address", &a)) return true;
    if (t.size() > 3 && !numArg(h, t[3], "length", &len)) return true;
    if ((uint64_t)a + len > vm.ram.size()) {
      diagErr(h, "the range runs past the end of RAM", "RAM is 0x00000040..0x007FFFFF");
      return true;
    }
    int found = 0;
    for (uint64_t i = a; i + pat.size() <= (uint64_t)a + len && found < 64; i++) {
      if (memcmp(&vm.ram[i], pat.data(), pat.size()) == 0) {
        outf(h, "0x%08X\n", (unsigned)i);
        found++;
      }
    }
    if (!found) {
      note(h, "no match", 14);
    } else {
      outf(h, "%d match(es)\n", found);
      if (found >= 64) note(h, "(stopped after 64 matches)", 14);
    }
    h.flush();
  } else if (c == "break") {
    uint32_t a;
    if (t.size() < 2) {
      usageErr(h, "break");
      return true;
    }
    if (!numArg(h, t[1], "address", &a)) return true;
    bool found = false;
    for (uint32_t b : vm.breakpoints)
      if (b == a) found = true;
    if (found) {
      note(h, "a breakpoint already exists at that address", 14);
      return true;
    }
    vm.breakpoints.push_back(a);
    h.setColor(10);
    outf(h, "breakpoint at 0x%08X\n", a);
    h.setColor(-1);
    h.flush();
  } else if (c == "breaks") {
    if (vm.breakpoints.empty()) {
      note(h, "no breakpoints", 14);
      return true;
    }
    for (uint32_t b : vm.breakpoints) {
      uint32_t len = 0;
      std::string d = disasmOne(vm.ram.data(), vm.ram.size(), b, &len);
      outf(h, "0x%08X  %s\n", b, d.c_str());
    }
    h.flush();
  } else if (c == "del") {
    uint32_t a;
    if (t.size() < 2) {
      usageErr(h, "del");
      return true;
    }
    if (!numArg(h, t[1], "address", &a)) return true;
    for (size_t i = 0; i < vm.breakpoints.size(); i++) {
      if (vm.breakpoints[i] == a) {
        vm.breakpoints.erase(vm.breakpoints.begin() + (long)i);
        h.setColor(10);
        outf(h, "removed 0x%08X\n", a);
        h.setColor(-1);
        h.flush();
        return true;
      }
    }
    diagErr(h, "there is no breakpoint at that address", "use 'breaks' to list them");
  } else if (c == "reset") {
    vm.reset();
    h.setColor(10);
    h.write("machine reset\n");
    h.setColor(-1);
    h.flush();
  } else if (c == "fs") {
    if (t.size() > 1) {
      h.fsRoot = t[1];
      h.setColor(10);
      outf(h, "disk root: %s\n", h.fsRoot.c_str());
      h.setColor(-1);
    } else {
      outf(h, "disk root: %s\n", h.fsRoot.c_str());
    }
    h.flush();
  } else if (c == "ls" || c == "dir") {
    std::vector<std::string> names = h.listNames();
    if (names.empty()) {
      note(h, "(the disk is empty)", 14);
      return true;
    }
    for (const auto& n : names) {
      h.setColor(11);
      outf(h, "%-28s", n.c_str());
      h.setColor(7);
      outf(h, "%8lld\n", h.size(n));
    }
    h.setColor(-1);
    h.flush();
  } else if (c == "cat") {
    if (!needArgs(h, t, 1)) return true;
    std::vector<uint8_t> data;
    std::string err;
    if (!h.readFile(t[1], &data, &err)) {
      diagErr(h, "cannot read '" + t[1] + "': " + err,
              "files live in " + h.fsRoot + " - try 'ls'");
      return true;
    }
    h.write((const char*)data.data(), data.size());
    if (!data.empty() && data.back() != '\n') h.write("\n");
    h.flush();
  } else if (c == "echo") {
    std::string s;
    for (size_t i = 1; i < t.size(); i++) {
      if (i > 1) s += " ";
      s += t[i];
    }
    h.write(s + "\n");
    h.flush();
  } else if (c == "source") {
    if (!needArgs(h, t, 1)) return true;
    if (depth >= 8) {
      diagErr(h, "script nesting is too deep",
              "a script may not call itself more than 8 times");
      return true;
    }
    FILE* f = fopen(t[1].c_str(), "rb");
    if (!f) {
      diagErr(h, "cannot open script '" + t[1] + "'",
              "the path is relative to the current directory");
      return true;
    }
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
    fclose(f);
    size_t pos = 0;
    while (pos <= text.size()) {
      size_t nl = text.find('\n', pos);
      std::string ln = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
      if (nl == std::string::npos) pos = text.size() + 1;
      else pos = nl + 1;
      if (!ln.empty() && ln.back() == '\r') ln.pop_back();
      size_t hash = ln.find_first_of("#;");
      if (hash != std::string::npos) ln = ln.substr(0, hash);
      std::string trimmed;
      for (char ch : ln)
        if (!isspace((unsigned char)ch) || !trimmed.empty()) trimmed.push_back(ch);
      while (!trimmed.empty() && isspace((unsigned char)trimmed.back())) trimmed.pop_back();
      if (trimmed.empty()) continue;
      h.setColor(8);
      outf(h, ">> %s\n", trimmed.c_str());
      h.setColor(-1);
      h.flush();
      if (!monitorCommand(h, vm, trimmed, trace, depth + 1)) return false;
    }
  } else if (c == "history") {
    if (h.monHist.empty()) {
      note(h, "(no history yet)", 14);
      return true;
    }
    for (size_t i = 0; i < h.monHist.size(); i++)
      outf(h, "%3u  %s\n", (unsigned)(i + 1), h.monHist[i].c_str());
    h.flush();
  } else if (c == "isa") {
    h.setColor(11);
    outf(h, "%d instructions\n", opCount());
    h.setColor(-1);
    for (int i = 0; i < opCount(); i++) {
      const OpInfo* oi = opAt(i);
      h.setColor(15);
      outf(h, "  0x%02X  %-8s", oi->op, oi->name);
      h.setColor(7);
      outf(h, "%-18s %d byte(s)\n", classText(oi->cls), encLen(oi->cls));
    }
    h.setColor(-1);
    h.write("aliases: ");
    for (int i = 0; i < aliasCount(); i++)
      outf(h, "%s%s=%s", i ? "  " : "", aliasFrom(i), aliasTo(i));
    h.write("\n");
    h.flush();
  } else if (c == "syscalls") {
    h.setColor(11);
    outf(h, "%d system calls (arguments in r0..r3, result in r0)\n", kSysCount);
    h.setColor(-1);
    for (int i = 0; i < kSysCount; i++) {
      h.setColor(15);
      outf(h, "  %-3d %-9s", kSys[i].n, kSys[i].name);
      h.setColor(7);
      outf(h, "%s\n", kSys[i].sig);
    }
    h.setColor(-1);
    h.flush();
  } else if (c == "map") {
    showMap(h);
    h.flush();
  } else if (c == "colors") {
    static const char* names[16] = {"black",   "red",     "green",   "yellow",
                                    "blue",    "magenta", "cyan",    "white",
                                    "bright black", "bright red", "bright green",
                                    "bright yellow", "bright blue", "bright magenta",
                                    "bright cyan", "bright white"};
    for (int i = 0; i < 16; i++) {
      h.setColor(i);
      outf(h, "  %2d %-16s", i, names[i]);
      if (i % 2) h.write("\n");
    }
    h.setColor(-1);
    h.write("\n");
    h.flush();
  } else if (c == "info") {
    doInfo(h, vm);
  } else if (c == "cls" || c == "clear") {
    h.clear();
  } else if (c == "ver" || c == "version") {
    h.setColor(11);
    outf(h, "InFact VM %s / ShowCool %s\n", kVersion, kVersion);
    h.setColor(-1);
    h.flush();
  } else if (c == "quit" || c == "exit") {
    return false;
  } else {
    unknownCommand(h, t[0]);
  }
  return true;
}

static void banner(Host& h) {
  h.setColor(11);
  h.write(
      "\n"
      "  +------------------------------------------------+\n"
      "  |   InFact virtual machine        v1.1           |\n"
      "  |   ShowCool terminal                            |\n"
      "  +------------------------------------------------+\n");
  h.setColor(7);
  h.write("  type 'help' for monitor commands, 'boot' to start the OS\n");
  h.setColor(14);
  h.write("  tab completes commands and file names\n\n");
  h.setColor(-1);
  h.flush();
}

static void usage() {
  printf(
      "ShowCool - InFact virtual machine terminal\n"
      "usage: showcool [options]\n"
      "  --boot              boot disk/kernel.bin immediately\n"
      "  --image <file>      load an image at startup\n"
      "  --run               run the loaded image\n"
      "  --trace             trace every instruction\n"
      "  --fs <dir>          virtual disk root (default <exe dir>/disk)\n"
      "  --asm <src> [out]   assemble a source file and exit\n"
      "  --version, --help\n"
      "environment:\n"
      "  INFACT_COLOR=1      force colours even when the output is redirected\n"
      "  INFACT_COLOR=0      disable colours\n");
}

int main(int argc, char** argv) {
  Host h;
  h.init(argc > 0 ? argv[0] : "showcool");
  VM vm(&h);

  bool autoBoot = false, doRun = false, trace = false;
  std::string imagePath, fsArg, asmSrc, asmOut;

  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "--help" || a == "-h") {
      usage();
      h.shutdown();
      return 0;
    } else if (a == "--version" || a == "-v") {
      printf("InFact VM %s / ShowCool %s\n", kVersion, kVersion);
      h.shutdown();
      return 0;
    } else if (a == "--boot") {
      autoBoot = true;
    } else if (a == "--run") {
      doRun = true;
    } else if (a == "--trace") {
      trace = true;
    } else if (a == "--image" && i + 1 < argc) {
      imagePath = argv[++i];
    } else if (a == "--fs" && i + 1 < argc) {
      fsArg = argv[++i];
    } else if (a == "--asm" && i + 1 < argc) {
      asmSrc = argv[++i];
      if (i + 1 < argc && argv[i + 1][0] != '-') asmOut = argv[++i];
    } else {
      fprintf(stderr, "unknown option '%s'\n", a.c_str());
      usage();
      h.shutdown();
      return 2;
    }
  }

  if (!fsArg.empty()) h.fsRoot = fsArg;

  if (!asmSrc.empty()) {
    bool ok = doAsm(h, asmSrc, asmOut);
    h.shutdown();
    return ok ? 0 : 1;
  }

  banner(h);

  if (autoBoot) {
    doBoot(h, vm, "", trace);
  } else if (!imagePath.empty()) {
    if (doLoad(h, vm, imagePath, false) && doRun) {
      if (vm.frames.empty()) vm.armReturn();
      runVM(h, vm, trace);
    }
  }

  CompletionSpec spec = monitorSpec();
  Completer comp = makeCompleter(&h, spec);

  while (!h.eof) {
    bool intr = false;
    std::string line = h.lineEdit("ShowCool> ", true, &h.monHist, &intr, &comp);
    if (h.eof) break;
    if (intr) continue;
    if (!line.empty() && (h.monHist.empty() || h.monHist.back() != line))
      h.monHist.push_back(line);
    if (!monitorCommand(h, vm, line, &trace, 0)) break;
  }

  h.write("bye.\n");
  h.shutdown();
  return 0;
}
