// InFact VM - CPU core, memory, exceptions, system calls
#include "infact.h"
#include "host.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

namespace infact {

namespace {
struct VMFault {
  int exc;
  uint32_t addr;
  std::string detail;
};

void put32(std::vector<uint8_t>& b, size_t off, uint32_t v) {
  b[off + 0] = (uint8_t)(v & 0xFF);
  b[off + 1] = (uint8_t)((v >> 8) & 0xFF);
  b[off + 2] = (uint8_t)((v >> 16) & 0xFF);
  b[off + 3] = (uint8_t)((v >> 24) & 0xFF);
}
uint32_t get32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}
const char kMagic[4] = {'I', 'F', 'B', '1'};

std::string regNameOf(uint8_t id) {
  if (id == REG_SP) return "sp";
  char b[8];
  snprintf(b, sizeof b, "r%u", (unsigned)(id & 15));
  return b;
}

// every memory access funnels through here so that the fault text explains
// exactly what went wrong
[[noreturn]] void memFault(uint32_t a, uint32_t size, bool isWrite, size_t ramSize) {
  const char* why;
  if (a < NULL_GUARD)
    why = "inside the null guard page (0x00..0x3F always traps)";
  else
    why = "outside the 8 MB of RAM";
  char b[200];
  snprintf(b, sizeof b, "%s of %u byte%s at 0x%08X is %s", isWrite ? "write" : "read",
           (unsigned)size, size == 1 ? "" : "s", (unsigned)a, why);
  (void)ramSize;
  throw VMFault{EXC_MEM_FAULT, a, b};
}
}  // namespace

// ------------------------------------------------------------------
// syscalls
// ------------------------------------------------------------------
const char* sysName(uint32_t n) {
  switch (n) {
    case SYS_EXIT: return "exit";
    case SYS_PUTC: return "putc";
    case SYS_PUTS: return "puts";
    case SYS_GETC: return "getc";
    case SYS_GETS: return "gets";
    case SYS_CLEAR: return "clear";
    case SYS_MILLIS: return "millis";
    case SYS_SLEEP: return "sleep";
    case SYS_RAND: return "rand";
    case SYS_PUTN: return "putn";
    case SYS_COLOR: return "color";
    case SYS_MALLOC: return "malloc";
    case SYS_FREE: return "free";
    case SYS_FOPEN: return "open";
    case SYS_READ: return "read";
    case SYS_WRITE: return "write";
    case SYS_CLOSE: return "close";
    case SYS_SIZE: return "size";
    case SYS_LIST: return "list";
    case SYS_REMOVE: return "remove";
    case SYS_EXISTS: return "exists";
    case SYS_MONITOR: return "monitor";
    case SYS_EXEC: return "exec";
    case SYS_EXCDONE: return "excdone";
    case SYS_CMDS: return "cmds";
    case SYS_DIAG: return "diag";
    case SYS_HIST: return "hist";
    case SYS_DATE: return "date";
    default: return "?";
  }
}

// ------------------------------------------------------------------
// image files
// ------------------------------------------------------------------
bool Image::save(const std::string& path, std::string* err) const {
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) {
    if (err) *err = "cannot write '" + path + "': " + strerror(errno);
    return false;
  }
  std::vector<uint8_t> hdr(16, 0);
  memcpy(hdr.data(), kMagic, 4);
  put32(hdr, 4, entry);
  put32(hdr, 8, load);
  put32(hdr, 12, (uint32_t)data.size());
  bool ok = fwrite(hdr.data(), 1, hdr.size(), f) == hdr.size();
  if (ok && !data.empty()) ok = fwrite(data.data(), 1, data.size(), f) == data.size();
  fclose(f);
  if (!ok && err) *err = "short write on '" + path + "' (disk full?)";
  return ok;
}

