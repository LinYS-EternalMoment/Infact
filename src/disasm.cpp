// InFact VM - disassembler
#include "isa.h"
#include "infact.h"
#include <cstdio>
#include <string>

namespace infact {

namespace {

std::string regName(uint8_t id) {
  if (id == REG_SP) return "sp";
  char b[8];
  snprintf(b, sizeof b, "r%u", (unsigned)(id & 15));
  return b;
}

std::string immText(uint32_t v) {
  char b[24];
  int32_t s = (int32_t)v;
  if (s < 0)
    snprintf(b, sizeof b, "-0x%X", (unsigned)(-(int64_t)s));
  else
    snprintf(b, sizeof b, "0x%X", (unsigned)v);
  return b;
}

std::string memText(uint8_t base, uint32_t imm) {
  char b[64];
  if (base == BASE_ABS) {
    snprintf(b, sizeof b, "[0x%X]", (unsigned)imm);
    return b;
  }
  std::string r = regName(base);
  int32_t s = (int32_t)imm;
  if (s == 0)
    snprintf(b, sizeof b, "[%s]", r.c_str());
  else if (s > 0)
    snprintf(b, sizeof b, "[%s+0x%X]", r.c_str(), (unsigned)s);
  else
    snprintf(b, sizeof b, "[%s-0x%X]", r.c_str(), (unsigned)(-s));
  return b;
}

uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

}  // namespace

std::string disasmOne(const uint8_t* mem, size_t size, uint32_t addr, uint32_t* len) {
  if (len) *len = 0;
  if ((uint64_t)addr + 1 > size) return "??";
  uint8_t op = mem[addr];
  const OpInfo* oi = opInfoByOp(op);
  if (!oi) {
    if (len) *len = 1;
    char b[32];
    snprintf(b, sizeof b, ".byte 0x%02X", (unsigned)op);
    return b;
  }

  uint32_t need = 1;
  switch (oi->cls) {
    case C_NONE: need = 1; break;
    case C_R: need = 2; break;
    case C_RR: need = 3; break;
    case C_RI: need = 6; break;
    case C_LD:
    case C_ST: need = 7; break;
    case C_J:
    case C_SYS: need = 5; break;
    default: need = 1; break;
  }
  if ((uint64_t)addr + need > size) {
    if (len) *len = 1;
    return "?? (truncated)";
  }
  if (len) *len = need;

  const uint8_t* p = mem + addr;
  std::string name = oi->name;
  switch (oi->cls) {
    case C_NONE: return name;
    case C_R: return name + " " + regName(p[1]);
    case C_RR: return name + " " + regName(p[1]) + ", " + regName(p[2]);
    case C_RI: return name + " " + regName(p[1]) + ", " + immText(le32(p + 2));
    case C_LD:
      return name + " " + regName(p[1]) + ", " + memText(p[2], le32(p + 3));
    case C_ST:
      return name + " " + memText(p[2], le32(p + 3)) + ", " + regName(p[1]);
    case C_J: {
      char b[32];
      snprintf(b, sizeof b, "0x%08X", (unsigned)le32(p + 1));
      return name + " " + b;
    }
    case C_SYS: {
      uint32_t n = le32(p + 1);
      char b[64];
      snprintf(b, sizeof b, "%u", (unsigned)n);
      return name + " " + b + "  ; " + sysName(n);
    }
    default: return name;
  }
}

}  // namespace infact
