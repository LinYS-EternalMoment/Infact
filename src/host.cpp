// InFact VM - host services implementation
#include "host.h"
#include "infact.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <thread>

#ifdef _WIN32
#include <conio.h>
#include <io.h>
#include <windows.h>
#else
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace infact {

namespace {
#ifdef _WIN32
DWORD g_savedInMode = 0;
DWORD g_savedOutMode = 0;
bool g_modesSaved = false;
#else
termios g_savedTerm;
bool g_termSaved = false;
#endif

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

std::string commonPrefix(const std::vector<std::string>& v) {
  if (v.empty()) return std::string();
  std::string p = v[0];
  for (size_t i = 1; i < v.size(); i++) {
    size_t k = 0;
    while (k < p.size() && k < v[i].size() && p[k] == v[i][k]) k++;
    p.resize(k);
    if (p.empty()) break;
  }
  return p;
}

bool contains(const std::vector<std::string>& v, const std::string& s) {
  for (const auto& x : v)
    if (x == s) return true;
  return false;
}

size_t wordStartOf(const std::string& line, size_t pos) {
  size_t s = pos;
  while (s > 0 && !isspace((unsigned char)line[s - 1])) s--;
  return s;
}

std::string firstWordOf(const std::string& line) {
  size_t i = 0;
  while (i < line.size() && isspace((unsigned char)line[i])) i++;
  size_t j = i;
  while (j < line.size() && !isspace((unsigned char)line[j])) j++;
  return line.substr(i, j - i);
}

}  // namespace

// ------------------------------------------------------------------
// tab completion
// ------------------------------------------------------------------
Completer makeCompleter(Host* host, const CompletionSpec& spec) {
  return [host, spec](const std::string& line, size_t pos, size_t* start) {
    size_t s = wordStartOf(line, pos);
    if (start) *start = s;
    std::string word = line.substr(s, pos - s);

    bool first = true;
    for (size_t i = 0; i < s; i++)
      if (!isspace((unsigned char)line[i])) {
        first = false;
        break;
      }

    std::vector<std::string> pool;
    if (first) {
      pool = spec.commands;
    } else {
      std::string cmd = firstWordOf(line);
      // 1 based index of the argument the cursor is sitting on
      int argIdx = 0;
      {
        size_t i = 0;
        while (i < s) {
          while (i < s && isspace((unsigned char)line[i])) i++;
          if (i >= s) break;
          argIdx++;
          while (i < s && !isspace((unsigned char)line[i])) i++;
        }
      }
      std::string key = cmd + "#" + std::to_string(argIdx);
      auto inList = [&](const std::vector<std::string>& list) {
        return contains(list, key) || contains(list, cmd);
      };
      if (inList(spec.fileCmds)) {
        pool = host->listNames();
      } else if (inList(spec.hostFileCmds)) {
        pool = host->listHostEntries(word);
      } else {
        bool found = false;
        for (const auto& kv : spec.wordArgs)
          if (kv.first == key || kv.first == cmd) {
            pool = kv.second;
            found = true;
            break;
          }
        if (!found && !inList(spec.numCmds) && spec.filesForUnknown)
          pool = host->listNames();
      }
    }

    std::vector<std::string> out;
    for (const auto& c : pool)
      if (c.size() >= word.size() && c.compare(0, word.size(), word) == 0) out.push_back(c);
    return out;
  };
}

Host::Host() {
  for (int i = 0; i < 16; i++) {
    files[i] = nullptr;
    used[i] = false;
  }
  used[0] = used[1] = used[2] = true;  // console
  seed = 0x1234ABCDu;
  t0 = 0;
}

void Host::init(const std::string& argv0) {
  // locate the directory of the executable: the virtual disk lives next to it
#ifdef _WIN32
  char path[MAX_PATH];
  DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
  std::string p = (n > 0) ? std::string(path, n) : argv0;
#else
  std::string p = argv0;
#endif
  size_t slash = p.find_last_of("/\\");
  exeDir = (slash == std::string::npos) ? std::string(".") : p.substr(0, slash);
  fsRoot = exeDir + "/disk";
  {
    // tolerate the binary living in a bin/ subdirectory
    std::error_code ec;
    if (!std::filesystem::exists(fsRoot, ec)) {
      std::string alt = exeDir + "/../disk";
      if (std::filesystem::exists(alt, ec)) fsRoot = alt;
    }
  }

#ifdef _WIN32
  SetConsoleOutputCP(65001);
  HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  if (hOut != INVALID_HANDLE_VALUE && GetConsoleMode(hOut, &g_savedOutMode)) {
    DWORD mode = g_savedOutMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING;
    SetConsoleMode(hOut, mode);
    g_modesSaved = true;
  }
  HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
  if (hIn != INVALID_HANDLE_VALUE && GetConsoleMode(hIn, &g_savedInMode)) {
    DWORD mode = g_savedInMode & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT);
    SetConsoleMode(hIn, mode);
  }
  SetConsoleTitleA("ShowCool - InFact virtual machine");
  tty = _isatty(_fileno(stdin)) && _isatty(_fileno(stdout));
#else
  if (isatty(0) && isatty(1)) {
    tty = true;
    if (tcgetattr(0, &g_savedTerm) == 0) {
      termios raw = g_savedTerm;
      raw.c_lflag &= (tcflag_t)~(ICANON | ECHO);
      raw.c_cc[VMIN] = 1;
      raw.c_cc[VTIME] = 0;
      tcsetattr(0, TCSANOW, &raw);
      g_termSaved = true;
    }
  }
#endif

  t0 = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
           std::chrono::steady_clock::now().time_since_epoch())
           .count();
  seed ^= (uint32_t)t0;

  // colours: on for a terminal, off when redirected, overridable by the
  // environment (INFACT_COLOR=1 / 0, NO_COLOR)
  const char* ce = getenv("INFACT_COLOR");
  if (ce && *ce) {
    colorEnabled = !(ce[0] == '0' || ce[0] == 'n' || ce[0] == 'N' || ce[0] == 'f' || ce[0] == 'F');
  } else if (getenv("NO_COLOR")) {
    colorEnabled = false;
  } else {
    colorEnabled = tty;
  }
}