bool Image::parse(const std::vector<uint8_t>& bytes, Image* out, std::string* err) {
  if (bytes.size() < 16) {
    if (err)
      *err = "file is only " + std::to_string(bytes.size()) +
             " byte(s): an InFact image starts with a 16 byte header";
    return false;
  }
  if (memcmp(bytes.data(), kMagic, 4) != 0) {
    std::string got;
    for (int i = 0; i < 4; i++) {
      unsigned char c = bytes[(size_t)i];
      got.push_back((c >= 32 && c < 127) ? (char)c : '.');
    }
    if (err)
      *err = "bad magic '" + got + "' (expected 'IFB1'): this is not an InFact image" +
             (got[0] == '.' || got[0] == ';' ? " - it looks like assembly source, run 'asm' first"
                                             : "");
    return false;
  }
  uint32_t size = get32(&bytes[12]);
  if ((size_t)size + 16 > bytes.size()) {
    if (err)
      *err = "truncated image: the header announces " + std::to_string(size) +
             " payload bytes but only " + std::to_string(bytes.size() - 16) + " are present";
    return false;
  }
  out->entry = get32(&bytes[4]);
  out->load = get32(&bytes[8]);
  out->data.assign(bytes.begin() + 16, bytes.begin() + 16 + size);
  return true;
}

bool Image::read(const std::string& path, Image* out, std::string* err) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) {
    if (err) *err = "cannot open '" + path + "': " + strerror(errno);
    return false;
  }
  std::vector<uint8_t> bytes;
  uint8_t buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) bytes.insert(bytes.end(), buf, buf + n);
  fclose(f);
  return parse(bytes, out, err);
}

// ------------------------------------------------------------------
// machine
// ------------------------------------------------------------------
VM::VM(Host* h, uint32_t ramSize) : host(h) {
  ram.resize(ramSize, 0);
  reset();
}

void VM::reset() {
  std::fill(ram.begin(), ram.end(), 0);
  for (auto& x : r) x = 0;
  pc = KERNEL_BASE;
  sp = (uint32_t)ram.size();
  flags = 0;
  halted = false;
  exitCode = 0;
  exception = -1;
  excPC = 0;
  excAddr = 0;
  excDetail.clear();
  inHandler = false;
  insnCount = 0;
  heapPtr = HEAP_BASE;
  skipBreakOnce = false;
  returnArmed = false;
  frames.clear();
  stopReason = Stop::Running;
}

void VM::armReturn() {
  if (returnArmed) return;
  try {
    push(EXEC_RETURN);
    returnArmed = true;
  } catch (const VMFault&) {
    // no usable stack: leave it alone, a stray `ret` will fault instead
  }
}

bool VM::loadImage(const Image& img, std::string* err) {
  if ((uint64_t)img.load + img.data.size() > ram.size()) {
    if (err) *err = "image does not fit into RAM";
    return false;
  }
  if (img.load < NULL_GUARD) {
    if (err) *err = "image load address is inside the null guard page";
    return false;
  }
  std::fill(ram.begin() + img.load, ram.begin() + img.load + img.data.size(), 0);
  if (!img.data.empty()) memcpy(&ram[img.load], img.data.data(), img.data.size());
  pc = img.entry;
  halted = false;
  inHandler = false;
  returnArmed = false;
  frames.clear();
  stopReason = Stop::Running;
  return true;
}

// ------------------------------------------------------------------
// fetch / decode helpers
// ------------------------------------------------------------------
uint8_t VM::fetch8() { return ram[pc++]; }

uint32_t VM::fetch32() {
  uint32_t v = get32(&ram[pc]);
  pc += 4;
  return v;
}

uint32_t& VM::reg(uint8_t id) { return id == REG_SP ? sp : r[id & 15]; }

uint32_t VM::addrOf(uint8_t base, uint32_t imm) {
  return base == BASE_ABS ? imm : reg(base) + imm;
}

