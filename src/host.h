// InFact VM - host services (console, virtual filesystem, clock)
#pragma once
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace infact {

// key codes returned by the line editor
enum {
  KEY_NONE = -1,
  KEY_EOF = -2,
  KEY_UP = 0x1001,
  KEY_DOWN,
  KEY_LEFT,
  KEY_RIGHT,
  KEY_HOME,
  KEY_END,
  KEY_DEL,
  KEY_BS,
  KEY_ENTER,
  KEY_TAB,
  KEY_INT,    // ctrl-c
  KEY_EOFKEY, // ctrl-d
  KEY_CLEAR,  // ctrl-l
  KEY_KILL    // ctrl-u
};

class Host;

// ------------------------------------------------------------------
// tab completion
// ------------------------------------------------------------------
// describes what the arguments of each command should be completed with
struct CompletionSpec {
  std::vector<std::string> commands;      // candidates for the first word
  std::vector<std::string> fileCmds;      // arguments are file names on the virtual disk
  std::vector<std::string> hostFileCmds;  // arguments are host paths (asm, fs, source, ...)
  std::vector<std::pair<std::string, std::vector<std::string>>> wordArgs;  // fixed word lists
  std::vector<std::string> numCmds;       // arguments are numbers: nothing to complete
  bool filesForUnknown = true;            // unknown command -> complete file names
};

// given the whole input line and the cursor position, returns every candidate
// for the word under the cursor; *start receives the offset where that word begins
using Completer =
    std::function<std::vector<std::string>(const std::string& line, size_t pos, size_t* start)>;

Completer makeCompleter(Host* host, const CompletionSpec& spec);

class Host {
 public:
  Host();

  void init(const std::string& argv0);
  void shutdown();

  std::string exeDir;

  // ---- console ----
  void write(const char* s, size_t n);
  void write(const std::string& s) { write(s.data(), s.size()); }
  void putc(char c);
  void flush();
  void clear();
  void setColor(int c);      // 0..15, -1 = reset
  void setBold(bool on);
  void putNumber(int32_t v, int base);
  int getc();
  int gets(char* buf, int max);
  uint32_t millis() const;
  void sleep(uint32_t ms);
  uint32_t rand();
  bool pollInterrupt();  // true when ctrl-c was pressed
  int termWidth() const;

  // interactive line editor used by the monitor and by SYS_GETS.
  // comp (optional) enables tab completion.
  std::string lineEdit(const std::string& prompt, bool echo,
                       std::vector<std::string>* hist, bool* intr,
                       const Completer* comp = nullptr);

  // ---- diagnostics ----
  // formatted, coloured error / hint output. kind is one of DIAG_* (infact.h)
  void diag(int kind, const std::string& subject, const std::string& detail);
  // "did you mean" helper: closest candidates from a word list
  std::vector<std::string> suggest(const std::string& word,
                                   const std::vector<std::string>& words, size_t max = 3) const;

  // ---- guest shell command registry (filled by SYS_CMDS) ----
  void setGuestCommands(const std::string& list);
  std::vector<std::string> guestCmds;
  std::vector<std::string> guestFileCmds;
  CompletionSpec guestSpec;
  Completer guestCompleter;
  bool guestCompleterReady = false;

  // ---- virtual filesystem (rooted at fsRoot) ----
  std::string fsRoot;
  std::string resolve(const std::string& rel, bool* ok) const;
  // like resolve() but explains why a path was rejected
  bool resolveEx(const std::string& rel, std::string* full, std::string* why) const;
  // "" when the path names a readable regular file, otherwise the reason
  std::string fileProblem(const std::string& rel) const;
  int open(const std::string& path, int mode);  // 0 read, 1 write, 2 append
  int read(int fd, uint8_t* buf, int n);
  int write(int fd, const uint8_t* buf, int n);
  int close(int fd);
  long long size(const std::string& path);
  int list(int index, char* buf, int max);
  int hist(int index, char* buf, int max);
  int remove(const std::string& path);
  int exists(const std::string& path);
  bool readFile(const std::string& path, std::vector<uint8_t>* out, std::string* err);
  bool writeFile(const std::string& path, const uint8_t* data, size_t n, std::string* err);
  std::vector<std::string> listNames();
  // host side path completion (for asm / fs / source): returns full candidates
  std::vector<std::string> listHostEntries(const std::string& prefix) const;

  std::string dateText() const;

  // reason of the last failed SYS_EXEC (consumed by DIAG_EXEC)
  std::string lastError;

  bool tty = false;
  bool colorEnabled = true;
  bool interrupted = false;
  bool eof = false;
  std::vector<std::string> monHist;
  std::vector<std::string> guestHist;

 private:
  int rawKey();
  int termGetKey();

  std::string outBuf;
  std::vector<int> pending;
  int col = 0;       // cursor column of the console output
  std::string lineText;  // printable text of the current output line (the prompt)
  bool inEsc = false; // inside an ANSI escape sequence
  FILE* files[16];
  bool used[16];
  uint32_t seed;
  uint64_t t0;
};

}  // namespace infact