// ------------------------------------------------------------------
// console output
// ------------------------------------------------------------------
void Host::write(const char* s, size_t n) {
  // keep track of the cursor column so the line editor can redraw in place
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (inEsc) {
      if (isalpha((unsigned char)c) || c == '~') inEsc = false;
      continue;
    }
    if (c == 27) {
      inEsc = true;
    } else if (c == '\n' || c == '\r') {
      col = 0;
      lineText.clear();
    } else if (c == '\b') {
      if (col > 0) col--;
      if (!lineText.empty()) lineText.pop_back();
    } else if ((unsigned char)c >= 32) {
      col++;
      if (lineText.size() < 4096) lineText.push_back(c);
    }
  }
  outBuf.append(s, n);
  if (outBuf.size() > 8192) flush();
}

void Host::putc(char c) {
  write(&c, 1);
  if (c == '\n') flush();
}

void Host::flush() {
  if (!outBuf.empty()) {
    fwrite(outBuf.data(), 1, outBuf.size(), stdout);
    outBuf.clear();
  }
  fflush(stdout);
}

void Host::clear() {
  write("\033[2J\033[H");
  col = 0;
  lineText.clear();
  flush();
}

void Host::setColor(int c) {
  if (!colorEnabled) return;
  char buf[16];
  if (c < 0 || c > 15) {
    write("\033[0m");
    return;
  }
  int code = (c < 8) ? (30 + c) : (90 + (c - 8));
  snprintf(buf, sizeof buf, "\033[%dm", code);
  write(buf);
}

void Host::setBold(bool on) {
  if (!colorEnabled) return;
  write(on ? "\033[1m" : "\033[22m");
}

int Host::termWidth() const {
#ifdef _WIN32
  CONSOLE_SCREEN_BUFFER_INFO csbi;
  HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  if (hOut != INVALID_HANDLE_VALUE && GetConsoleScreenBufferInfo(hOut, &csbi)) {
    int w = csbi.srWindow.Right - csbi.srWindow.Left + 1;
    if (w > 20) return w;
  }
#else
  struct winsize ws;
  if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 20) return ws.ws_col;
