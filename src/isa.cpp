// InFact VM - instruction set table
#include "isa.h"
#include "infact.h"
#include <cctype>
#include <cstring>

namespace infact {

static const OpInfo kOps[] = {
    {"nop", OP_NOP, C_NONE},
    {"halt", OP_HALT, C_NONE},
    {"break", OP_BREAK, C_NONE},
    {"ret", OP_RET, C_NONE},

    {"mov", OP_MOV, C_RR},
    {"li", OP_LI, C_RI},
    {"lea", OP_LEA, C_LD},
    {"ld8", OP_LD8, C_LD},
    {"ld16", OP_LD16, C_LD},
    {"ld32", OP_LD32, C_LD},
    {"lds8", OP_LDS8, C_LD},
    {"lds16", OP_LDS16, C_LD},
    {"st8", OP_ST8, C_ST},
    {"st16", OP_ST16, C_ST},
    {"st32", OP_ST32, C_ST},

    {"push", OP_PUSH, C_R},
    {"pop", OP_POP, C_R},

    {"add", OP_ADD, C_RR},
    {"sub", OP_SUB, C_RR},
    {"mul", OP_MUL, C_RR},
    {"div", OP_DIV, C_RR},
    {"mod", OP_MOD, C_RR},
    {"and", OP_AND, C_RR},
    {"or", OP_OR, C_RR},
    {"xor", OP_XOR, C_RR},
    {"not", OP_NOT, C_R},
    {"neg", OP_NEG, C_R},
    {"shl", OP_SHL, C_RR},
    {"shr", OP_SHR, C_RR},
    {"sar", OP_SAR, C_RR},

    {"addi", OP_ADDI, C_RI},
    {"subi", OP_SUBI, C_RI},
    {"andi", OP_ANDI, C_RI},
    {"ori", OP_ORI, C_RI},
    {"xori", OP_XORI, C_RI},
    {"shli", OP_SHLI, C_RI},
    {"shri", OP_SHRI, C_RI},
    {"muli", OP_MULI, C_RI},
    {"divi", OP_DIVI, C_RI},
    {"modi", OP_MODI, C_RI},

    {"cmp", OP_CMP, C_RR},
    {"cmpi", OP_CMPI, C_RI},
    {"tst", OP_TST, C_RR},

    {"jmp", OP_JMP, C_J},
    {"jeq", OP_JEQ, C_J},
    {"jne", OP_JNE, C_J},
    {"jlt", OP_JLT, C_J},
    {"jle", OP_JLE, C_J},
    {"jgt", OP_JGT, C_J},
    {"jge", OP_JGE, C_J},
    {"jltu", OP_JLTU, C_J},
    {"jgeu", OP_JGEU, C_J},
    {"jmpr", OP_JMPR, C_R},

    {"call", OP_CALL, C_J},
    {"callr", OP_CALLR, C_R},

    {"syscall", OP_SYSCALL, C_SYS},

    {"inc", OP_INC, C_R},
    {"dec", OP_DEC, C_R},
};

static const int kOpCount = (int)(sizeof(kOps) / sizeof(kOps[0]));

// mnemonic aliases -> canonical mnemonic
struct Alias {
  const char* from;
  const char* to;
};
static const Alias kAliases[] = {
    {"je", "jeq"},  {"jz", "jeq"},   {"jne", "jne"},  {"jnz", "jne"},
    {"jl", "jlt"},  {"jle", "jle"},  {"jg", "jgt"},   {"jge", "jge"},
    {"jb", "jltu"}, {"jlu", "jltu"}, {"jae", "jgeu"},
    {"la", "li"},   {"move", "mov"}, {"b", "break"},
};

static std::string lower(const std::string& s) {
  std::string r = s;
  for (auto& c : r) c = (char)std::tolower((unsigned char)c);
  return r;
}

const OpInfo* opInfoByOp(uint8_t op) {
  for (int i = 0; i < kOpCount; i++)
    if (kOps[i].op == op) return &kOps[i];
  return nullptr;
}

const OpInfo* opInfoByName(const std::string& name) {
  std::string n = lower(name);
  for (const auto& a : kAliases) {
    if (n == a.from) {
      n = a.to;
      break;
    }
  }
  for (int i = 0; i < kOpCount; i++)
    if (n == kOps[i].name) return &kOps[i];
  return nullptr;
}

int opCount() { return kOpCount; }

const OpInfo* opAt(int i) { return (i >= 0 && i < kOpCount) ? &kOps[i] : nullptr; }

static const int kAliasCount = (int)(sizeof(kAliases) / sizeof(kAliases[0]));

int aliasCount() { return kAliasCount; }

const char* aliasFrom(int i) { return (i >= 0 && i < kAliasCount) ? kAliases[i].from : ""; }

const char* aliasTo(int i) { return (i >= 0 && i < kAliasCount) ? kAliases[i].to : ""; }

const char* classText(int cls) {
  switch (cls) {
    case C_NONE: return "";
    case C_R: return "rd";
    case C_RR: return "rd, rs";
    case C_RI: return "rd, imm32";
    case C_LD: return "rd, [base+imm32]";
    case C_ST: return "[base+imm32], rs";
    case C_J: return "addr32";
    case C_SYS: return "imm32";
    default: return "?";
  }
}

}  // namespace infact
