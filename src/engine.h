// Search engine. Commits are numbered by position in `git log` order: 0 is the newest one reachable from
// HEAD.
#pragma once
#include "common.h"
#include <algorithm>
#include <atomic>
#include <functional>
#include <thread>
#include <dirent.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
struct Map{const u8*p=0;size_t n=0;};
inline Map mp(const string&f,bool need=true){
  int d=open(f.c_str(),O_RDONLY);
  if (d<0){ if (need) die("open "+f); return {}; }
  struct stat s;
  fstat(d,&s);
  void*p=s.st_size?mmap(0,s.st_size,PROT_READ,MAP_PRIVATE,d,0):0;
  close(d);
  if (p==MAP_FAILED) die("mmap");
  return {(const u8*)p,(size_t)s.st_size};
}
struct Job{u32 seg,blk;};
struct Hit{u64 doc;long d;u32 job;};
struct Found{
  vector<u32> ids;
  vector<int> net;
  vector<Hit> hits;
  vector<Job> jobs;
};
inline void lower(const u8*a,size_t n,u8*o){
  for (size_t i=0;i<n;i++) o[i]=a[i]+((u8)(a[i]-'A')<26?32:0);
}
inline string lower(string s){
  lower((const u8*)s.data(),s.size(),(u8*)s.data());
  return s;
}
struct Engine{
  vector<Map> seg;
  Map cm;
  size_t nc=0;
  int maxT=1;  // nc = commits reachable from HEAD
  vector<u32> rank,slot;  // storage slot -> position (~0: not reachable) and back; empty when they are the same
  const Hdr&hdr(u32 g)const{return *(const Hdr*)seg[g].p;}
  const Blk*blks(u32 g)const{return (const Blk*)(seg[g].p+hdr(g).offBlk);}
  u32 commitOf(u64 doc)const{
    u32 x=((const u32*)(seg[doc>>32].p+hdr(doc>>32).offDoc))[(u32)doc];
    return rank.empty()?x:rank[x];
  }
  string hash(u32 pos)const{ return string((const char*)cm.p+40ull*(slot.empty()?pos:slot[pos]),40); }
  void setOrder(const vector<u32>&r){
    rank=r;
    size_t n=0;
    bool same=true;
    for (u32 i=0;i<r.size();i++){ n+=r[i]!=~0u; same&=r[i]==i; }
    nc=n;
    if (same){ rank.clear(); return; }
    slot.resize(n);
    for (u32 i=0;i<r.size();i++) if (r[i]!=~0u) slot[r[i]]=i;
  }
  void loadList(const string&dir,const vector<string>&names,size_t n){
    for (auto&x:names){
      seg.push_back(mp(dir+"/"+x));
      if (hdr(seg.size()-1).magic!=MAGIC) die("index has an old format");
    }
    cm=mp(dir+"/commits");
    nc=n;
    if (cm.n<n*40) die("index is damaged: commit list too short");
    threads();
  }
  void threads(){
    const char*q=getenv("QTHREADS");
    maxT=q?max(1,atoi(q)):max(1u,thread::hardware_concurrency());
  }
  static bool find(const u8*b,const Hdr&h,u32 key,vector<u32>&r){
    auto S=(const Samp*)(b+h.offSamp);
    size_t lo=0,hi=h.nsamp;
    while (lo<hi){size_t m=(lo+hi)/2; if (S[m].key<=key) lo=m+1; else hi=m;}
    if (!lo) return false;
    lo--;
    const u8*d=b+h.offDict+S[lo].dictOff;
    u64 po=S[lo].postOff;
    u32 k=S[lo].key;
    size_t n=min<size_t>(SAMPLE,h.ndict-lo*SAMPLE);
    for (size_t i=0;i<n;i++){
      k+=gv(d);
      u64 len=gv(d);
      if (k==key){
        const u8*p=b+h.offPost+po,*e=p+len;
        u32 x=0;
        r.clear();
        while (p<e){x+=gv(p);r.push_back(x);}
        return true;
      }
      if (k>key) return false;
      po+=len;
    }
    return false;
  }
  template<class F> void pool(size_t n,size_t per,F f)const{
    atomic<size_t> nx{0};
    auto run=[&]{ size_t i; while ((i=nx++)<n) f(i); };
    int T=min<size_t>(maxT,n/per+1);
    vector<thread> th;
    for (int i=1;i<T;i++) th.emplace_back(run);
    run();
    for (auto&x:th) x.join();
  }  // calls f(doc, sign, matchPointer, lineBlockBegin, lineBlockEnd) for each non-overlapping match in a block
  template<class F> void matches(const Job&j,const string&s,bool anyCase,F f)const{
    const u8*B=seg[j.seg].p;
    auto&k=blks(j.seg)[j.blk];
    thread_local vector<u8> raw;
    if (raw.size()<k.raw) raw.resize(k.raw);
    if (LZ4_decompress_safe((const char*)B+k.off,(char*)raw.data(),k.z,k.raw)!=(int)k.raw)
      die("corrupt block");
    const u8*p=raw.data(),*end=p+k.raw;
    u64 nr=gv(p);
    const u8*rp=p;
    for (u64 r=0;r<nr;r++){gv(p);gv(p);}
    const u8*runEnd=p;
    u32 doc=0;
    u8 sign=0;
    u64 r=0;
    size_t n=end-p;
    const u8*hay=p;
    thread_local vector<u8> low;
    if (anyCase){ if (low.size()<n) low.resize(n); lower(p,n,low.data()); hay=low.data(); }
    for (const u8*m=hay;(m=(const u8*)memmem(m,hay+n-m,s.data(),s.size()));m+=s.size()){
      const u8*x=p+(m-hay);
      while (x>=runEnd&&r<nr){ doc+=gv(rp); u64 l=gv(rp); sign=l&1; runEnd+=l>>1; r++; }
      f((u64)j.seg<<32|doc,sign,x,p,end);
    }
  }
  Found search(string s,bool anyCase)const{
    Found F;
    if (anyCase) s=lower(s);
    vector<u32> tri;
    for (size_t i=0;i+2<s.size();i++) tri.push_back((u8)s[i]<<16|(u8)s[i+1]<<8|(u8)s[i+2]);
    sort(tri.begin(),tri.end());
    tri.erase(unique(tri.begin(),tri.end()),tri.end());
    vector<vector<Job>> pj(seg.size());
    pool(seg.size(),8,[&](size_t g){
      auto&h=hdr(g);
      vector<u32> a,b,o;
      bool first=true;
      if (tri.empty()) for (u32 i=0;i<h.nblk;i++) a.push_back(i);
      for (u32 k:tri){
        if (!anyCase){
          if (!find(seg[g].p,h,k,b)) return;
        } else {
          vector<u32> v;
          b.clear();
          for (int m=0;m<8;m++){
            u32 c=k;
            bool ok=true;
            for (int i=0;i<3;i++)
              if (m>>i&1){ u8 ch=k>>(8*i); ok&=ch>='a'&&ch<='z'; c-=32u<<(8*i); }
            if (ok&&find(seg[g].p,h,c,v)) b.insert(b.end(),v.begin(),v.end());
          }
          sort(b.begin(),b.end());
          b.erase(unique(b.begin(),b.end()),b.end());
          if (b.empty()) return;
        }  // every mix of upper and lower case
        if (first){
          a.swap(b);
          first=false;
        } else {
          o.clear();
          set_intersection(a.begin(),a.end(),b.begin(),b.end(),back_inserter(o));
          a.swap(o);
        }
        if (a.empty()) return;
      }
      for (u32 x:a) pj[g].push_back({(u32)g,x});
    });
    auto&jobs=F.jobs;
    for (auto&x:pj) jobs.insert(jobs.end(),x.begin(),x.end());
    vector<vector<Hit>> out(jobs.size());
    pool(jobs.size(),16,[&](size_t i){
      auto&H=out[i];
      matches(jobs[i],s,anyCase,[&](u64 doc,u8 sign,const u8*,const u8*,const u8*){
        if (H.empty()||H.back().doc!=doc) H.push_back({doc,0,(u32)i});
        H.back().d+=sign?1:-1;
      });
    });
    auto&all=F.hits;
    for (auto&x:out) all.insert(all.end(),x.begin(),x.end());
    stable_sort(all.begin(),all.end(),[](const Hit&a,const Hit&b){return a.doc<b.doc;});
    vector<bool> found(nc);
    vector<int> net(nc);
    size_t w=0;  // keep only file changes whose count really changed
    for (size_t i=0,j;i<all.size();i=j){
      long t=0;
      for (j=i;j<all.size()&&all[j].doc==all[i].doc;j++) t+=all[j].d;
      u32 x=t?commitOf(all[i].doc):~0u;
      if (x==~0u) continue;
      found[x]=true;
      net[x]+=t;
      for (size_t k=i;k<j;k++) all[w++]=all[k];
    }
    all.resize(w);
    for (u32 x=0;x<nc;x++) if (found[x]){ F.ids.push_back(x); F.net.push_back(net[x]); }
    return F;
  }
};