// ------------------------------------------------------------------
// memory (all accesses are checked; faults are raised as exceptions)
// ------------------------------------------------------------------
uint8_t VM::rd8(uint32_t a) {
  if (a < NULL_GUARD || (uint64_t)a + 1 > ram.size()) memFault(a, 1, false, ram.size());
  return ram[a];
}
uint16_t VM::rd16(uint32_t a) {
  if (a < NULL_GUARD || (uint64_t)a + 2 > ram.size()) memFault(a, 2, false, ram.size());
  return (uint16_t)(ram[a] | (ram[a + 1] << 8));
}
uint32_t VM::rd32(uint32_t a) {
  if (a < NULL_GUARD || (uint64_t)a + 4 > ram.size()) memFault(a, 4, false, ram.size());
  return get32(&ram[a]);
}
void VM::wr8(uint32_t a, uint8_t v) {
  if (a < NULL_GUARD || (uint64_t)a + 1 > ram.size()) memFault(a, 1, true, ram.size());
  ram[a] = v;
}
void VM::wr16(uint32_t a, uint16_t v) {
  if (a < NULL_GUARD || (uint64_t)a + 2 > ram.size()) memFault(a, 2, true, ram.size());
  ram[a] = (uint8_t)(v & 0xFF);
  ram[a + 1] = (uint8_t)(v >> 8);
}
void VM::wr32(uint32_t a, uint32_t v) {
  if (a < NULL_GUARD || (uint64_t)a + 4 > ram.size()) memFault(a, 4, true, ram.size());
  put32(ram, a, v);
}

void VM::push(uint32_t v) {
  if (sp < 4 || sp - 4 < HEAP_LIMIT) {
    char b[200];
    snprintf(b, sizeof b,
             "stack overflow: sp=0x%08X would cross the stack limit 0x%08X "
             "(the stack lives between 0x%08X and 0x%08X)",
             (unsigned)sp, (unsigned)HEAP_LIMIT, (unsigned)HEAP_LIMIT,
             (unsigned)ram.size());
    throw VMFault{EXC_STACK, sp, b};
  }
  sp -= 4;
  wr32(sp, v);
}

uint32_t VM::pop() {
  uint32_t v = rd32(sp);
  sp += 4;
  return v;
}

std::string VM::readCStr(uint32_t a) {
  std::string s;
  for (uint32_t i = 0; i < (1u << 20); i++) {
    uint32_t p = a + i;
    if (p < NULL_GUARD || (uint64_t)p >= ram.size()) {
      char b[140];
      snprintf(b, sizeof b, "string at 0x%08X runs outside RAM (byte %u of the string)",
               (unsigned)a, (unsigned)i);
      throw VMFault{EXC_MEM_FAULT, p, b};
    }
    uint8_t c = ram[p];
    if (!c) return s;
    s.push_back((char)c);
  }
  char b[140];
  snprintf(b, sizeof b, "unterminated string at 0x%08X (no NUL byte within 1 MB)", (unsigned)a);
  throw VMFault{EXC_MEM_FAULT, a, b};
}

// ------------------------------------------------------------------
// flags
// ------------------------------------------------------------------
void VM::setLogic(uint32_t res) {
  flags = (res == 0 ? FLAG_Z : 0) | (res & 0x80000000u ? FLAG_N : 0);
}

void VM::setArith(uint32_t a, uint32_t b, uint32_t res, bool sub) {
  uint32_t f = 0;
  if (res == 0) f |= FLAG_Z;
  if (res & 0x80000000u) f |= FLAG_N;
  if (sub) {
    if (a < b) f |= FLAG_C;                                   // borrow
    if (((a ^ b) & (a ^ res)) & 0x80000000u) f |= FLAG_V;     // signed overflow
  } else {
    if (res < a) f |= FLAG_C;                                 // carry out
    if ((~(a ^ b) & (a ^ res)) & 0x80000000u) f |= FLAG_V;
  }
  flags = f;
}

bool VM::cond(uint8_t op) {
  bool z = flags & FLAG_Z, n = flags & FLAG_N, c = flags & FLAG_C, v = flags & FLAG_V;
  switch (op) {
    case OP_JEQ: return z;
    case OP_JNE: return !z;
    case OP_JLT: return n != v;
    case OP_JLE: return z || (n != v);
    case OP_JGT: return !z && (n == v);
    case OP_JGE: return n == v;
    case OP_JLTU: return c;
    case OP_JGEU: return !c;
    default: return false;
  }
}