#endif
  return 80;
}

void Host::putNumber(int32_t v, int base) {
  if (base < 2 || base > 16) base = 10;
  char tmp[40];
  int i = 0;
  bool neg = false;
  uint32_t u;
  if (base == 10 && v < 0) {
    neg = true;
    u = (uint32_t)(-(int64_t)v);
  } else {
    u = (uint32_t)v;
  }
  if (u == 0) tmp[i++] = '0';
  while (u) {
    int d = (int)(u % (uint32_t)base);
    tmp[i++] = (char)(d < 10 ? ('0' + d) : ('a' + d - 10));
    u /= (uint32_t)base;
  }
  if (neg) tmp[i++] = '-';
  std::string s;
  while (i) s.push_back(tmp[--i]);
  write(s);
}

uint32_t Host::millis() const {
  uint64_t now = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now().time_since_epoch())
                     .count();
  return (uint32_t)(now - t0);
}

void Host::sleep(uint32_t ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

uint32_t Host::rand() {
  seed ^= seed << 13;
  seed ^= seed >> 17;
  seed ^= seed << 5;
  return seed;
}

// ------------------------------------------------------------------
// keyboard
// ------------------------------------------------------------------
int Host::rawKey() {
  if (!pending.empty()) {
    int k = pending.back();
    pending.pop_back();
    return k;
  }
#ifdef _WIN32
  if (tty && _isatty(_fileno(stdin))) return _getch();
#endif
  int c = fgetc(stdin);
  return c == EOF ? KEY_EOF : c;
}

int Host::termGetKey() {
  int c = rawKey();
  if (!tty) {
    if (c == KEY_EOF) return KEY_EOF;
    if (c == '\n') return KEY_ENTER;
    if (c == 3) return KEY_INT;
    if (c == 9) return KEY_TAB;
    return c;
  }
#ifdef _WIN32
  if (c == 0 || c == 224) {
    int c2 = rawKey();
    switch (c2) {
      case 72: return KEY_UP;
      case 80: return KEY_DOWN;
      case 75: return KEY_LEFT;
      case 77: return KEY_RIGHT;
      case 71: return KEY_HOME;
      case 79: return KEY_END;
      case 83: return KEY_DEL;
      default: return KEY_NONE;
    }
  }
#else
  if (c == 27) {
    int c2 = rawKey();
    if (c2 != '[') return KEY_NONE;
    int c3 = rawKey();
    switch (c3) {
      case 'A': return KEY_UP;
      case 'B': return KEY_DOWN;
      case 'C': return KEY_RIGHT;
      case 'D': return KEY_LEFT;
      case 'H': return KEY_HOME;
      case 'F': return KEY_END;
      case '3': rawKey(); return KEY_DEL;
      default: return KEY_NONE;
    }
  }
#endif
  if (c == 3) return KEY_INT;
  if (c == 4) return KEY_EOFKEY;
  if (c == 9) return KEY_TAB;
  if (c == 12) return KEY_CLEAR;
  if (c == 21) return KEY_KILL;
  if (c == 8 || c == 127) return KEY_BS;
  if (c == 13 || c == 10) return KEY_ENTER;
  return c;
}

bool Host::pollInterrupt() {
  if (interrupted) return true;
  if (!tty) return false;
#ifdef _WIN32
  if (_kbhit()) {
    int c = rawKey();
    if (c == 3) {
      interrupted = true;
      write("^C\n");
      flush();
      return true;
    }
    if (c == 0 || c == 224) {
      int c2 = rawKey();
      pending.push_back(c2);
      pending.push_back(c);
    } else {
      pending.push_back(c);
    }
  }
#endif
  return false;
}

int Host::getc() {
  flush();
  int k = termGetKey();
  if (k == KEY_INT) {
    interrupted = true;
    write("^C\n");
    flush();
    return -1;
  }
  if (k == KEY_EOF || k == KEY_EOFKEY) {
    eof = true;
    return -1;
  }
  if (k == KEY_ENTER) return '\n';
  if (k == KEY_BS) return 8;
  if (k < 0 || k > 255) return 0;
  return k;
}

// ------------------------------------------------------------------
// line editor (shared by the monitor and the guest shell)
// ------------------------------------------------------------------
std::string Host::lineEdit(const std::string& prompt, bool echo,
                           std::vector<std::string>* hist, bool* intr,
                           const Completer* comp) {
  if (intr) *intr = false;
  flush();

  if (!tty) {  // scripted input: plain read, no editing
    if (echo && !prompt.empty()) write(prompt);
    flush();
    std::string line;
    int c;
    while ((c = fgetc(stdin)) != EOF && c != '\n') line.push_back((char)c);
    if (c == EOF && line.empty()) {
      eof = true;
      if (echo) write("\n");
      flush();
    }
    return line;
  }

  std::string buf, saved;
  size_t cur = 0;
  size_t hidx = hist ? hist->size() : 0;
  int startCol = 0;
  // text that is already on the screen line (the guest prints its own prompt)
  std::string prefixText = lineText;

  auto redraw = [&]() {
    std::string s = "\r";
    if (startCol > 0) s += "\033[" + std::to_string(startCol) + "C";
    s += buf;
    s += "\033[K";
    if (cur < buf.size()) s += "\033[" + std::to_string(buf.size() - cur) + "D";
    write(s);
    flush();
  };
  auto redrawPrompt = [&]() {
    // used after the screen line was cleared or a candidate list was printed:
    // the text that was already on the line (the guest prompt) must come back
    if (!prefixText.empty()) write(prefixText);
    if (echo && !prompt.empty()) write(prompt);
    startCol = col;
  };
  if (echo && !prompt.empty()) write(prompt);
  startCol = col;  // the input starts right after whatever is already on screen
  flush();
  redraw();

  while (true) {
    int k = termGetKey();
    if (k == KEY_INT) {
      if (intr) *intr = true;
      write("^C\n");
      flush();
      return std::string();
    }
    if (k == KEY_ENTER) {
      write("\n");
      flush();
      return buf;
    }
    if (k == KEY_EOF || k == KEY_EOFKEY) {
      if (buf.empty()) {
        eof = true;
        write("\n");
        flush();
        return std::string();
      }
      continue;
    }
    if (k == KEY_NONE) continue;
    if (k == KEY_BS) {
      if (cur > 0) {
        buf.erase(cur - 1, 1);
        cur--;
        redraw();
      }
      continue;
    }
    if (k == KEY_DEL) {
      if (cur < buf.size()) {
        buf.erase(cur, 1);
        redraw();
      }
      continue;
    }
    if (k == KEY_LEFT) {
      if (cur > 0) {
        cur--;
        redraw();
      }
      continue;
    }
    if (k == KEY_RIGHT) {
      if (cur < buf.size()) {
        cur++;
        redraw();
      }
      continue;
    }
    if (k == KEY_HOME) {
      cur = 0;
      redraw();
      continue;
    }
    if (k == KEY_END) {
      cur = buf.size();
      redraw();
      continue;
    }
    if (k == KEY_KILL) {
      buf.clear();
      cur = 0;
      redraw();
      continue;
    }
    if (k == KEY_CLEAR) {
      clear();
      redrawPrompt();
      redraw();
      continue;
    }
    if (k == KEY_TAB) {
      if (!comp) continue;
      size_t start = 0;
      std::vector<std::string> m = (*comp)(buf, cur, &start);
      if (m.empty()) {
        write("\a");  // nothing matches
        flush();
        continue;
      }
      std::string word = buf.substr(start, cur - start);
      std::string cp = commonPrefix(m);
      if (m.size() == 1 || cp.size() > word.size()) {
        const std::string& rep = (m.size() == 1) ? m[0] : cp;
        buf.replace(start, cur - start, rep);
        cur = start + rep.size();
        if (m.size() == 1 && !rep.empty() && rep.back() != '/' && rep.back() != '\\') {
          buf.insert(buf.begin() + (std::ptrdiff_t)cur, ' ');
          cur++;
        }
        redraw();
        continue;
      }
      // ambiguous: show every candidate, then redraw the prompt and the line
      write("\n");
      size_t maxw = 0;
      for (const auto& s : m) maxw = std::max(maxw, s.size());
      size_t colw = maxw + 2;
      size_t cols = std::max<size_t>(1, (size_t)termWidth() / colw);
      std::string out;
      for (size_t i = 0; i < m.size(); i++) {
        out += m[i];
        if ((i + 1) % cols == 0 || i + 1 == m.size())
          out += "\n";
        else
          out += std::string(colw - m[i].size(), ' ');
      }
      write(out);
      redrawPrompt();
      redraw();
      continue;
    }
    if (k == KEY_UP && hist && !hist->empty()) {
      if (hidx == hist->size()) saved = buf;
      if (hidx > 0) {
        hidx--;
        buf = (*hist)[hidx];
        cur = buf.size();
        redraw();
      }
      continue;
    }
    if (k == KEY_DOWN && hist && !hist->empty()) {
      if (hidx + 1 < hist->size()) {
        hidx++;
        buf = (*hist)[hidx];
      } else {
        hidx = hist->size();
        buf = saved;
      }
      cur = buf.size();
      redraw();
      continue;
    }
    if (k >= 32 && k < 256) {
      buf.insert(buf.begin() + (std::ptrdiff_t)cur, (char)k);
      cur++;
      redraw();
      continue;
    }
  }
}

int Host::gets(char* buf, int max) {
  bool intr = false;
  const Completer* c = guestCompleterReady ? &guestCompleter : nullptr;
  std::string line = lineEdit("", true, &guestHist, &intr, c);
  if (intr) {
    interrupted = true;
    return -1;
  }
  if (eof) return 0;
  if (!line.empty() && (guestHist.empty() || guestHist.back() != line))
    guestHist.push_back(line);
  if (max <= 0) return 0;
  int n = (int)std::min<size_t>(line.size(), (size_t)(max - 1));
  memcpy(buf, line.data(), (size_t)n);
  buf[n] = 0;
  return n;
}

// ------------------------------------------------------------------
// virtual filesystem
// ------------------------------------------------------------------
bool Host::resolveEx(const std::string& rel, std::string* full, std::string* why) const {
  if (full) full->clear();
  if (why) why->clear();
  if (rel.empty()) {
    if (why) *why = "empty file name";
    return false;
  }
  if (rel[0] == '/' || rel[0] == '\\') {
    if (why) *why = "absolute paths are not allowed on the virtual disk";
    return false;
  }
  for (char c : rel)
    if (c == ':' || (unsigned char)c < 32) {
      if (why) *why = "illegal character in the file name";
      return false;
    }

  size_t i = 0;
  while (i <= rel.size()) {
    size_t j = rel.find_first_of("/\\", i);
    std::string comp =
        rel.substr(i, j == std::string::npos ? std::string::npos : j - i);
    if (comp == "..") {
      if (why) *why = "path escapes the virtual disk ('..' is not allowed)";
      return false;
    }
    if (j == std::string::npos) break;
    i = j + 1;
  }

  std::string f = fsRoot;
  if (!f.empty() && f.back() != '/' && f.back() != '\\') f += '/';
  f += rel;
  for (auto& c : f)
    if (c == '\\') c = '/';
  if (full) *full = f;
  return true;
}

std::string Host::resolve(const std::string& rel, bool* ok) const {
  std::string full;
  bool r = resolveEx(rel, &full, nullptr);
  if (ok) *ok = r;
  return r ? full : std::string();
}

std::string Host::fileProblem(const std::string& rel) const {
  std::string full, why;
  if (!resolveEx(rel, &full, &why)) return why;
  std::error_code ec;
  if (!std::filesystem::exists(full, ec)) return "no such file";
  if (std::filesystem::is_directory(full, ec)) return "'" + rel + "' is a directory, not a file";
  if (!std::filesystem::is_regular_file(full, ec)) return "not a regular file";
  return std::string();
}

int Host::open(const std::string& path, int mode) {
  bool ok = false;
  std::string full = resolve(path, &ok);
  if (!ok) return -1;
  const char* m = (mode == 0) ? "rb" : (mode == 1 ? "wb" : "ab");
  for (int i = 3; i < 16; i++) {
    if (!used[i]) {
      FILE* f = fopen(full.c_str(), m);
      if (!f) return -1;
      files[i] = f;
      used[i] = true;
      return i;
    }
  }
  return -1;
}

int Host::read(int fd, uint8_t* buf, int n) {
  if (fd < 0 || fd >= 16) return -1;
  if (fd == 0) {  // console
    bool intr = false;
    const Completer* c = guestCompleterReady ? &guestCompleter : nullptr;
    std::string line = lineEdit("", true, &guestHist, &intr, c);
    if (intr) {
      interrupted = true;
      return -1;
    }
    if (eof) return 0;
    if (!line.empty() && (guestHist.empty() || guestHist.back() != line))
      guestHist.push_back(line);
    int k = (int)std::min<size_t>(line.size(), (size_t)n);
    memcpy(buf, line.data(), (size_t)k);
    return k;
  }
  if (fd == 1 || fd == 2) return -1;
  if (!used[fd] || !files[fd]) return -1;
  return (int)fread(buf, 1, (size_t)n, files[fd]);
}

int Host::write(int fd, const uint8_t* buf, int n) {
  if (fd == 1 || fd == 2) {
    write((const char*)buf, (size_t)n);
    return n;
  }
  if (fd < 3 || fd >= 16 || !used[fd] || !files[fd]) return -1;
  return (int)fwrite(buf, 1, (size_t)n, files[fd]);
}

int Host::close(int fd) {
  if (fd < 3 || fd >= 16 || !used[fd]) return -1;
  if (files[fd]) fclose(files[fd]);
  files[fd] = nullptr;
  used[fd] = false;
  return 0;
}

long long Host::size(const std::string& path) {
  bool ok = false;
  std::string full = resolve(path, &ok);
  if (!ok) return -1;
  std::error_code ec;
  auto sz = std::filesystem::file_size(full, ec);
  if (ec) return -1;
  return (long long)sz;
}

std::vector<std::string> Host::listNames() {
  std::vector<std::string> names;
  std::error_code ec;
  std::filesystem::directory_iterator it(fsRoot, ec), end;
  if (ec) return names;
  for (; it != end; it.increment(ec)) {
    if (ec) break;
    std::error_code ec2;
    if (it->is_regular_file(ec2)) names.push_back(it->path().filename().string());
  }
  std::sort(names.begin(), names.end());
  return names;
}

int Host::list(int index, char* buf, int max) {
  std::vector<std::string> names = listNames();
  if (index < 0 || index >= (int)names.size()) {
    if (max > 0) buf[0] = 0;
    return 0;
  }
  const std::string& n = names[(size_t)index];
  int k = (int)std::min<size_t>(n.size(), (size_t)(max - 1));
  memcpy(buf, n.data(), (size_t)k);
  buf[k] = 0;
  return 1;
}

int Host::remove(const std::string& path) {
  bool ok = false;
  std::string full = resolve(path, &ok);
  if (!ok) return -1;
  std::error_code ec;
  return std::filesystem::remove(full, ec) ? 0 : -1;
}

int Host::exists(const std::string& path) {
  bool ok = false;
  std::string full = resolve(path, &ok);
  if (!ok) return 0;
  std::error_code ec;
  return std::filesystem::exists(full, ec) ? 1 : 0;
}

bool Host::readFile(const std::string& path, std::vector<uint8_t>* out, std::string* err) {
  std::string full, why;
  if (!resolveEx(path, &full, &why)) {
    if (err) *err = why;
    return false;
  }
  std::string prob = fileProblem(path);
  if (!prob.empty()) {
    if (err) *err = prob;
    return false;
  }
  FILE* f = fopen(full.c_str(), "rb");
  if (!f) {
    if (err) *err = "cannot open '" + path + "' (permission denied?)";
    return false;
  }
  out->clear();
  uint8_t buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) out->insert(out->end(), buf, buf + n);
  fclose(f);
  return true;
}

