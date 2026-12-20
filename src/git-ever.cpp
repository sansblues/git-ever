// git ever: lists every commit that added or removed a piece of text.
#include "search.h"
#include <fnmatch.h>

static const char* const HELP = R"(git ever "text"    list every commit that added or removed this exact text

Options:
  --lines        also show the files and the exact lines
  --path PATH    only this file or folder; wildcards work: "*.py"
  -i             ignore upper and lower case
  --limit N      show N commits (normally 10)
  --oldest       show the oldest first

Put -- before text that starts with two dashes: git ever -- "--verbose"

Not searched: binary files, stashes, uncommitted changes, changes made only in
a merge commit, and commits that are no longer on any branch or tag.
)";

[[noreturn]] static void showHelp() {
  fputs(HELP, stdout);
  exit(0);
}

struct Options {
  string text, path;
  bool lines = false, ignoreCase = false, oldest = false;
  size_t limit = 10;
};

static Options readOptions(int count, char** values) {
  Options options;
  vector<string> texts;
  bool onlyText = false;
  for (int i = 1; i < count; i++) {
    string option = values[i];
    auto next = [&] {
      if (++i == count) stop(option + " needs a value.");
      return string(values[i]);
    };
    bool isOption = option.starts_with("--") || option == "-i" || option == "-h";
    if (onlyText || !isOption) texts.push_back(option);
    else if (option == "--") onlyText = true;
    else if (option == "--lines") options.lines = true;
    else if (option == "--path") options.path = next();
    else if (option == "-i") options.ignoreCase = true;
    else if (option == "--limit") options.limit = max(0l, atol(next().c_str()));
    else if (option == "--oldest") options.oldest = true;
    else if (option == "-h" || option == "--help") showHelp();
    else stop("Unknown option " + option + ". See: git ever -h");
  }
  if (texts.empty()) showHelp();
  if (options.limit == 0) stop("--limit needs a number, for example: --limit 100");
  if (texts.size() > 1) stop("Give one piece of text. Put it in quotes if it contains spaces.");
  options.text = texts[0];
  if (options.text.empty() || options.text.find('\n') != string::npos)
    stop("Give one line of text to search for. For longer code, use its most distinctive line.");
  return options;
}

// Turns a path as typed, seen from the current folder, into one seen from the top of the project.
static string fromTop(const string& typed) {
  vector<string> prefix = gitLines("rev-parse --show-prefix 2>/dev/null"), parts;
  istringstream path((prefix.empty() ? "" : prefix[0]) + typed);
  for (string part; getline(path, part, '/');) {
    if (part == ".." && parts.empty()) stop("That path is outside this project.");
    if (part == "..") parts.pop_back();
    else if (!part.empty() && part != ".") parts.push_back(part);
  }
  string result;
  for (auto& part : parts) result += (result.empty() ? "" : "/") + part;
  return result;
}

// Makes text safe to print: control characters could change colors or move the cursor.
static string printable(const string& text) {
  string result;
  for (size_t i = 0; i < text.size(); i++) {
    unsigned char c = text[i], next = i + 1 < text.size() ? text[i + 1] : 0;
    if (c == '\t') result += "    ";
    else if (c < 32 || c == 127) result += '?';
    else if (c == 0xC2 && next < 0xA0) result += '?', i++;  // the control characters U+0080 to U+009F
    else result += text[i];
  }
  return result;
}

static string paint(const char* color, const string& text) {
  static const bool colors = isatty(1) && !getenv("NO_COLOR");
  return colors ? string("\033[") + color + "m" + text + "\033[0m" : text;
}

static string withCommas(size_t number) {
  string text = to_string(number);
  for (int i = int(text.size()) - 3; i > 0; i -= 3) text.insert(i, ",");
  return text;
}

struct Row { string id, date, author, title; };

static vector<Row> readRows(const vector<string>& commits) {
  string input;
  for (auto& commit : commits) input += commit + "\n";
  vector<Row> rows;
  git("log --no-walk=unsorted --stdin --no-show-signature --no-color --encoding=UTF-8 --date=short-local "
      "--format=%h%x1f%cd%x1f%an%x1f%s", input, [&](const string& line) {
    Row row;
    istringstream fields(line);
    for (string* field : {&row.id, &row.date, &row.author, &row.title}) getline(fields, *field, '\x1f');
    row.author = printable(row.author);
    row.title = printable(row.title);
    rows.push_back(row);
  });
  if (rows.size() != commits.size()) stop("git couldn't show the commits.");
  return rows;
}

