// InFact VM - two pass assembler
#include "asm.h"
#include "isa.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <sstream>
#include <vector>

namespace infact {

namespace {

struct Line {
  int no = 0;
  std::string raw;      // the line exactly as written
  size_t mnemPos = 0;   // offset of the mnemonic inside raw
  std::string label;
  std::string mnem;
  std::vector<std::string> ops;
};

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && isspace((unsigned char)s[a])) a++;
  while (b > a && isspace((unsigned char)s[b - 1])) b--;
  return s.substr(a, b - a);
}

std::string lowerStr(const std::string& s) {
  std::string r = s;
  for (auto& c : r) c = (char)tolower((unsigned char)c);
  return r;
}

int levenshtein(const std::string& a, const std::string& b) {
  std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
  for (size_t j = 0; j <= b.size(); j++) prev[j] = (int)j;
  for (size_t i = 1; i <= a.size(); i++) {
    cur[0] = (int)i;
    for (size_t j = 1; j <= b.size(); j++) {
      int cost = (tolower((unsigned char)a[i - 1]) == tolower((unsigned char)b[j - 1])) ? 0 : 1;
      cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
    }
    prev = cur;
  }
  return prev[b.size()];
}

// "did you mean 'x'?" for the closest few words of a pool ("" when nothing fits)
std::string suggestText(const std::string& word, const std::vector<std::string>& pool) {
  struct Cand {
    int d;
    std::string w;
  };
  std::vector<Cand> c;
  int limit = (word.size() >= 4) ? 2 : 1;
  for (const auto& w : pool) {
    int d = levenshtein(word, w);
    if (d <= limit) c.push_back({d, w});
  }
  if (c.empty()) return std::string();
  std::sort(c.begin(), c.end(), [](const Cand& x, const Cand& y) {
    if (x.d != y.d) return x.d < y.d;
    return x.w < y.w;
  });
  std::string s = "did you mean ";
  for (size_t i = 0; i < c.size() && i < 3; i++) {
    if (i) s += (i + 1 == c.size() || i == 2) ? " or " : ", ";
    s += "'" + c[i].w + "'";
  }
  s += "?";
  return s;
}

std::vector<std::string> allMnemonics() {
  std::vector<std::string> v;
  for (int i = 0; i < opCount(); i++) v.push_back(opAt(i)->name);
  for (int i = 0; i < aliasCount(); i++) v.push_back(aliasFrom(i));
  return v;
}

std::vector<std::string> allDirectives() {
  return {".org", ".equ", ".entry", ".byte", ".word", ".ascii", ".asciz", ".space", ".align"};
}

std::string joinWords(const std::vector<std::string>& v, size_t max = 12) {
  std::string s;
  for (size_t i = 0; i < v.size() && i < max; i++) {
    if (i) s += " ";
    s += v[i];
  }
  if (v.size() > max) s += " ...";
  return s;
}

std::string stripComment(const std::string& s) {
  std::string r;
  bool inStr = false, inChar = false;
  for (size_t i = 0; i < s.size(); i++) {
    char c = s[i];
    if (inStr) {
      r.push_back(c);
      if (c == '\\' && i + 1 < s.size()) {
        r.push_back(s[++i]);
      } else if (c == '"') {
        inStr = false;
      }
      continue;
    }
    if (inChar) {
      r.push_back(c);
      if (c == '\\' && i + 1 < s.size()) {
        r.push_back(s[++i]);
      } else if (c == '\'') {
        inChar = false;
      }
      continue;
    }
    if (c == '"') {
      inStr = true;
      r.push_back(c);
      continue;
    }
    if (c == '\'') {
      inChar = true;
      r.push_back(c);
      continue;
    }
    if (c == ';') break;
    if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') break;
    r.push_back(c);
  }
  return r;
}

std::vector<std::string> splitOperands(const std::string& s) {
  std::vector<std::string> out;
  std::string cur;
  bool inStr = false, inChar = false;
  int depth = 0;
  for (size_t i = 0; i < s.size(); i++) {
    char c = s[i];
    if (inStr) {
      cur.push_back(c);
      if (c == '\\' && i + 1 < s.size()) {
        cur.push_back(s[++i]);
      } else if (c == '"') {
        inStr = false;
      }
      continue;
    }
    if (inChar) {
      cur.push_back(c);
      if (c == '\\' && i + 1 < s.size()) {
        cur.push_back(s[++i]);
      } else if (c == '\'') {
        inChar = false;
      }
      continue;
    }
    if (c == '"') {
      inStr = true;
      cur.push_back(c);
      continue;
    }
    if (c == '\'') {
      inChar = true;
      cur.push_back(c);
      continue;
    }
    if (c == '[') depth++;
    if (c == ']') depth--;
    if (c == ',' && depth == 0) {
      out.push_back(trim(cur));
      cur.clear();
      continue;
    }
    cur.push_back(c);
  }
  out.push_back(trim(cur));
  return out;
}

