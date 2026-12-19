#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <stdexcept>
#include <zlib.h>
#include <lz4.h>
#include <lz4hc.h>
using namespace std;
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
// Segment file: Hdr | blocks (LZ4) | postings | dict | samples | blockTab | docCommit | paths(zlib)
struct Hdr{
  u64 magic, nblk, ndoc, ndict, offPost, offDict, offSamp, nsamp, offBlk, offDoc, offPath, pathZ, pathRaw,
      rawText;
};
struct Blk{ u64 off; u32 z, raw, first, pad; };  // first = position in git log order of the first commit in the block
struct Samp{ u32 key, dictOff; u64 postOff; };
static const u64 MAGIC=0x32474553534847ULL;
static const int SAMPLE=64;
inline void pv(vector<u8>&o,u64 v){
  while (v>127){o.push_back(v|128);v>>=7;}
  o.push_back(v);
}
inline u64 gv(const u8*&p){
  u64 v=0;
  int s=0;
  while (*p&128){v|=(u64)(*p++&127)<<s;s+=7;}
  return v|(u64)*p++<<s;
}
[[noreturn]] inline void die(const string&m){
  fprintf(stderr,"fatal: %s\n",m.c_str());
  exit(2);
}