// The part of a long line around the text.
static string shorten(const string& line, size_t at, size_t length) {
  size_t start = at > 100 ? at - 60 : 0, end = min(line.size(), max(start + 240, at + length + 40));
  while (start > 0 && start < at && (line[start] & 0xC0) == 0x80) start++;  // don't cut a character in half
  while (end < line.size() && (line[end] & 0xC0) == 0x80) end++;
  return (start ? "…" : "") + line.substr(start, end - start) + (end < line.size() ? "…" : "");
}

// For every commit, the files and lines to show below it.
static vector<string> readLines(const vector<string>& commits, const Options& options,
                                const function<bool(const string&)>& wanted) {
  vector<string> result(commits.size());
  string text = options.ignoreCase ? lower(options.text) : options.text, path, lines;
  size_t commit = 0;
  long change = 0;
  auto finishFile = [&] {
    if (change && wanted(path)) result[commit] += "  " + printable(path) + "\n" + lines;
    lines.clear();
    change = 0;
  };
  readChanges(
      commits,
      [&](size_t newCommit, const string& newPath) {
        finishFile();
        commit = newCommit;
        path = newPath;
      },
      [&](char sign, const string& line) {
        string searched = options.ignoreCase ? lower(line) : line;
        size_t at = searched.find(text);
        if (at == string::npos) return;
        change += (sign == '+' ? 1 : -1) * countText(searched, text);
        size_t indent = line.find_first_not_of(" \t");
        indent = min(indent, at);
        string shown = printable(shorten(line.substr(indent), at - indent, text.size()));
        lines += "    " + paint(sign == '+' ? "32" : "31", string(1, sign) + " " + shown) + "\n";
      });
  finishFile();
  return result;
}

static size_t letters(const string& text) {
  return count_if(text.begin(), text.end(), [](char c) { return (c & 0xC0) != 0x80; });
}

int main(int count, char** values) {
  Options options = readOptions(count, values);
  string path = options.path.empty() ? "" : fromTop(options.path);
  auto wanted = [&](const string& file) {
    return path.empty() || file == path || file.starts_with(path + "/") || !fnmatch(path.c_str(), file.c_str(), 0);
  };

  Index index = openIndex();
  vector<Match> matches = search(index, options.text, options.ignoreCase, wanted);
  if (matches.empty()) {
    string where = path.empty() ? "" : " under " + path;
    puts(("No commit added or removed this text" + where + "." +
          (options.ignoreCase ? "" : " To ignore upper and lower case, add -i")).c_str());
    return 0;
  }

  size_t total = matches.size();
  if (options.oldest) reverse(matches.begin(), matches.end());
  matches.resize(min(total, options.limit));
  vector<string> commits, lines;
  for (auto& match : matches) commits.push_back(index.commits[match.commit].name());
  vector<Row> rows = readRows(commits);
  if (options.lines) lines = readLines(commits, options, wanted);

  size_t idWidth = 0, authorWidth = 0;
  for (auto& row : rows) {
    idWidth = max(idWidth, row.id.size());
    authorWidth = max(authorWidth, min<size_t>(20, letters(row.author)));
  }
  for (size_t i = 0; i < rows.size(); i++) {
    Row& row = rows[i];
    long change = matches[i].change;
    string what = change > 0 ? paint("32", "added  ") : change < 0 ? paint("31", "removed") : paint("2", "moved  ");
    string idSpace(idWidth - row.id.size() + 2, ' ');
    string authorSpace(authorWidth - min(authorWidth, letters(row.author)) + 2, ' ');
    string note = index.commits[matches[i].commit].onThisBranch ? "" : " (not on this branch)";
    if (options.lines && i) puts("");
    puts((paint("33", row.id) + idSpace + row.date + "  " + what + "  " + row.author + authorSpace +
          paint("1", row.title) + note).c_str());
    if (options.lines) fputs(lines[i].c_str(), stdout);
  }
  if (total > rows.size()) {  // not part of the list, so it stays out of pipes
    fflush(stdout);
    fprintf(stderr, "\nShowing the %s %s of %s. To see more, use --limit\n", options.oldest ? "oldest" : "newest",
            withCommas(rows.size()).c_str(), withCommas(total).c_str());
  }
}
