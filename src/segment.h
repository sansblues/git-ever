#pragma once
#include "common.h"
#include <algorithm>
#include <atomic>
static const size_t BLOCK=8192;
static atomic<u64> gCommits{0};
struct Seg{
  struct Run{u32 doc;u8 sign;u32 len;};
  vector<Run> runs;
  string text;
  vector<u64> post;
  vector<Blk> blk;
  vector<u8> z;
  vector<u32> docCommit;
  string paths;
  vector<u64> seen;
  vector<u32> tris;
  u64 raw=0;
  Seg():seen(1<<18){} void line(u32 doc,u8 sign,const char*p,size_t n){
    if (text.size()+n+1>BLOCK && !text.empty()) cut();
    if (runs.empty()||runs.back().doc!=doc||runs.back().sign!=sign) runs.push_back({doc,sign,0});
    text.append(p,n);
    text+='\n';
    runs.back().len+=n+1;
    raw+=n+1;
  }
  void cut(){
    if (text.empty()) return;
    u32 b=blk.size();
    const u8*t=(const u8*)text.data();
    size_t n=text.size();
    tris.clear();
    for (size_t i=0;i+2<n;i++){
      if (t[i+2]=='\n'){i+=2;continue;}
      if (t[i]=='\n'||t[i+1]=='\n')continue;
      u32 k=t[i]<<16|t[i+1]<<8|t[i+2];
      u64 m=1ull<<(k&63);
      if (!(seen[k>>6]&m)){seen[k>>6]|=m;tris.push_back(k);}
    }
    for (u32 k:tris){ seen[k>>6]=0; post.push_back((u64)k<<32|b); }
    vector<u8> pl;
    pv(pl,runs.size());
    u32 last=0;
    for (auto&r:runs){ pv(pl,r.doc-last); last=r.doc; pv(pl,(u64)r.len<<1|r.sign); }
    pl.insert(pl.end(),text.begin(),text.end());
    size_t o=z.size();
    int cap=LZ4_compressBound(pl.size());
    if (cap<=0) die("block too large");
    z.resize(o+cap);
    int zn=LZ4_compress_HC((const char*)pl.data(),(char*)&z[o],pl.size(),cap,9);
    if (zn<=0) die("compress");
    z.resize(o+zn);
    blk.push_back({o,(u32)zn,(u32)pl.size(),docCommit[runs[0].doc],0});
    runs.clear();
    text.clear();
  }
  void flush(const string&file){
    cut();
    if (blk.empty()&&docCommit.empty()) return;
    sort(post.begin(),post.end());
    vector<u8> P,D;
    vector<Samp> S;
    u64 nd=0;
    u32 prevKey=0;
    for (size_t i=0;i<post.size();){
      u32 k=post[i]>>32;
      size_t s=P.size();
      u32 last=0;
      size_t j=i;
      if (nd%SAMPLE==0){ S.push_back({k,(u32)D.size(),(u64)s}); prevKey=k; }
      for (;j<post.size()&&(post[j]>>32)==k;j++){
        u32 b=(u32)post[j];
        pv(P,b-last);
        last=b;
      }
      pv(D,k-prevKey);
      prevKey=k;
      pv(D,P.size()-s);
      nd++;
      i=j;
    }
    uLongf pz=compressBound(paths.size());
    vector<u8> PZ(pz);
    compress2(PZ.data(),&pz,(const u8*)paths.data(),paths.size(),6);
    Hdr h{};
    h.magic=MAGIC;
    h.nblk=blk.size();
    h.ndoc=docCommit.size();
    h.ndict=nd;
    h.nsamp=S.size();
    h.rawText=raw;
    h.pathZ=pz;
    h.pathRaw=paths.size();
    u64 o=sizeof h;
    auto al=[&](u64 x){return (x+7)&~7ull;};
    for (auto&b:blk) b.off+=o;
    o=al(o+z.size());
    h.offPost=o;
    o=al(o+P.size());
    h.offDict=o;
    o=al(o+D.size());
    h.offSamp=o;
    o=al(o+S.size()*sizeof(Samp));
    h.offBlk=o;
    o=al(o+blk.size()*sizeof(Blk));
    h.offDoc=o;
    o=al(o+docCommit.size()*4);
    h.offPath=o;
    FILE*f=fopen(file.c_str(),"wb");
    if (!f) die("open segment");
    auto w=[&](u64 at,const void*p,size_t n){
      if (n&&(fseek(f,at,SEEK_SET)||fwrite(p,1,n,f)!=n)) die("write (disk full?)");
    };
    w(0,&h,sizeof h);
    w(sizeof h,z.data(),z.size());
    w(h.offPost,P.data(),P.size());
    w(h.offDict,D.data(),D.size());
    w(h.offSamp,S.data(),S.size()*sizeof(Samp));
    w(h.offBlk,blk.data(),blk.size()*sizeof(Blk));
    w(h.offDoc,docCommit.data(),docCommit.size()*4);
    w(h.offPath,PZ.data(),pz);
    if (fclose(f)) die("close segment");
    post.clear();
    blk.clear();
    z.clear();
    docCommit.clear();
    paths.clear();
    raw=0;
  }
};