Line parseLine(const std::string& raw, int no) {
  Line L;
  L.no = no;
  L.raw = raw;
  std::string s = trim(stripComment(raw));
  if (s.empty()) return L;

  size_t from = 0;
  size_t colon = s.find(':');
  if (colon != std::string::npos) {
    std::string name = trim(s.substr(0, colon));
    if (!name.empty() && name.find_first_of(" \t\"'[],") == std::string::npos) {
      L.label = name;
      s = trim(s.substr(colon + 1));
      from = colon + 1;
    }
  }
  if (s.empty()) return L;

  size_t sp = s.find_first_of(" \t");
  if (sp == std::string::npos) {
    L.mnem = s;
  } else {
    L.mnem = s.substr(0, sp);
    std::string ops = trim(s.substr(sp + 1));
    if (!ops.empty()) L.ops = splitOperands(ops);
  }
  size_t p = raw.find(L.mnem, from);
  L.mnemPos = (p == std::string::npos) ? from : p;
  return L;
}

bool parseReg(const std::string& in, uint8_t* id) {
  std::string s = lowerStr(trim(in));
  if (s == "sp") {
    *id = REG_SP;
    return true;
  }
  if (s.size() < 2 || s.size() > 3 || s[0] != 'r') return false;
  for (size_t i = 1; i < s.size(); i++)
    if (!isdigit((unsigned char)s[i])) return false;
  int v = atoi(s.c_str() + 1);
  if (v < 0 || v > 15) return false;
  *id = (uint8_t)v;
  return true;
}

int operandCount(int cls) {
  switch (cls) {
    case C_NONE: return 0;
    case C_R: return 1;
    case C_RR: return 2;
    case C_RI: return 2;
    case C_LD: return 2;
    case C_ST: return 2;
    case C_J: return 1;
    case C_SYS: return 1;
    default: return 0;
  }
}

std::string usageOf(const OpInfo* oi) {
  std::string u = oi->name;
  const char* c = classText(oi->cls);
  if (c && *c) u += std::string(" ") + c;
  return u;
}

struct Asm {
  std::string srcName;
  std::vector<Line> lines;
  std::map<std::string, int64_t> syms;
  std::map<std::string, int> symLine;
  std::vector<AsmDiag> errors;
  int pass = 1;
  int curLine = 0;
  std::string curRaw;
  size_t curMnemPos = 0;
  std::string evalWhy;
  uint32_t addr = KERNEL_BASE;
  uint32_t base = 0;
  std::vector<uint8_t> out;
  bool entrySet = false;
  uint32_t entry = 0;
  std::string entryExpr;

  void err(const std::string& m, const std::string& hint = std::string(), int col = 0) {
    AsmDiag d;
    d.line = curLine;
    d.col = col > 0 ? col : (int)curMnemPos + 1;
    d.message = m;
    d.hint = hint;
    d.text = curRaw;
    errors.push_back(d);
  }

  // column (1 based) of a token inside the current line, 0 when not found
  int colOf(const std::string& tok) const {
    if (tok.empty()) return 0;
    size_t p = curRaw.find(tok, curMnemPos);
    return p == std::string::npos ? 0 : (int)p + 1;
  }

  std::string symbolHint() const {
    // evalWhy holds "undefined symbol 'x'"
    std::string w = evalWhy;
    size_t a = w.find('\'');
    size_t b = (a == std::string::npos) ? std::string::npos : w.find('\'', a + 1);
    if (a == std::string::npos || b == std::string::npos) return w;
    std::string name = w.substr(a + 1, b - a - 1);
    std::vector<std::string> pool;
    for (const auto& kv : syms) pool.push_back(kv.first);
    std::string s = suggestText(name, pool);
    if (s.empty()) {
      if (pool.empty())
        return w + " (no symbols are defined yet)";
      return w + " - known symbols: " + joinWords(pool, 8);
    }
    return w + " - " + s;
  }

