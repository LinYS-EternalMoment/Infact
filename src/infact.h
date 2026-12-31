// InFact VM - core definitions (memory map, opcodes, syscalls, VM class)
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace infact {

// ------------------------------------------------------------------
// memory map (byte addressed, little endian, 32-bit words)
// ------------------------------------------------------------------
constexpr uint32_t RAM_DEFAULT = 8u * 1024u * 1024u;  // 8 MB
constexpr uint32_t NULL_GUARD  = 0x00000040;          // 0x00..0x3F traps
constexpr uint32_t IVT_BASE    = 0x00000040;          // 16 exception vectors
constexpr uint32_t IVT_ENTRIES = 16;
constexpr uint32_t SYSINFO     = 0x00000080;          // hardware info block
constexpr uint32_t SI_EXC      = SYSINFO + 0;         // last exception number
constexpr uint32_t SI_EXCPC    = SYSINFO + 4;         // faulting pc
constexpr uint32_t SI_EXCAD    = SYSINFO + 8;         // faulting address
constexpr uint32_t KERNEL_BASE = 0x00001000;          // kernel image
constexpr uint32_t USER_BASE   = 0x00040000;          // user program image
constexpr uint32_t KDATA_BASE  = 0x00080000;          // kernel scratch memory
constexpr uint32_t HEAP_BASE   = 0x00100000;          // malloc arena
constexpr uint32_t HEAP_LIMIT  = 0x00400000;          // stack may not grow below
constexpr uint32_t EXEC_RETURN = 0xFFFFFFFFu;         // sentinel return address
constexpr uint32_t MAX_INSN    = 7;                   // longest encoding

constexpr uint8_t REG_SP   = 16;   // register id used for the stack pointer
constexpr uint8_t BASE_ABS = 0xFF; // base id meaning "absolute address"

// ------------------------------------------------------------------
// flags
// ------------------------------------------------------------------
constexpr uint32_t FLAG_Z = 1;  // zero
constexpr uint32_t FLAG_N = 2;  // negative
constexpr uint32_t FLAG_C = 4;  // carry / borrow
constexpr uint32_t FLAG_V = 8;  // signed overflow

// ------------------------------------------------------------------
// opcodes
// ------------------------------------------------------------------
enum : uint8_t {
  OP_NOP = 0x00,
  OP_HALT = 0x01,
  OP_MOV = 0x02,
  OP_LI = 0x03,
  OP_LEA = 0x04,
  OP_LD8 = 0x05,
  OP_LD16 = 0x06,
  OP_LD32 = 0x07,
  OP_LDS8 = 0x08,
  OP_LDS16 = 0x09,
  OP_ST8 = 0x0A,
  OP_ST16 = 0x0B,
  OP_ST32 = 0x0C,
  OP_PUSH = 0x0D,
  OP_POP = 0x0E,
  OP_ADD = 0x0F,
  OP_SUB = 0x10,
  OP_MUL = 0x11,
  OP_DIV = 0x12,
  OP_MOD = 0x13,
  OP_AND = 0x14,
  OP_OR = 0x15,
  OP_XOR = 0x16,
  OP_NOT = 0x17,
  OP_NEG = 0x18,
  OP_SHL = 0x19,
  OP_SHR = 0x1A,
  OP_SAR = 0x1B,
  OP_ADDI = 0x1C,
  OP_SUBI = 0x1D,
  OP_ANDI = 0x1E,
  OP_ORI = 0x1F,
  OP_XORI = 0x20,
  OP_SHLI = 0x21,
  OP_SHRI = 0x22,
  OP_MULI = 0x23,
  OP_DIVI = 0x24,
  OP_MODI = 0x25,
  OP_CMP = 0x26,
  OP_CMPI = 0x27,
  OP_TST = 0x28,
  OP_JMP = 0x29,
  OP_JEQ = 0x2A,
  OP_JNE = 0x2B,
  OP_JLT = 0x2C,
  OP_JLE = 0x2D,
  OP_JGT = 0x2E,
  OP_JGE = 0x2F,
  OP_JLTU = 0x30,
  OP_JGEU = 0x31,
  OP_JMPR = 0x32,
  OP_CALL = 0x33,
  OP_CALLR = 0x34,
  OP_RET = 0x35,
  OP_SYSCALL = 0x36,
  OP_INC = 0x37,
  OP_DEC = 0x38,
  OP_BREAK = 0x39,
  OP_COUNT
};

// ------------------------------------------------------------------
// exceptions (index into the interrupt vector table)
// ------------------------------------------------------------------
enum {
  EXC_DIV_ZERO = 0,   // division / modulo by zero
  EXC_INVALID_OP = 1, // unknown opcode or bad syscall
  EXC_MEM_FAULT = 2,  // bad address (null page, out of range)
  EXC_STACK = 3,      // stack overflow
  EXC_COUNT = 4
};

// ------------------------------------------------------------------
// system calls (arguments in r0..r3, result in r0)
// ------------------------------------------------------------------
enum {
  SYS_EXIT = 0,     // r0 = code
  SYS_PUTC = 1,     // r0 = char
  SYS_PUTS = 2,     // r0 = ptr to asciiz
  SYS_GETC = 3,     // -> r0 = char (-1 on eof/interrupt)
  SYS_GETS = 4,     // r0 = buf, r1 = max -> r0 = length (-1 interrupted)
  SYS_CLEAR = 5,    // clear screen
  SYS_MILLIS = 6,   // -> r0 = ms since boot
  SYS_SLEEP = 7,    // r0 = ms
  SYS_RAND = 8,     // -> r0 = random word
  SYS_PUTN = 9,     // r0 = value, r1 = base
  SYS_COLOR = 10,   // r0 = 0..15 foreground, 255 = reset
  SYS_MALLOC = 11,  // r0 = bytes -> r0 = ptr (0 on failure)
  SYS_FREE = 12,    // r0 = ptr (no-op)
  SYS_FOPEN = 13,    // r0 = path, r1 = mode (0 read, 1 write, 2 append)
  SYS_READ = 14,    // r0 = fd, r1 = buf, r2 = n -> r0 = bytes
  SYS_WRITE = 15,   // r0 = fd, r1 = buf, r2 = n -> r0 = bytes
  SYS_CLOSE = 16,   // r0 = fd
  SYS_SIZE = 17,    // r0 = path -> r0 = size (-1 if missing)
  SYS_LIST = 18,    // r0 = index, r1 = buf, r2 = max -> r0 = 1 / 0
  SYS_REMOVE = 19,  // r0 = path -> r0 = 0 / -1
  SYS_EXISTS = 20,  // r0 = path -> r0 = 1 / 0
  SYS_MONITOR = 21, // drop into the ShowCool monitor
  SYS_EXEC = 22,    // r0 = path -> r0 = exit code, r1 = 0 ok / -1 error
  SYS_EXCDONE = 23, // leave the exception handler, re-arm vectors
  SYS_CMDS = 24,    // r0 = ptr to a '\n' separated command list; a trailing
                    //      '*' marks a command whose arguments are file names
  SYS_DIAG = 25,    // r0 = kind, r1 = subject, r2 = detail (0 = none)
                    //      -> the host prints a formatted, coloured diagnostic
  SYS_HIST = 26,    // r0 = index, r1 = buf, r2 = max -> r0 = 1 / 0 (input history)
  SYS_DATE = 27     // r0 = buf, r1 = max -> r0 = length (wall clock text)
};

// ------------------------------------------------------------------
// diagnostic kinds for SYS_DIAG
// ------------------------------------------------------------------
enum {
  DIAG_UNKNOWN_CMD = 0,  // subject = the command the user typed
  DIAG_MISSING_ARG = 1,  // subject = command, detail = usage line
  DIAG_FILE = 2,         // subject = path, detail = what was attempted
  DIAG_BADNUM = 3,       // subject = the text, detail = what it was used for
  DIAG_EXEC = 4,         // subject = path
  DIAG_USAGE = 5,        // subject = message, detail = usage line
  DIAG_PANIC = 6,        // subject = exception number text, detail = pc/addr text
  DIAG_NOTE = 7          // subject = message (informational, not an error)
};

const char* sysName(uint32_t n);

// ------------------------------------------------------------------
// image file (IFB1)
// ------------------------------------------------------------------
//   offset 0  : "IFB1"
//   offset 4  : entry address   (u32)
//   offset 8  : load address    (u32)
//   offset 12 : payload size    (u32)
//   offset 16 : payload
struct Image {
  uint32_t entry = 0;
  uint32_t load = 0;
  std::vector<uint8_t> data;

  bool save(const std::string& path, std::string* err) const;
  static bool read(const std::string& path, Image* out, std::string* err);
  static bool parse(const std::vector<uint8_t>& bytes, Image* out, std::string* err);
};

class Host;

// ------------------------------------------------------------------
// the machine
// ------------------------------------------------------------------
class VM {
 public:
  enum class Stop { Running, Halt, Exit, Break, Monitor, Exception, Interrupted };

  explicit VM(Host* host, uint32_t ramSize = RAM_DEFAULT);

  void reset();
  bool loadImage(const Image& img, std::string* err);
  // push a sentinel return address so that a plain `ret` hands control back
  // to the host instead of jumping to garbage
  void armReturn();

  Stop step();  // execute exactly one instruction
  Stop run();   // execute until the machine stops

  // architectural state
  uint32_t pc = KERNEL_BASE;
  uint32_t sp = 0;
  uint32_t flags = 0;
  uint32_t r[16] = {0};
  std::vector<uint8_t> ram;

  Host* host = nullptr;

  // debugging
  std::vector<uint32_t> breakpoints;
  bool skipBreakOnce = false;
  std::function<void(VM&)> onStep;  // called before every instruction

  // status
  Stop stopReason = Stop::Running;
  bool halted = false;
  int exitCode = 0;
  int exception = -1;
  uint32_t excPC = 0;
  uint32_t excAddr = 0;
  std::string excDetail;
  bool inHandler = false;
  bool returnArmed = false;
  uint64_t insnCount = 0;
  uint32_t heapPtr = HEAP_BASE;

  struct ExecFrame {
    uint32_t resumePC;
    uint32_t resumeSP;
  };
  std::vector<ExecFrame> frames;

 private:
  uint8_t fetch8();
  uint32_t fetch32();
  uint32_t& reg(uint8_t id);
  uint32_t addrOf(uint8_t base, uint32_t imm);

  uint8_t rd8(uint32_t a);
  uint16_t rd16(uint32_t a);
  uint32_t rd32(uint32_t a);
  void wr8(uint32_t a, uint8_t v);
  void wr16(uint32_t a, uint16_t v);
  void wr32(uint32_t a, uint32_t v);
  void push(uint32_t v);
  uint32_t pop();

  void setLogic(uint32_t res);
  void setArith(uint32_t a, uint32_t b, uint32_t res, bool sub);
  bool cond(uint8_t op);

  void execOne();
  void doSyscall(uint32_t n);
  void raise(int exc, uint32_t addr, const std::string& detail);
  void popExecFrame();
  std::string readCStr(uint32_t addr);

  uint32_t insnPC = 0;
};

}  // namespace infact
