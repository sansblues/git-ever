// Opens the index of a project, and first brings it up to date with all branches and tags.
//
// The index is the folder .git/git-ever:
//   state       what the index contains. It is replaced last, so an interrupted update leaves no trace.
//   commits-*   all commits in the index. Their position in this list is their number.
//   parents-*   which commits they are based on
//   segment-*   the lines they changed
//   lock        held while the index is being updated or opened
#pragma once
#include "segment.h"
#include <atomic>
#include <dirent.h>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <sstream>
#include <sys/file.h>
#include <thread>
#include <unordered_map>

static const char* const FORMAT = "git-ever-5";  // change this when the files change, and every index is built again

struct Commit {
  char id[40];
  int64_t time;
  bool reachable;     // from any branch or tag. Commits can disappear, for example after a rebase.
  bool onThisBranch;
  string name() const { return string(id, 40); }
};

struct Parent { uint32_t child, parent; };  // the numbers of both commits

struct State {
  string view, head;
  int updates = 0;
  size_t commits = 0, parents = 0;  // how many
  set<string> tips;  // the newest commit of every branch and tag
  map<string, size_t> segments;  // name and size
};

struct Index {
  span<const Commit> commits;
  span<const Parent> parents;
  vector<Segment> segments;
};

// Calls work(0), work(1), ... work(count - 1) on several threads at once.
static const size_t THREADS = max(1u, thread::hardware_concurrency() * 3 / 4);
template <class Work>
void parallel(size_t count, Work work) {
  atomic<size_t> next{0};
  vector<thread> threads;
  for (size_t i = 0; i < min(count, THREADS); i++)
    threads.emplace_back([&] {
      for (size_t n; (n = next++) < count;) work(n);
    });
  for (auto& t : threads) t.join();
}

static string readFile(const string& name) {
  string content;
  if (FILE* file = fopen(name.c_str(), "rb")) {
    char part[65536];
    for (size_t n; (n = fread(part, 1, sizeof part, file)) > 0;) content.append(part, n);
    fclose(file);
  }
  return content;
}

static State readState() {
  State state;
  string content = readFile("state"), key, value;
  if (!content.starts_with(FORMAT) || !content.ends_with("end\n")) return state;
  istringstream in(content.substr(strlen(FORMAT)));
  while (in >> key >> value) {
    if (key == "view") state.view = value;
    if (key == "head") state.head = value;
    if (key == "updates") state.updates = stoi(value);
    if (key == "commits") state.commits = stoul(value);
    if (key == "parents") state.parents = stoul(value);
    if (key == "tip") state.tips.insert(value);
    if (key == "segment") in >> state.segments[value];
  }
  return state;
}

static void writeState(const State& state) {
  ostringstream out;
  out << FORMAT << "\nview " << state.view << "\nhead " << state.head << "\nupdates " << state.updates
      << "\ncommits " << state.commits << "\nparents " << state.parents << "\n";
  for (auto& tip : state.tips) out << "tip " << tip << "\n";
  for (auto& [name, size] : state.segments) out << "segment " << name << " " << size << "\n";
  out << "end\n";
  writeFile("state", out.str());
}

static string commitsFile(const State& state) { return "commits-" + to_string(state.updates); }
static string parentsFile(const State& state) { return "parents-" + to_string(state.updates); }

template <class Item>
static bool load(const string& name, size_t count, span<const Item>& items) {
  if (count == 0) return true;
  const char* content = openFile(name, count * sizeof(Item));
  if (content) items = {(const Item*)content, count};
  return content;
}

template <class Item>
static void save(const string& name, const vector<Item>& items) {
  writeFile(name, string((const char*)items.data(), items.size() * sizeof(Item)));
}

// Returns false if something is missing.
static bool load(const State& state, Index& index) {
  if (state.updates == 0) return false;
  index = Index();
  bool complete = load(commitsFile(state), state.commits, index.commits) &&
                  load(parentsFile(state), state.parents, index.parents);
  for (auto& [name, size] : state.segments) complete = complete && index.segments.emplace_back().open(name, size);
  return complete;
}