  void emit(uint8_t b) {
    if (pass == 2) {
      if (out.empty()) base = addr;
      if (addr < base + out.size()) {
        err("output overlaps previously emitted data",
            "two sections were placed at the same address: check your .org directives");
      } else {
        while (base + out.size() < addr) out.push_back(0);
        out.push_back(b);
      }
    }
    addr++;
  }

  void emit32(uint32_t v) {
    emit((uint8_t)(v & 0xFF));
    emit((uint8_t)((v >> 8) & 0xFF));
    emit((uint8_t)((v >> 16) & 0xFF));
    emit((uint8_t)((v >> 24) & 0xFF));
  }

  // expression: numbers (dec/hex/char), symbols, + and -
  bool evalExpr(const std::string& in, int64_t* out) {
    evalWhy.clear();
    std::string s;
    for (char c : in)
      if (!isspace((unsigned char)c)) s.push_back(c);
    if (s.empty()) {
      evalWhy = "the expression is empty";
      return false;
    }

    size_t i = 0;
    int64_t acc = 0;
    bool first = true;
    while (i < s.size()) {
      int sign = 1;
      if (s[i] == '+') {
        i++;
      } else if (s[i] == '-') {
        sign = -1;
        i++;
      } else if (!first) {
        evalWhy = std::string("unexpected character '") + s[i] +
                  "' in the expression (only + and - join terms)";
        return false;
      }
      if (i >= s.size()) {
        evalWhy = "the expression ends after a '+' or '-'";
        return false;
      }

      int64_t v = 0;
      if (s[i] == '\'') {
        i++;
        if (i >= s.size()) {
          evalWhy = "unterminated character literal";
          return false;
        }
        char c = s[i++];
        if (c == '\\') {
          if (i >= s.size()) {
            evalWhy = "unterminated escape in a character literal";
            return false;
          }
          char e = s[i++];
          switch (e) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case '0': c = 0; break;
            case '\\': c = '\\'; break;
            case '\'': c = '\''; break;
            default: c = e; break;
          }
        }
        if (i >= s.size() || s[i] != '\'') {
          evalWhy = "character literals must be closed with ' (for example 'A')";
          return false;
        }
        i++;
        v = (unsigned char)c;
      } else if (isdigit((unsigned char)s[i])) {
        size_t j = i;
        int b = 10;
        if (s[i] == '0' && i + 1 < s.size() && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
          b = 16;
          j = i + 2;
          while (j < s.size() && isxdigit((unsigned char)s[j])) j++;
          if (j == i + 2) {
            evalWhy = "'0x' must be followed by at least one hex digit";
            return false;
          }
        } else {
          while (j < s.size() && isdigit((unsigned char)s[j])) j++;
        }
        v = (int64_t)strtoull(s.substr(i, j - i).c_str(), nullptr, b);
        i = j;
      } else if (isalpha((unsigned char)s[i]) || s[i] == '_' || s[i] == '.') {
        size_t j = i;
        while (j < s.size() && (isalnum((unsigned char)s[j]) || s[j] == '_' || s[j] == '.'))
          j++;
        std::string name = s.substr(i, j - i);
        auto it = syms.find(name);
        if (it == syms.end()) {
          evalWhy = "undefined symbol '" + name + "'";
          return false;
        }
        v = it->second;
        i = j;
      } else {
        evalWhy = std::string("unexpected character '") + s[i] + "' in the expression";
        return false;
      }
      acc += sign * v;
      first = false;
    }
    *out = acc;
    return true;
  }

  // must be resolvable in pass 1 (affects layout)
  bool evalStrict(const std::string& in, int64_t* out) {
    if (!evalExpr(in, out)) {
      err("cannot evaluate '" + in + "'", symbolHint(), colOf(trim(in)));
      return false;
    }
    return true;
  }

  // immediates may reference labels defined later
  bool evalLoose(const std::string& in, int64_t* out) {
    if (evalExpr(in, out)) return true;
    if (pass == 1) {
      *out = 0;
      return true;
    }
    err("cannot evaluate '" + in + "'", symbolHint(), colOf(trim(in)));
    return false;
  }

  bool parseString(const std::string& in, std::string* out) {
    std::string s = trim(in);
    if (s.size() < 2 || s.front() != '"' || s.back() != '"') return false;
    std::string r;
    for (size_t i = 1; i + 1 < s.size(); i++) {
      char c = s[i];
      if (c == '\\' && i + 2 < s.size()) {
        char e = s[++i];
        switch (e) {
          case 'n': r.push_back('\n'); break;
          case 't': r.push_back('\t'); break;
          case 'r': r.push_back('\r'); break;
          case '0': r.push_back('\0'); break;
          case 'e': r.push_back(27); break;
          case '\\': r.push_back('\\'); break;
          case '"': r.push_back('"'); break;
          default: r.push_back(e); break;
        }
      } else {
        r.push_back(c);
      }
    }
    *out = r;
    return true;
  }

  // returns 1 ok, 0 syntax error, -1 expression error (already reported)
  int parseMem(const std::string& in, uint8_t* base_, int64_t* imm) {
    std::string s = trim(in);
    if (s.size() < 2 || s.front() != '[' || s.back() != ']') return 0;
    std::string inner;
    for (char c : s.substr(1, s.size() - 2))
      if (!isspace((unsigned char)c)) inner.push_back(c);
    if (inner.empty()) return 0;

    if (isalpha((unsigned char)inner[0]) || inner[0] == '_') {
      size_t j = 0;
      while (j < inner.size() && (isalnum((unsigned char)inner[j]) || inner[j] == '_')) j++;
      uint8_t id;
      if (!parseReg(inner.substr(0, j), &id)) return 0;
      *base_ = id;
      if (j == inner.size()) {
        *imm = 0;
        return 1;
      }
      if (inner[j] != '+' && inner[j] != '-') return 0;
      return evalLoose(inner.substr(j), imm) ? 1 : -1;
    }
    *base_ = BASE_ABS;
    return evalLoose(inner, imm) ? 1 : -1;
  }

  void need(const Line& L, size_t n, const std::string& usage) {
    if (L.ops.size() != n)
      err("'" + L.mnem + "' expects " + std::to_string(n) + " operand(s), got " +
              std::to_string(L.ops.size()),
          usage.empty() ? std::string() : "usage: " + usage);
  }

  void directive(const std::string& m, const Line& L) {
    if (m == ".org") {
      if (L.ops.size() != 1) {
        err(".org expects 1 operand", "usage: .org <address>   for example: .org 0x1000");
        return;
      }
      int64_t v;
      if (!evalStrict(L.ops[0], &v)) return;
      if (v < 0 || v > 0x7FFFFFFF) {
        err("bad .org address '" + L.ops[0] + "'",
            "the address must be between 0x00000040 and 0x007FFFFF (8 MB of RAM)",
            colOf(L.ops[0]));
        return;
      }
      addr = (uint32_t)v;
      return;
    }
    if (m == ".equ") {
      if (L.ops.size() != 2) {
        err(".equ expects 2 operands", "usage: .equ <name>, <value>   for example: .equ SYS_EXIT, 0");
        return;
      }
      if (pass == 1) {
        std::string nm = trim(L.ops[0]);
        int64_t v;
        if (!evalStrict(L.ops[1], &v)) return;
        if (syms.count(nm))
          err("duplicate symbol '" + nm + "'",
              "first defined at line " + std::to_string(symLine[nm]), colOf(nm));
        else {
          syms[nm] = v;
          symLine[nm] = curLine;
        }
      }
      return;
    }
    if (m == ".entry") {
      if (L.ops.size() != 1) {
        err(".entry expects 1 operand", "usage: .entry <label>   for example: .entry start");
        return;
      }
      entryExpr = trim(L.ops[0]);  // resolved after pass 2 (labels may follow)
      return;
    }
    if (m == ".byte") {
      for (const auto& o : L.ops) {
        int64_t v;
        if (!evalLoose(o, &v)) continue;
        emit((uint8_t)(v & 0xFF));
      }
      return;
    }
    if (m == ".word") {
      for (const auto& o : L.ops) {
        int64_t v;
        if (!evalLoose(o, &v)) continue;
        emit32((uint32_t)v);
      }
      return;
    }
    if (m == ".ascii" || m == ".asciz") {
      if (L.ops.size() != 1) {
        err(m + " expects a string", "usage: " + m + " \"text\"");
        return;
      }
      std::string s;
      if (!parseString(L.ops[0], &s)) {
        err("expected a quoted string",
            "usage: " + m + " \"text\"   (escapes: \\n \\t \\r \\0 \\e \\\\ \\\")",
            colOf(L.ops[0]));
        return;
      }
      for (char c : s) emit((uint8_t)c);
      if (m == ".asciz") emit(0);
      return;
    }
    if (m == ".space") {
      if (L.ops.size() != 1) {
        err(".space expects 1 operand", "usage: .space <bytes>   for example: .space 128");
        return;
      }
      int64_t v;
      if (!evalStrict(L.ops[0], &v)) return;
      if (v < 0 || v > (1 << 24)) {
        err("bad .space size '" + L.ops[0] + "'",
            "the size must be between 0 and 16777216 bytes", colOf(L.ops[0]));
        return;
      }
      for (int64_t i = 0; i < v; i++) emit(0);
      return;
    }
    if (m == ".align") {
      if (L.ops.size() != 1) {
        err(".align expects 1 operand", "usage: .align <power of two>   for example: .align 4");
        return;
      }
      int64_t v;
      if (!evalStrict(L.ops[0], &v)) return;
      if (v > 1 && v <= 4096) {
        while ((addr % (uint32_t)v) != 0) emit(0);
      } else {
        err("bad .align value '" + L.ops[0] + "'",
            "the alignment must be between 2 and 4096", colOf(L.ops[0]));
      }
      return;
    }
    err("unknown directive '" + m + "'",
        "valid directives: " + joinWords(allDirectives()));
  }

  void encode(const OpInfo* oi, const Line& L) {
    int want = operandCount(oi->cls);
    if ((int)L.ops.size() != want) {
      err("'" + std::string(oi->name) + "' expects " + std::to_string(want) +
              " operand(s), got " + std::to_string(L.ops.size()),
          "usage: " + usageOf(oi));
      return;
    }
    switch (oi->cls) {
      case C_NONE:
        emit(oi->op);
        return;
      case C_R: {
        uint8_t d;
        if (!parseReg(L.ops[0], &d)) {
          err("expected a register, got '" + L.ops[0] + "'",
              "registers are r0..r15 and sp", colOf(L.ops[0]));
          return;
        }
        emit(oi->op);
        emit(d);
        return;
      }
      case C_RR: {
        uint8_t d, s;
        if (!parseReg(L.ops[0], &d)) {
          err("expected a register, got '" + L.ops[0] + "'",
              "registers are r0..r15 and sp", colOf(L.ops[0]));
          return;
        }
        if (!parseReg(L.ops[1], &s)) {
          err("expected a register, got '" + L.ops[1] + "'",
              "registers are r0..r15 and sp", colOf(L.ops[1]));
          return;
        }
        emit(oi->op);
        emit(d);
        emit(s);
        return;
      }
      case C_RI: {
        uint8_t d;
        int64_t v;
        if (!parseReg(L.ops[0], &d)) {
          err("expected a register, got '" + L.ops[0] + "'",
              "registers are r0..r15 and sp", colOf(L.ops[0]));
          return;
        }
        if (!evalLoose(L.ops[1], &v)) return;
        emit(oi->op);
        emit(d);
        emit32((uint32_t)v);
        return;
      }
      case C_LD: {
        uint8_t d, b;
        int64_t imm;
        if (!parseReg(L.ops[0], &d)) {
          err("expected a register, got '" + L.ops[0] + "'",
              "registers are r0..r15 and sp", colOf(L.ops[0]));
          return;
        }
        int rc = parseMem(L.ops[1], &b, &imm);
        if (rc == 0) {
          err("expected a memory operand, got '" + L.ops[1] + "'",
              "memory operands look like [r0], [r0+4], [r0-8] or [0x1000]",
              colOf(L.ops[1]));
          return;
        }
        if (rc < 0) return;
        emit(oi->op);
        emit(d);
        emit(b);
        emit32((uint32_t)imm);
        return;
      }
      case C_ST: {
        uint8_t s, b;
        int64_t imm;
        int rc = parseMem(L.ops[0], &b, &imm);
        if (rc == 0) {
          err("expected a memory operand, got '" + L.ops[0] + "'",
              "memory operands look like [r0], [r0+4], [r0-8] or [0x1000]",
              colOf(L.ops[0]));
          return;
        }
        if (rc < 0) return;
        if (!parseReg(L.ops[1], &s)) {
          err("expected a register, got '" + L.ops[1] + "'",
              "registers are r0..r15 and sp", colOf(L.ops[1]));
          return;
        }
        emit(oi->op);
        emit(s);
        emit(b);
        emit32((uint32_t)imm);
        return;
      }
      case C_J: {
        int64_t v;
        if (!evalLoose(L.ops[0], &v)) return;
        emit(oi->op);
        emit32((uint32_t)v);
        return;
      }
      case C_SYS: {
        int64_t v;
        if (!evalLoose(L.ops[0], &v)) return;
        emit(oi->op);
        emit32((uint32_t)v);
        return;
      }
      default:
        err("internal: bad operand class");
        return;
    }
  }

  void run() {
    for (const auto& L : lines) {
      curLine = L.no;
      curRaw = L.raw;
      curMnemPos = L.mnemPos;
      if (!L.label.empty() && pass == 1) {
        if (syms.count(L.label))
          err("duplicate label '" + L.label + "'",
              "first defined at line " + std::to_string(symLine[L.label]),
              (int)L.raw.find(L.label) + 1);
        else {
          syms[L.label] = (int64_t)addr;
          symLine[L.label] = L.no;
        }
      }
      if (L.mnem.empty()) continue;
      std::string m = lowerStr(L.mnem);
      if (!m.empty() && m[0] == '.') {
        directive(m, L);
        continue;
      }
      const OpInfo* oi = opInfoByName(m);
      if (!oi) {
        std::string s = suggestText(L.mnem, allMnemonics());
        err("unknown instruction '" + L.mnem + "'",
            s.empty() ? ("run 'isa' in the monitor to list the instructions; valid ones: " +
                         joinWords(allMnemonics(), 10))
                      : s);
        continue;
      }
      encode(oi, L);
    }
  }
};