bool Host::writeFile(const std::string& path, const uint8_t* data, size_t n, std::string* err) {
  std::string full, why;
  if (!resolveEx(path, &full, &why)) {
    if (err) *err = why;
    return false;
  }
  FILE* f = fopen(full.c_str(), "wb");
  if (!f) {
    if (err) *err = "cannot create '" + path + "' inside " + fsRoot;
    return false;
  }
  bool ok = (n == 0) || fwrite(data, 1, n, f) == n;
  fclose(f);
  if (!ok && err) *err = "short write on '" + path + "'";
  return ok;
}

std::vector<std::string> Host::listHostEntries(const std::string& prefix) const {
  std::vector<std::string> out;
  std::string dirPart, namePart;
  size_t slash = prefix.find_last_of("/\\");
  if (slash == std::string::npos) {
    namePart = prefix;
  } else {
    dirPart = prefix.substr(0, slash + 1);
    namePart = prefix.substr(slash + 1);
  }
  std::string dir = dirPart.empty() ? std::string(".") : dirPart;
  std::error_code ec;
  std::filesystem::directory_iterator it(dir, ec), end;
  if (ec) return out;
  for (; it != end; it.increment(ec)) {
    if (ec) break;
    std::string name = it->path().filename().string();
    if (name.size() < namePart.size() || name.compare(0, namePart.size(), namePart) != 0) continue;
    std::error_code ec2;
    bool isDir = it->is_directory(ec2);
    out.push_back(dirPart + name + (isDir ? "/" : ""));
  }
  std::sort(out.begin(), out.end());
  return out;
}

