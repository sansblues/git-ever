// Finds the commits that changed how often a text occurs in a file.
#pragma once
#include "index.h"
#include <functional>

struct Match { size_t commit; long change; };  // change: how often the text was added, minus how often it was removed

inline string lower(string text) {
  for (char& c : text) c = lower(c);
  return text;
}

inline long countText(string_view line, const string& text) {
  long count = 0;
  for (size_t at = 0; (at = line.find(text, at)) != string_view::npos; at += text.size()) count++;
  return count;
}

// Newest first. Only looks at files whose path is accepted by `wanted`.
static vector<Match> search(const Index& index, string text, bool ignoreCase, const function<bool(const string&)>& wanted) {
  if (ignoreCase) text = lower(text);
  vector<pair<const Segment*, uint32_t>> blocks;
  for (auto& segment : index.segments)
    for (uint32_t block : segment.blocksWith(text)) blocks.push_back({&segment, block});

  struct File { string name; long change; };  // name: the commit's number and the path
  vector<vector<File>> found(blocks.size());
  parallel(blocks.size(), [&](size_t i) {
    string block = blocks[i].first->readBlock(blocks[i].second);
    string lowered = ignoreCase ? lower(block) : "";
    string_view searched = ignoreCase ? lowered : block;
    size_t file = 0, fileEnd = 0;
    for (size_t start = 0, end; start < block.size(); start = end + 1) {
      end = block.find('\n', start);
      if (block[start] == '@') {
        file = start;
        fileEnd = end;
        continue;
      }
      long count = countText(searched.substr(start + 1, end - start - 1), text);
      if (!count) continue;
      string name = block.substr(file + 1, fileEnd - file - 1);
      if (found[i].empty() || found[i].back().name != name) found[i].push_back({name, 0});
      found[i].back().change += block[start] == '+' ? count : -count;
    }
  });

  // A large change of one file can continue in the next block.
  vector<File> files;
  for (auto& inBlock : found)
    for (auto& file : inBlock)
      if (!files.empty() && files.back().name == file.name) files.back().change += file.change;
      else files.push_back(file);

  map<size_t, long> changes;
  for (auto& [name, change] : files) {
    size_t commit = stoul(name);
    if (change && index.commits[commit].reachable && wanted(name.substr(name.find(' ') + 1))) changes[commit] += change;
  }
  vector<Match> matches;
  for (auto& [commit, change] : changes) matches.push_back({commit, change});
  sort(matches.begin(), matches.end(), [&](const Match& a, const Match& b) {
    return make_pair(index.commits[a.commit].time, a.commit) > make_pair(index.commits[b.commit].time, b.commit);
  });
  return matches;
}