std::string renderPlain(const std::string& srcName, const std::vector<AsmDiag>& diags) {
  std::string msg;
  for (size_t i = 0; i < diags.size() && i < 12; i++) {
    const AsmDiag& d = diags[i];
    msg += srcName;
    if (d.line > 0) {
      msg += ":" + std::to_string(d.line);
      if (d.col > 0) msg += ":" + std::to_string(d.col);
    }
    msg += ": error: " + d.message + "\n";
    if (d.line > 0 && !d.text.empty()) msg += "    " + d.text + "\n";
    if (!d.hint.empty()) msg += "    hint: " + d.hint + "\n";
  }
  if (diags.size() > 12)
    msg += "... and " + std::to_string(diags.size() - 12) + " more error(s)\n";
  return msg;
}

}  // namespace

bool assemble(const std::string& src, const std::string& srcName, Image* out,
              std::vector<AsmDiag>* diags, std::string* err) {
  Asm a;
  a.srcName = srcName;

  std::istringstream is(src);
  std::string raw;
  int no = 0;
  while (std::getline(is, raw)) {
    no++;
    if (!raw.empty() && raw.back() == '\r') raw.pop_back();
    a.lines.push_back(parseLine(raw, no));
  }

  a.pass = 1;
  a.run();
  std::vector<AsmDiag> pass1 = a.errors;

  // pass 2 runs even when pass 1 failed so that label / immediate problems are
  // reported in the same run; diagnostics already reported are not repeated
  a.pass = 2;
  a.out.clear();
  a.addr = KERNEL_BASE;
  a.base = 0;
  a.errors.clear();
  a.run();

  std::vector<AsmDiag> all = pass1;
  for (const auto& d : a.errors) {
    bool dup = false;
    for (const auto& e : pass1)
      if (e.line == d.line && e.message == d.message) dup = true;
    if (!dup) all.push_back(d);
  }
  std::stable_sort(all.begin(), all.end(), [](const AsmDiag& x, const AsmDiag& y) {
    if (x.line != y.line) return x.line < y.line;
    return x.col < y.col;
  });
  if (!all.empty()) {
    if (diags) *diags = all;
    if (err) *err = renderPlain(srcName, all);
    return false;
  }

  out->load = a.base;
  out->data = a.out;
  out->entry = a.base;
  if (!a.entryExpr.empty()) {
    int64_t v = 0;
    if (!a.evalExpr(a.entryExpr, &v)) {
      AsmDiag d;
      d.line = 0;
      d.message = "cannot evaluate .entry '" + a.entryExpr + "'";
      d.hint = a.symbolHint();
      std::vector<AsmDiag> v2{d};
      if (diags) *diags = v2;
      if (err) *err = renderPlain(srcName, v2);
      return false;
    }
    out->entry = (uint32_t)v;
  }
  return true;
}

bool assemble(const std::string& src, const std::string& srcName, Image* out,
              std::string* err) {
  std::vector<AsmDiag> diags;
  return assemble(src, srcName, out, &diags, err);
}

}  // namespace infact