// Deletes everything that doesn't belong to this state.
static void cleanUp(const State& state) {
  vector<string> old;
  DIR* folder = opendir(".");
  while (dirent* entry = readdir(folder)) {
    string name = entry->d_name;
    set<string> needed{".", "..", "lock", "state", commitsFile(state), parentsFile(state)};
    if (!needed.count(name) && !state.segments.count(name)) old.push_back(name);
  }
  closedir(folder);
  for (auto& name : old) unlink(name.c_str());
}

// Adds the commits that aren't in the index yet, and marks which ones can be reached. Parents always have a lower number
// than their children.
static void addCommits(vector<Commit>& commits, vector<Parent>& parents, const set<string>& oldTips, const string& head,
                       const set<string>& tips) {
  vector<string> lines;
  auto list = [&](const set<string>& known) {
    string input;
    for (auto& tip : tips) input += tip + "\n";
    for (auto& tip : known) input += "^" + tip + "\n";
    lines.clear();
    return git("rev-list --topo-order --parents --timestamp --stdin 2>/dev/null", input,
               [&](const string& line) { lines.push_back(line); });
  };
  // Listing only the new commits fails if git has deleted some of the old ones.
  if (!list(oldTips) && !list({})) stop("git couldn't list the commits.");

  unordered_map<string, uint32_t> numbers;
  for (auto& commit : commits) numbers.emplace(commit.name(), numbers.size());
  auto numberOf = [&](const string& id) {
    auto found = numbers.find(id);
    if (found == numbers.end()) stop("Some commits of this project are missing. To check it, run: git fsck");
    return found->second;
  };
  for (size_t i = lines.size(); i-- > 0;) {  // git lists children first
    istringstream line(lines[i]);            // time, commit, parents
    Commit commit{};
    string id, parent;
    line >> commit.time >> id;
    uint32_t number = commits.size();
    if (!numbers.emplace(id, number).second) continue;
    memcpy(commit.id, id.data(), 40);
    commits.push_back(commit);
    while (line >> parent) parents.push_back({number, numberOf(parent)});
  }

  for (auto& commit : commits) commit.reachable = commit.onThisBranch = false;
  for (auto& tip : tips) commits[numberOf(tip)].reachable = true;
  commits[numberOf(head)].onThisBranch = true;
  for (size_t i = parents.size(); i-- > 0;) {
    const Commit& child = commits[parents[i].child];
    Commit& parent = commits[parents[i].parent];
    parent.reachable |= child.reachable;
    parent.onThisBranch |= child.onThisBranch;
  }
}

// Stores the lines that were changed by the commits from number `first` on.
static void addSegments(const vector<Commit>& commits, size_t first, State& state) {
  size_t count = commits.size() - first;
  size_t pieceSize = max<size_t>(50, count / min<size_t>(500, THREADS * 8) + 1);
  bool showProgress = count > 1000;
  if (showProgress) fprintf(stderr, "Building the index...");
  atomic<size_t> done{0};
  mutex stateInUse;
  parallel((count + pieceSize - 1) / pieceSize, [&](size_t piece) {
    size_t start = first + piece * pieceSize, end = min(commits.size(), start + pieceSize);
    vector<string> names;
    for (size_t i = start; i < end; i++) names.push_back(commits[i].name());

    auto segment = make_unique<SegmentWriter>();
    size_t segmentStart = start, current = start;
    auto save = [&] {
      if (segment->textSize == 0) return;
      string name = "segment-" + to_string(segmentStart);
      size_t size = segment->save(name);
      lock_guard<mutex> guard(stateInUse);
      state.segments[name] = size;
    };
    readChanges(
        names,
        [&](size_t commit, const string& path) {
          if (start + commit != current && segment->textSize > (64 << 20)) {
            save();
            segment = make_unique<SegmentWriter>();
            segmentStart = start + commit;
          }
          current = start + commit;
          segment->startFile(current, path);
        },
        [&](char sign, const string& text) { segment->addLine(sign, text); });
    save();
    done += end - start;
    if (showProgress && isatty(2)) fprintf(stderr, "\rBuilding the index: %zu%% ", done * 100 / count);
  });
  if (showProgress) fprintf(stderr, isatty(2) ? "\rBuilding the index: done\n" : " done\n");
}

