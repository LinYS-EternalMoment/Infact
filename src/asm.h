// InFact VM - assembler
#pragma once
#include <string>
#include <vector>

#include "infact.h"

namespace infact {

// one assembler diagnostic (a syntax / layout / symbol error)
struct AsmDiag {
  int line = 0;          // 1 based source line (0 = the file as a whole)
  int col = 0;           // 1 based column of the offending token (0 = unknown)
  std::string message;   // "unknown instruction 'movv'"
  std::string hint;      // "did you mean 'mov'?" / "registers are r0..r15 and sp"
  std::string text;      // the offending source line, as written
};

// Assemble InFact assembly source into a loadable image.
// srcName is only used in error messages. Every diagnostic is appended to
// *diags; *err (optional) receives a plain text rendering of them.
bool assemble(const std::string& src, const std::string& srcName, Image* out,
              std::vector<AsmDiag>* diags, std::string* err);

// convenience wrapper that only produces the plain text error
bool assemble(const std::string& src, const std::string& srcName, Image* out,
              std::string* err);

}  // namespace infact