// ------------------------------------------------------------------
// exceptions
// ------------------------------------------------------------------
void VM::raise(int exc, uint32_t addr, const std::string& detail) {
  exception = exc;
  excPC = insnPC;
  excAddr = addr;
  excDetail = detail;
  put32(ram, SI_EXC, (uint32_t)exc);
  put32(ram, SI_EXCPC, insnPC);
  put32(ram, SI_EXCAD, addr);

  uint32_t vec = (exc >= 0 && exc < (int)IVT_ENTRIES) ? get32(&ram[IVT_BASE + exc * 4]) : 0;
  if (vec != 0 && !inHandler) {
    // the handler is kernel code: unwind any user program that was running
    if (!frames.empty()) {
      sp = frames.back().resumeSP;
      frames.clear();
    }
    inHandler = true;  // no nesting: a fault inside a handler is fatal
    pc = vec;
    stopReason = Stop::Running;
    return;
  }
  halted = true;
  stopReason = Stop::Exception;
}

void VM::popExecFrame() {
  if (frames.empty()) {
    halted = true;
    exitCode = (int)r[0];
    stopReason = Stop::Exit;
    return;
  }
  ExecFrame f = frames.back();
  frames.pop_back();
  pc = f.resumePC;
  sp = f.resumeSP;
  r[1] = 0;  // success marker for SYS_EXEC
}

