// InFact VM - instruction set description table
#pragma once
#include <cstdint>
#include <string>

namespace infact {

// operand classes (decide the binary encoding of an instruction)
enum {
  C_NONE,  // [op]
  C_RR,    // [op][rd][rs]
  C_R,     // [op][rd]
  C_RI,    // [op][rd][imm32]
  C_LD,    // [op][rd][base][imm32]      rd = [base+imm]
  C_ST,    // [op][rs][base][imm32]      [base+imm] = rs
  C_J,     // [op][addr32]
  C_SYS    // [op][imm32]
};

struct OpInfo {
  const char* name;  // canonical mnemonic
  uint8_t op;
  int cls;
};

// lookup by mnemonic (case-insensitive, aliases included); nullptr if unknown
const OpInfo* opInfoByName(const std::string& name);
// lookup by opcode; nullptr if unknown
const OpInfo* opInfoByOp(uint8_t op);

// enumeration of the instruction table (used by help, completion, suggestions)
int opCount();
const OpInfo* opAt(int i);
// enumeration of the mnemonic aliases
int aliasCount();
const char* aliasFrom(int i);
const char* aliasTo(int i);
// operand class name, e.g. "rd, rs" / "rd, [base+imm]"
const char* classText(int cls);

// Disassemble the instruction at `addr`. Returns the text and stores its
// encoded length in *len (0 when the address is not readable).
std::string disasmOne(const uint8_t* mem, size_t size, uint32_t addr, uint32_t* len);

}  // namespace infact
