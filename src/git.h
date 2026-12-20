// Runs git and reads what it prints.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>
#include <vector>
using namespace std;

[[noreturn]] inline void stop(const string& message) {
  fflush(stdout);
  fprintf(stderr, "%s\n", message.c_str());
  _exit(1);
}

// Runs git, gives it `input` to read, and calls onLine(line) for every line it prints.
// Returns whether git succeeded.
template <class OnLine>
bool git(const string& arguments, const string& input, OnLine onLine) {
  FILE* in = tmpfile();
  if (!in || fwrite(input.data(), 1, input.size(), in) != input.size() || fflush(in))
    stop("Can't write a temporary file. Is the disk full?");
  rewind(in);
  FILE* out = popen(("git -c core.quotePath=false " + arguments + " < /dev/fd/" + to_string(fileno(in))).c_str(), "r");
  if (!out) stop("Can't run git.");

  string line;
  char* buffer = nullptr;
  size_t capacity = 0;
  for (ssize_t length; (length = getline(&buffer, &capacity, out)) > 0;) {
    if (buffer[length - 1] == '\n') length--;
    line.assign(buffer, length);
    onLine(line);
  }
  free(buffer);
  fclose(in);
  return pclose(out) == 0;
}

inline vector<string> gitLines(const string& arguments, bool* succeeded = nullptr) {
  vector<string> lines;
  bool result = git(arguments, "", [&](const string& line) { lines.push_back(line); });
  if (succeeded) *succeeded = result;
  return lines;
}

// Reads what these commits changed in text files. For every file it calls onFile(commit, path), where commit is the
// position in `commits`, and then onLine(sign, text) for every line that was added ('+') or removed ('-').
template <class OnFile, class OnLine>
void readChanges(const vector<string>& commits, OnFile onFile, OnLine onLine) {
  string input;
  for (auto& commit : commits) input += commit + "\n";

  size_t seen = 0;
  long removed = 0, added = 0;  // how many lines of each kind are still to come
  string oldPath;
  auto path = [](const string& line) {  // "+++ b/src/main.c" -> "src/main.c"
    string name = line.substr(4);
    if (name.back() == '\t') name.pop_back();
    if (name == "/dev/null") return string();
    return name[0] == '"' ? '"' + name.substr(3) : name.substr(2);
  };
  // --bare: older versions of git would otherwise use the project's .gitattributes, which can hide changes.
  bool succeeded = git(
      "--bare diff-tree --stdin --root --always -r -p -U0 -M -l1000", input, [&](const string& line) {
        if (removed && line[0] == '-') {
          removed--;
          onLine('-', line.substr(1));
        } else if (added && line[0] == '+') {
          added--;
          onLine('+', line.substr(1));
        } else if (line.starts_with("--- ")) {
          oldPath = path(line);
        } else if (line.starts_with("+++ ")) {
          string newPath = path(line);
          onFile(seen - 1, newPath.empty() ? oldPath : newPath);
        } else if (line.starts_with("@@ ")) {  // "@@ -10,2 +10 @@": 2 lines removed, 1 added
          const char* at = line.c_str() + 4;
          auto count = [&] {
            char* end;
            strtol(at, &end, 10);
            long lines = *end == ',' ? strtol(end + 1, &end, 10) : 1;
            at = end + 2;
            return lines;
          };
          removed = count();
          added = count();
        } else if (seen < commits.size() && line == commits[seen]) {
          seen++;
        }
      });
  if (!succeeded || seen != commits.size() || removed || added) stop("git couldn't show the changes of some commits.");
}