// ------------------------------------------------------------------
// system calls
// ------------------------------------------------------------------
void VM::doSyscall(uint32_t n) {
  switch (n) {
    case SYS_EXIT: {
      int code = (int)r[0];
      if (!frames.empty()) {
        ExecFrame f = frames.back();
        frames.pop_back();
        pc = f.resumePC;
        sp = f.resumeSP;
        r[0] = (uint32_t)code;
        r[1] = 0;
      } else {
        halted = true;
        exitCode = code;
        stopReason = Stop::Exit;
      }
      break;
    }
    case SYS_PUTC: host->putc((char)(r[0] & 0xFF)); break;
    case SYS_PUTS: {
      std::string s = readCStr(r[0]);
      host->write(s);
      break;
    }
    case SYS_GETC: r[0] = (uint32_t)host->getc(); break;
    case SYS_GETS: {
      uint32_t p = r[0], mx = r[1];
      if (mx == 0) { r[0] = 0; break; }
      if (mx > 65536) mx = 65536;
      std::vector<char> tmp(mx);
      int len = host->gets(tmp.data(), (int)mx);
      if (len < 0) { r[0] = (uint32_t)-1; break; }
      if (p < NULL_GUARD || (uint64_t)p + len + 1 > ram.size())
        memFault(p, (uint32_t)(len + 1), true, ram.size());
      memcpy(&ram[p], tmp.data(), (size_t)len);
      ram[p + len] = 0;
      r[0] = (uint32_t)len;
      break;
    }
    case SYS_CLEAR: host->clear(); break;
    case SYS_MILLIS: r[0] = host->millis(); break;
    case SYS_SLEEP: host->sleep(r[0]); break;
    case SYS_RAND: r[0] = host->rand(); break;
    case SYS_PUTN: host->putNumber((int32_t)r[0], (int)r[1]); break;
    case SYS_COLOR: host->setColor((int)r[0]); break;
    case SYS_MALLOC: {
      uint32_t want = (r[0] + 15u) & ~15u;
      if (want == 0) want = 16;
      if ((uint64_t)heapPtr + want > HEAP_LIMIT) { r[0] = 0; break; }
      r[0] = heapPtr;
      heapPtr += want;
      break;
    }
    case SYS_FREE: break;
    case SYS_FOPEN: r[0] = (uint32_t)host->open(readCStr(r[0]), (int)r[1]); break;
    case SYS_READ: {
      uint32_t p = r[1], cnt = r[2];
      if (cnt == 0) { r[0] = 0; break; }
      if (p < NULL_GUARD || (uint64_t)p + cnt > ram.size())
        memFault(p, cnt, false, ram.size());
      r[0] = (uint32_t)host->read((int)r[0], &ram[p], (int)cnt);
      break;
    }
    case SYS_WRITE: {
      uint32_t p = r[1], cnt = r[2];
      if (cnt == 0) { r[0] = 0; break; }
      if (p < NULL_GUARD || (uint64_t)p + cnt > ram.size())
        memFault(p, cnt, true, ram.size());
      r[0] = (uint32_t)host->write((int)r[0], &ram[p], (int)cnt);
      break;
    }
    case SYS_CLOSE: r[0] = (uint32_t)host->close((int)r[0]); break;
    case SYS_SIZE: r[0] = (uint32_t)host->size(readCStr(r[0])); break;
    case SYS_LIST: {
      uint32_t p = r[1], mx = r[2];
      if (mx == 0) { r[0] = 0; break; }
      if (p < NULL_GUARD || (uint64_t)p + mx > ram.size())
        memFault(p, mx, true, ram.size());
      r[0] = (uint32_t)host->list((int)r[0], (char*)&ram[p], (int)mx);
      break;
    }
    case SYS_REMOVE: r[0] = (uint32_t)host->remove(readCStr(r[0])); break;
    case SYS_EXISTS: r[0] = (uint32_t)host->exists(readCStr(r[0])); break;
    case SYS_MONITOR: stopReason = Stop::Monitor; break;
    case SYS_EXEC: {
      std::string path = readCStr(r[0]);
      std::vector<uint8_t> bytes;
      std::string err, why;
      Image img;
      if (!host->readFile(path, &bytes, &err)) {
        why = err;
      } else if (!Image::parse(bytes, &img, &err)) {
        why = err;
      } else if (img.load != USER_BASE) {
        char b[140];
        snprintf(b, sizeof b, "image is linked at 0x%08X but 'exec' requires 0x%08X",
                 (unsigned)img.load, (unsigned)USER_BASE);
        why = b;
      } else if ((uint64_t)img.load + img.data.size() > ram.size()) {
        why = "image does not fit into RAM";
      }
      if (!why.empty()) {
        host->lastError = why;
        r[0] = (uint32_t)-1;
        r[1] = (uint32_t)-1;
        break;
      }
      host->lastError.clear();
      if (!img.data.empty()) memcpy(&ram[img.load], img.data.data(), img.data.size());
      uint32_t saveSP = sp;
      push(EXEC_RETURN);
      frames.push_back({pc, saveSP});
      pc = img.entry;
      break;
    }
    case SYS_EXCDONE: inHandler = false; break;
    case SYS_CMDS: host->setGuestCommands(readCStr(r[0])); break;
    case SYS_DIAG: {
      std::string subject = r[1] ? readCStr(r[1]) : std::string();
      std::string detail = r[2] ? readCStr(r[2]) : std::string();
      host->diag((int)r[0], subject, detail);
      break;
    }
    case SYS_HIST: {
      uint32_t p = r[1], mx = r[2];
      if (mx == 0) { r[0] = 0; break; }
      if (p < NULL_GUARD || (uint64_t)p + mx > ram.size())
        throw VMFault{EXC_MEM_FAULT, p, "history buffer out of range"};
      r[0] = (uint32_t)host->hist((int)r[0], (char*)&ram[p], (int)mx);
      break;
    }
    case SYS_DATE: {
      uint32_t p = r[0], mx = r[1];
      if (mx == 0) { r[0] = 0; break; }
      if (p < NULL_GUARD || (uint64_t)p + mx > ram.size())
        throw VMFault{EXC_MEM_FAULT, p, "date buffer out of range"};
      std::string s = host->dateText();
      size_t k = std::min<size_t>(s.size(), (size_t)(mx - 1));
      memcpy(&ram[p], s.data(), k);
      ram[p + k] = 0;
      r[0] = (uint32_t)k;
      break;
    }
    default: {
      char b[140];
      snprintf(b, sizeof b, "unknown system call %u (valid numbers are 0..%u)", (unsigned)n,
               (unsigned)SYS_DATE);
      throw VMFault{EXC_INVALID_OP, insnPC, b};
    }
  }
}

