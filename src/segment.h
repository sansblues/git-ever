// The index keeps the changed lines of all commits in files called segments.
//
// A segment holds blocks of about 8 KB. A block is plain text, compressed:
//   @12 src/main.c     the lines below belong to this file, in commit number 12
//   +a line that was added
//   -a line that was removed
//
// For every three letters in a row, a segment also lists the blocks they occur in. A search only has to read the
// blocks that contain every three letters of the text.
#pragma once
#include "git.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <lz4.h>
#include <lz4hc.h>

struct Block { uint64_t start; uint32_t compressedSize, size; };
struct Letters { uint32_t letters, start; };  // where the list of blocks for these three letters starts
struct Contents { uint64_t blocks, letters, listsStart; };  // the last thing in the file

inline char lower(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

// Three letters as one number. Upper and lower case count as the same.
inline uint32_t threeLetters(const char* at) {
  return uint8_t(lower(at[0])) << 16 | uint8_t(lower(at[1])) << 8 | uint8_t(lower(at[2]));
}

// Writes a file so that it is either complete or not there at all.
inline void writeFile(const string& name, const string& content) {
  string unfinished = name + ".new";
  FILE* file = fopen(unfinished.c_str(), "wb");
  if (!file || fwrite(content.data(), 1, content.size(), file) != content.size() || fflush(file) ||
      fsync(fileno(file)) || fclose(file) || rename(unfinished.c_str(), name.c_str())) {
    unlink(unfinished.c_str());
    stop("Can't save the index in .git/git-ever. Is the disk full?");
  }
}

// Returns the content of a file, or nothing if it is missing or doesn't have this size.
inline const char* openFile(const string& name, size_t size) {
  int file = open(name.c_str(), O_RDONLY);
  if (file < 0) return nullptr;
  struct stat info;
  bool complete = !fstat(file, &info) && size_t(info.st_size) == size;
  void* content = complete ? mmap(nullptr, size, PROT_READ, MAP_PRIVATE, file, 0) : MAP_FAILED;
  close(file);
  return content == MAP_FAILED ? nullptr : (const char*)content;
}

class SegmentWriter {
  static constexpr size_t blockSize = 8192;
  string file, block, data;
  bool newFile = false;
  vector<Block> blocks;
  vector<uint64_t> found;  // three letters and the block they occur in
  vector<bool> inBlock = vector<bool>(1 << 24);
  vector<uint32_t> blockLetters;

  void finishBlock() {
    for (uint32_t letters : blockLetters) {
      found.push_back(uint64_t(letters) << 32 | blocks.size());
      inBlock[letters] = false;
    }
    blockLetters.clear();
    int size = LZ4_compressBound(block.size());
    size_t start = data.size();
    data.resize(start + size);
    size = LZ4_compress_HC(block.data(), &data[start], block.size(), size, 9);
    data.resize(start + size);
    blocks.push_back({start, uint32_t(size), uint32_t(block.size())});
    block.clear();
  }

public:
  size_t textSize = 0;

  void startFile(size_t commit, const string& path) {
    file = "@" + to_string(commit) + " " + path + "\n";
    newFile = true;
  }

  void addLine(char sign, const string& text) {
    if (!block.empty() && block.size() + text.size() > blockSize) finishBlock();
    if (block.empty() || newFile) block += file;
    newFile = false;
    block += sign;
    block += text;
    block += '\n';
    textSize += text.size();
    for (size_t i = 0; i + 3 <= text.size(); i++) {
      uint32_t letters = threeLetters(&text[i]);
      if (inBlock[letters]) continue;
      inBlock[letters] = true;
      blockLetters.push_back(letters);
    }
  }

  size_t save(const string& name) {
    if (!block.empty()) finishBlock();
    sort(found.begin(), found.end());
    vector<Letters> letters;
    uint64_t listsStart = data.size();
    uint32_t previous = 0;
    for (uint64_t entry : found) {
      if (letters.empty() || letters.back().letters != entry >> 32) {
        letters.push_back({uint32_t(entry >> 32), uint32_t(data.size() - listsStart)});
        previous = 0;
      }
      // Only the distance to the previous block is stored, 7 bits per byte. The 8th bit means: more follows.
      uint32_t distance = uint32_t(entry) - previous;
      previous = uint32_t(entry);
      for (; distance > 127; distance >>= 7) data += char(distance | 128);
      data += char(distance);
    }
    letters.push_back({UINT32_MAX, uint32_t(data.size() - listsStart)});  // marks the end of the last list
    data.resize((data.size() + 7) / 8 * 8);
    Contents contents{blocks.size(), letters.size(), listsStart};
    data.append((const char*)blocks.data(), blocks.size() * sizeof(Block));
    data.append((const char*)letters.data(), letters.size() * sizeof(Letters));
    data.append((const char*)&contents, sizeof contents);
    writeFile(name, data);
    return data.size();
  }
};

class Segment {
  const char* data = nullptr;
  const Contents* contents;
  const Block* blocks;
  const Letters* letters;

public:
  bool open(const string& name, size_t size) {
    data = openFile(name, size);
    if (!data) return false;
    contents = (const Contents*)(data + size) - 1;
    letters = (const Letters*)contents - contents->letters;
    blocks = (const Block*)letters - contents->blocks;
    return true;
  }

  // The blocks that can contain this text.
  vector<uint32_t> blocksWith(const string& text) const {
    vector<uint32_t> result;
    if (text.size() < 3)
      for (uint32_t i = 0; i < contents->blocks; i++) result.push_back(i);
    for (size_t i = 0; i + 3 <= text.size(); i++) {
      vector<uint32_t> list = blocksWith(threeLetters(&text[i])), both;
      if (i == 0) both = list;
      else set_intersection(result.begin(), result.end(), list.begin(), list.end(), back_inserter(both));
      result = both;
      if (result.empty()) break;
    }
    return result;
  }

  string readBlock(uint32_t number) const {
    const Block& block = blocks[number];
    string text(block.size, 0);
    if (LZ4_decompress_safe(data + block.start, text.data(), block.compressedSize, block.size) != int(block.size))
      stop("The index is damaged. Delete the folder .git/git-ever and try again.");
    return text;
  }

private:
  vector<uint32_t> blocksWith(uint32_t three) const {
    vector<uint32_t> result;
    const Letters* last = letters + contents->letters - 1;
    const Letters* entry = lower_bound(letters, last, three, [](const Letters& l, uint32_t x) { return l.letters < x; });
    if (entry == last || entry->letters != three) return result;
    const uint8_t* lists = (const uint8_t*)data + contents->listsStart;
    const uint8_t* end = lists + entry[1].start;
    uint32_t block = 0;
    for (const uint8_t* at = lists + entry->start; at < end; at++) {
      uint32_t distance = 0;
      int shift = 0;
      for (; *at & 128; at++, shift += 7) distance |= uint32_t(*at & 127) << shift;
      block += distance | uint32_t(*at) << shift;
      result.push_back(block);
    }
    return result;
  }
};