int Host::hist(int index, char* buf, int max) {
  if (max <= 0) return 0;
  if (index < 0 || index >= (int)guestHist.size()) {
    buf[0] = 0;
    return 0;
  }
  const std::string& s = guestHist[(size_t)index];
  int k = (int)std::min<size_t>(s.size(), (size_t)(max - 1));
  memcpy(buf, s.data(), (size_t)k);
  buf[k] = 0;
  return 1;
}

std::string Host::dateText() const {
  std::time_t t = std::time(nullptr);
  std::tm tmv{};
#ifdef _WIN32
  localtime_s(&tmv, &t);
#else
  localtime_r(&t, &tmv);
#endif
  char b[64];
  if (!std::strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tmv)) return std::string();
  return std::string(b);
}

// ------------------------------------------------------------------
// diagnostics
// ------------------------------------------------------------------
std::vector<std::string> Host::suggest(const std::string& word,
                                       const std::vector<std::string>& words,
                                       size_t max) const {
  struct Cand {
    int d;
    std::string w;
  };
  std::vector<Cand> cands;
  std::string lw = lowerStr(word);
  if (lw.size() < 2) return std::vector<std::string>();  // too short to guess
  int limit = (lw.size() >= 4) ? 2 : 1;
  for (const auto& w : words) {
    std::string l2 = lowerStr(w);
    int d = levenshtein(lw, l2);
    if (d <= limit) {
      cands.push_back({d, w});
    } else if (!lw.empty() && l2.size() > lw.size() &&
               l2.compare(0, lw.size(), lw) == 0) {
      cands.push_back({limit + 1, w});  // prefix match, ranked last
    }
  }
  std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
    if (a.d != b.d) return a.d < b.d;
    return a.w < b.w;
  });
  std::vector<std::string> out;
  for (size_t i = 0; i < cands.size() && out.size() < max; i++) {
    bool dup = false;
    for (const auto& x : out)
      if (x == cands[i].w) dup = true;
    if (!dup) out.push_back(cands[i].w);
  }
  return out;
}