// ------------------------------------------------------------------
// execution
// ------------------------------------------------------------------
void VM::execOne() {
  if ((uint64_t)pc + MAX_INSN > ram.size()) {
    char b[160];
    snprintf(b, sizeof b,
             "pc=0x%08X is outside RAM (valid range 0x%08X..0x%08X): the program "
             "jumped to an address that holds no code",
             (unsigned)pc, (unsigned)NULL_GUARD, (unsigned)(ram.size() - MAX_INSN));
    throw VMFault{EXC_MEM_FAULT, pc, b};
  }
  insnPC = pc;
  uint8_t op = fetch8();

  switch (op) {
    case OP_NOP: return;
    case OP_HALT:
      halted = true;
      stopReason = Stop::Halt;
      return;
    case OP_BREAK:
      stopReason = Stop::Break;
      return;

    case OP_MOV: {
      uint8_t d = fetch8(), s = fetch8();
      uint32_t v = reg(s);
      reg(d) = v;
      return;
    }
    case OP_LI: {
      uint8_t d = fetch8();
      uint32_t v = fetch32();
      reg(d) = v;
      return;
    }
    case OP_LEA: {
      uint8_t d = fetch8(), b = fetch8();
      uint32_t imm = fetch32();
      uint32_t a = addrOf(b, imm);
      reg(d) = a;
      return;
    }
    case OP_LD8: {
      uint8_t d = fetch8(), b = fetch8();
      uint32_t imm = fetch32();
      uint32_t a = addrOf(b, imm);
      reg(d) = rd8(a);
      return;
    }
    case OP_LD16: {
      uint8_t d = fetch8(), b = fetch8();
      uint32_t imm = fetch32();
      uint32_t a = addrOf(b, imm);
      reg(d) = rd16(a);
      return;
    }
    case OP_LD32: {
      uint8_t d = fetch8(), b = fetch8();
      uint32_t imm = fetch32();
      uint32_t a = addrOf(b, imm);
      reg(d) = rd32(a);
      return;
    }
    case OP_LDS8: {
      uint8_t d = fetch8(), b = fetch8();
      uint32_t imm = fetch32();
      uint32_t a = addrOf(b, imm);
      reg(d) = (uint32_t)(int32_t)(int8_t)rd8(a);
      return;
    }
    case OP_LDS16: {
      uint8_t d = fetch8(), b = fetch8();
      uint32_t imm = fetch32();
      uint32_t a = addrOf(b, imm);
      reg(d) = (uint32_t)(int32_t)(int16_t)rd16(a);
      return;
    }
    case OP_ST8: {
      uint8_t s = fetch8(), b = fetch8();
      uint32_t imm = fetch32();
      uint32_t a = addrOf(b, imm);
      uint32_t v = reg(s);
      wr8(a, (uint8_t)v);
      return;
    }
    case OP_ST16: {
      uint8_t s = fetch8(), b = fetch8();
      uint32_t imm = fetch32();
      uint32_t a = addrOf(b, imm);
      uint32_t v = reg(s);
      wr16(a, (uint16_t)v);
      return;
    }
    case OP_ST32: {
      uint8_t s = fetch8(), b = fetch8();
      uint32_t imm = fetch32();
      uint32_t a = addrOf(b, imm);
      uint32_t v = reg(s);
      wr32(a, v);
      return;
    }

    case OP_PUSH: {
      uint8_t s = fetch8();
      uint32_t v = reg(s);
      push(v);
      return;
    }
    case OP_POP: {
      uint8_t d = fetch8();
      uint32_t v = pop();
      reg(d) = v;
      return;
    }

    case OP_ADD: {
      uint8_t d = fetch8(), s = fetch8();
      uint32_t a = reg(d), b = reg(s), res = a + b;
      reg(d) = res;
      setArith(a, b, res, false);
      return;
    }
    case OP_SUB: {
      uint8_t d = fetch8(), s = fetch8();
      uint32_t a = reg(d), b = reg(s), res = a - b;
      reg(d) = res;
      setArith(a, b, res, true);
      return;
    }
    case OP_MUL: {
      uint8_t d = fetch8(), s = fetch8();
      uint32_t a = reg(d), b = reg(s), res = a * b;
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_DIV: {
      uint8_t d = fetch8(), s = fetch8();
      int32_t a = (int32_t)reg(d), b = (int32_t)reg(s);
      if (b == 0)
        throw VMFault{EXC_DIV_ZERO, insnPC,
                      "divide by zero: div " + regNameOf(d) + ", " + regNameOf(s) + " with " +
                          regNameOf(s) + " = 0"};
      reg(d) = (a == INT32_MIN && b == -1) ? 0u : (uint32_t)(a / b);
      setLogic(reg(d));
      return;
    }
    case OP_MOD: {
      uint8_t d = fetch8(), s = fetch8();
      int32_t a = (int32_t)reg(d), b = (int32_t)reg(s);
      if (b == 0)
        throw VMFault{EXC_DIV_ZERO, insnPC,
                      "modulo by zero: mod " + regNameOf(d) + ", " + regNameOf(s) + " with " +
                          regNameOf(s) + " = 0"};
      reg(d) = (a == INT32_MIN && b == -1) ? 0u : (uint32_t)(a % b);
      setLogic(reg(d));
      return;
    }
    case OP_AND: {
      uint8_t d = fetch8(), s = fetch8();
      uint32_t res = reg(d) & reg(s);
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_OR: {
      uint8_t d = fetch8(), s = fetch8();
      uint32_t res = reg(d) | reg(s);
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_XOR: {
      uint8_t d = fetch8(), s = fetch8();
      uint32_t res = reg(d) ^ reg(s);
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_NOT: {
      uint8_t d = fetch8();
      uint32_t res = ~reg(d);
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_NEG: {
      uint8_t d = fetch8();
      uint32_t a = reg(d), res = (uint32_t)0 - a;
      reg(d) = res;
      setArith(0, a, res, true);
      return;
    }
    case OP_SHL: {
      uint8_t d = fetch8(), s = fetch8();
      uint32_t res = reg(d) << (reg(s) & 31);
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_SHR: {
      uint8_t d = fetch8(), s = fetch8();
      uint32_t res = reg(d) >> (reg(s) & 31);
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_SAR: {
      uint8_t d = fetch8(), s = fetch8();
      uint32_t res = (uint32_t)((int32_t)reg(d) >> (reg(s) & 31));
      reg(d) = res;
      setLogic(res);
      return;
    }

    case OP_ADDI: {
      uint8_t d = fetch8();
      uint32_t b = fetch32();
      uint32_t a = reg(d), res = a + b;
      reg(d) = res;
      setArith(a, b, res, false);
      return;
    }
    case OP_SUBI: {
      uint8_t d = fetch8();
      uint32_t b = fetch32();
      uint32_t a = reg(d), res = a - b;
      reg(d) = res;
      setArith(a, b, res, true);
      return;
    }
    case OP_ANDI: {
      uint8_t d = fetch8();
      uint32_t res = reg(d) & fetch32();
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_ORI: {
      uint8_t d = fetch8();
      uint32_t res = reg(d) | fetch32();
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_XORI: {
      uint8_t d = fetch8();
      uint32_t res = reg(d) ^ fetch32();
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_SHLI: {
      uint8_t d = fetch8();
      uint32_t res = reg(d) << (fetch32() & 31);
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_SHRI: {
      uint8_t d = fetch8();
      uint32_t res = reg(d) >> (fetch32() & 31);
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_MULI: {
      uint8_t d = fetch8();
      uint32_t res = reg(d) * fetch32();
      reg(d) = res;
      setLogic(res);
      return;
    }
    case OP_DIVI: {
      uint8_t d = fetch8();
      int32_t b = (int32_t)fetch32();
      int32_t a = (int32_t)reg(d);
      if (b == 0)
        throw VMFault{EXC_DIV_ZERO, insnPC,
                      "divide by zero: divi " + regNameOf(d) + ", 0"};
      reg(d) = (a == INT32_MIN && b == -1) ? 0u : (uint32_t)(a / b);
      setLogic(reg(d));
      return;
    }
    case OP_MODI: {
      uint8_t d = fetch8();
      int32_t b = (int32_t)fetch32();
      int32_t a = (int32_t)reg(d);
      if (b == 0)
        throw VMFault{EXC_DIV_ZERO, insnPC,
                      "modulo by zero: modi " + regNameOf(d) + ", 0"};
      reg(d) = (a == INT32_MIN && b == -1) ? 0u : (uint32_t)(a % b);
      setLogic(reg(d));
      return;
    }

    case OP_CMP: {
      uint8_t a = fetch8(), b = fetch8();
      uint32_t x = reg(a), y = reg(b);
      setArith(x, y, x - y, true);
      return;
    }
    case OP_CMPI: {
      uint8_t a = fetch8();
      uint32_t x = reg(a), y = fetch32();
      setArith(x, y, x - y, true);
      return;
    }
    case OP_TST: {
      uint8_t a = fetch8(), b = fetch8();
      setLogic(reg(a) & reg(b));
      return;
    }

    case OP_JMP: pc = fetch32(); return;
    case OP_JEQ:
    case OP_JNE:
    case OP_JLT:
    case OP_JLE:
    case OP_JGT:
    case OP_JGE:
    case OP_JLTU:
    case OP_JGEU: {
      uint32_t t = fetch32();
      if (cond(op)) pc = t;
      return;
    }
    case OP_JMPR: {
      uint8_t d = fetch8();
      pc = reg(d);
      return;
    }
    case OP_CALL: {
      uint32_t t = fetch32();
      push(pc);
      pc = t;
      return;
    }
    case OP_CALLR: {
      uint8_t d = fetch8();
      uint32_t t = reg(d);
      push(pc);
      pc = t;
      return;
    }
    case OP_RET: {
      uint32_t ra = pop();
      if (ra == EXEC_RETURN) {
        popExecFrame();
      } else {
        pc = ra;
      }
      return;
    }

    case OP_SYSCALL: doSyscall(fetch32()); return;

    case OP_INC: {
      uint8_t d = fetch8();
      uint32_t a = reg(d), res = a + 1;
      reg(d) = res;
      setArith(a, 1, res, false);
      return;
    }
    case OP_DEC: {
      uint8_t d = fetch8();
      uint32_t a = reg(d), res = a - 1;
      reg(d) = res;
      setArith(a, 1, res, true);
      return;
    }

    default: {
      char b[140];
      snprintf(b, sizeof b,
               "invalid opcode 0x%02X: no such instruction (run 'isa' in the monitor "
               "to list the valid opcodes)",
               (unsigned)op);
      throw VMFault{EXC_INVALID_OP, insnPC, b};
    }
  }
}

VM::Stop VM::step() {
  if (halted) return stopReason;
  try {
    execOne();
  } catch (const VMFault& f) {
    raise(f.exc, f.addr, f.detail);
  }
  insnCount++;
  if (stopReason == Stop::Running && host) {
    if (host->interrupted)
      stopReason = Stop::Interrupted;
    else if (host->eof && !host->tty)
      stopReason = Stop::Interrupted;  // scripted input exhausted
  }
  return stopReason;
}

VM::Stop VM::run() {
  if (halted) return stopReason;
  uint32_t tick = 0;
  while (true) {
    if (!skipBreakOnce) {
      for (uint32_t b : breakpoints) {
        if (b == pc) {
          stopReason = Stop::Break;
          return stopReason;
        }
      }
    }
    skipBreakOnce = false;
    if (onStep) onStep(*this);
    Stop s = step();
    if (s != Stop::Running) return s;
    if (++tick >= 4096) {
      tick = 0;
      if (host && host->pollInterrupt()) {
        stopReason = Stop::Interrupted;
        return stopReason;
      }
    }
  }
}

}  // namespace infact