static void update(State& state, const string& view, const string& head, const set<string>& tips) {
  // After a thousand small updates, or if something is wrong with the index, build it again.
  auto small = count_if(state.segments.begin(), state.segments.end(), [](auto& s) { return s.second < 1 << 20; });
  Index index;
  if (state.view != view || small > 1000 || !load(state, index)) {
    unlink("state");
    state = State();
    index = Index();
  }
  cleanUp(state);

  vector<Commit> commits(index.commits.begin(), index.commits.end());
  vector<Parent> parents(index.parents.begin(), index.parents.end());
  addCommits(commits, parents, state.tips, head, tips);
  addSegments(commits, index.commits.size(), state);

  state.view = view;
  state.head = head;
  state.tips = tips;
  state.commits = commits.size();
  state.parents = parents.size();
  state.updates++;
  save(commitsFile(state), commits);
  save(parentsFile(state), parents);
  writeState(state);
  cleanUp(state);
}

// Changes to the folder of the index, where all other commands run as well. This way, git doesn't look at the files
// of the project, only at its history.
static Index openIndex() {
  bool succeeded;
  vector<string> folders = gitLines("rev-parse --path-format=absolute --git-dir --git-common-dir 2>&1", &succeeded);
  if (!succeeded) {
    string error;
    for (auto& line : folders) error += "\n" + line;
    if (error.find("not a git repository") != string::npos)
      stop("This folder isn't a git project. Go to one first, then try again.");
    stop("git can't open this project:" + error);
  }
  string folder = folders[1] + "/git-ever";
  mkdir(folder.c_str(), 0755);
  if (chdir(folder.c_str())) stop("Can't write to " + folder);
  setenv("GIT_DIR", folders[0].c_str(), 1);

  // Ignore the project's .gitattributes, which can hide changes. Newer versions of git look for it in an empty folder
  // instead, and older ones in a list of files that doesn't exist.
  setenv("GIT_ATTR_SOURCE", "4b825dc642cb6eb9a060e54bf8d69288fbee4904", 1);
  setenv("GIT_INDEX_FILE", "none", 1);

  vector<string> newest = gitLines("rev-list --no-walk=unsorted HEAD --branches --remotes --tags 2>/dev/null");
  if (newest.empty()) stop("This branch has no commits yet.");
  if (newest[0].size() != 40) stop("This project uses SHA-256 commit IDs, which aren't supported yet.");
  string head = newest[0];
  set<string> tips(newest.begin(), newest.end());

  // These make git show old commits differently: a history that was only partly downloaded, and replaced commits.
  string view = readFile("../shallow");
  for (auto& line : gitLines("for-each-ref --format='%(refname) %(objectname)' refs/replace")) view += line + "\n";
  view = to_string(hash<string>()(view));

  int lock = open("lock", O_CREAT | O_RDWR | O_CLOEXEC, 0644);
  if (lock < 0) stop("Can't write to " + folder);
  flock(lock, LOCK_EX);
  Index index;
  State state = readState();
  if (state.view != view || state.head != head || state.tips != tips || !load(state, index)) {
    if (!gitLines("config --get-regexp '(promisor|partialclone)$'").empty())
      stop("This is a partial clone, so parts of its history are missing. Use a full clone.");
    update(state, view, head, tips);
    if (!load(state, index)) stop("Can't open the index in " + folder);
  }
  close(lock);  // from here on, the files can be replaced, but the ones we have open stay as they are
  return index;
}