void Host::setGuestCommands(const std::string& list) {
  guestCmds.clear();
  guestFileCmds.clear();
  std::string cur;
  auto pushOne = [&]() {
    if (cur.empty()) return;
    bool file = cur.back() == '*';
    if (file) cur.pop_back();
    if (!cur.empty()) {
      // "name#2" style entries only describe an argument, never a command
      bool argOnly = cur.find('#') != std::string::npos;
      if (!argOnly) guestCmds.push_back(cur);
      if (file) guestFileCmds.push_back(cur);
    }
    cur.clear();
  };
  for (char c : list) {
    if (c == '\n' || c == '\r' || c == ' ' || c == '\t' || c == ',')
      pushOne();
    else
      cur.push_back(c);
  }
  pushOne();

  CompletionSpec spec;
  spec.commands = guestCmds;
  spec.fileCmds = guestFileCmds;
  spec.filesForUnknown = false;
  guestSpec = spec;
  guestCompleter = makeCompleter(this, guestSpec);
  guestCompleterReady = true;
}

void Host::diag(int kind, const std::string& subject, const std::string& detail) {
  auto head = [&](const char* word, int color) {
    setColor(color);
    setBold(true);
    write(word);
    setBold(false);
    write(" ");
    setColor(15);
  };
  auto hint = [&](const std::string& s) {
    setColor(14);
    write("hint:  ");
    setColor(7);
    write(s + "\n");
  };
  auto usage = [&](const std::string& s) {
    if (s.empty()) return;
    setColor(11);
    write("usage: ");
    setColor(15);
    write(s + "\n");
  };

  switch (kind) {
    case DIAG_UNKNOWN_CMD: {
      head("error:", 12);
      write("unknown command '" + subject + "'\n");
      setColor(-1);
      std::vector<std::string> s = suggest(subject, guestCmds);
      if (!s.empty()) {
        setColor(11);
        write("       did you mean ");
        for (size_t i = 0; i < s.size(); i++) {
          if (i) write(i + 1 == s.size() ? " or " : ", ");
          write("'" + s[i] + "'");
        }
        write("?\n");
      }
      hint("type 'help' to see the " + std::to_string(guestCmds.size()) +
           " available commands");
      break;
    }
    case DIAG_MISSING_ARG: {
      head("error:", 12);
      write("'" + subject + "' needs more arguments\n");
      setColor(-1);
      usage(detail);
      break;
    }
    case DIAG_FILE: {
      head("error:", 12);
      write("cannot access '" + subject + "'");
      std::string prob = fileProblem(subject);
      if (prob.empty()) prob = detail.empty() ? "unknown error" : detail;
      setColor(7);
      write(": " + prob + "\n");
      setColor(-1);
      if (!detail.empty() && detail != prob) {
        setColor(7);
        write("       while " + detail + "\n");
      }
      hint("files live in " + fsRoot + " - try 'ls' to see them");
      break;
    }
    case DIAG_BADNUM: {
      head("error:", 12);
      write("'" + subject + "' is not a number\n");
      setColor(-1);
      if (!detail.empty()) {
        setColor(7);
        write("       " + detail + "\n");
      }
      hint("write decimal (42, 1024) or hexadecimal (0x2A, 0x400)");
      break;
    }
    case DIAG_EXEC: {
      head("error:", 12);
      write("cannot run '" + subject + "'\n");
      setColor(-1);
      std::string prob = lastError;
      lastError.clear();
      if (prob.empty()) prob = fileProblem(subject);
      if (!prob.empty()) {
        setColor(7);
        write("       " + prob + "\n");
      } else {
        setColor(7);
        write("       not a loadable InFact image\n");
      }
      hint("assemble a program with 'asm prog.inf prog.bin', then 'exec prog.bin'");
      break;
    }
    case DIAG_USAGE: {
      head("error:", 12);
      write(subject + "\n");
      setColor(-1);
      usage(detail);
      break;
    }
    case DIAG_PANIC: {
      setColor(12);
      setBold(true);
      write("!! kernel panic\n");
      setBold(false);
      setColor(15);
      write("   exception " + subject + "\n");
      if (!detail.empty()) {
        setColor(7);
        write("   " + detail + "\n");
      }
      setColor(-1);
      hint("the faulting program was stopped; the shell is still alive");
      break;
    }
    case DIAG_NOTE:
    default: {
      setColor(10);
      write("note:  ");
      setColor(7);
      write(subject + "\n");
      setColor(-1);
      break;
    }
  }
  setColor(-1);
  flush();
}

void Host::shutdown() {
  flush();
#ifdef _WIN32
  if (g_modesSaved) {
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    if (hIn != INVALID_HANDLE_VALUE) SetConsoleMode(hIn, g_savedInMode);
  }
#else
  if (g_termSaved) tcsetattr(0, TCSANOW, &g_savedTerm);
#endif
}

}  // namespace infact
