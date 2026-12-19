// The opened index of a project.
#pragma once
#include "store.h"
#include <memory>
struct Line{ bool add; string text; };
struct File{ string path; size_t n=0; vector<Line> lines; };
struct Details{ string id,author,title; };
struct Change{ size_t files=0; vector<File> file; };  // a listed commit with its first matching lines

struct Index{
  Engine e;
  vector<u32> date;
  vector<bool> other;  // not on the current branch
  mutable mutex mu;
  mutable map<u32,pair<string,vector<u32>>> paths;
  Index()=default;
  Index(const Index&)=delete;
  ~Index(){
    e.seg.push_back(e.cm);
    for (auto&m:e.seg) if (m.p) munmap((void*)m.p,m.n);
  }
  string path(u64 doc)const{
    lock_guard<mutex> l(mu);
    u32 g=doc>>32;
    auto it=paths.find(g);
    if (it==paths.end()){
      auto&h=e.hdr(g);
      string r(h.pathRaw,0);
      uLongf n=h.pathRaw;
      if (uncompress((u8*)r.data(),&n,e.seg[g].p+h.offPath,h.pathZ)!=Z_OK) die("paths");
      vector<u32> o{0};
      for (u32 i=0;i<r.size();i++) if (r[i]=='\n') o.push_back(i+1);
      it=paths.emplace(g,make_pair(std::move(r),std::move(o))).first;
    }
    auto&[r,o]=it->second;
    u32 d=(u32)doc;
    string s=r.substr(o[d],o[d+1]-o[d]-1);
    size_t n=s.size();  // "a/x b/x", or "a/old b/new" after a rename
    if (n%2&&s[n/2]==' '&&s.compare(2,n/2-2,s,n/2+3,string::npos)==0) return s.substr(2,n/2-2);
    size_t b=s.rfind(" b/");
    return b==string::npos?s:s.substr(b+3);
  }
  vector<Details> details(const vector<u32>&pos)const{
    map<string,Details> known;
    for (size_t i=0;i<pos.size();i+=500){
      string list;
      for (size_t k=i;k<min(pos.size(),i+500);k++) list+=" "+e.hash(pos[k]);
      string o=run("log --no-walk=unsorted --format=%H%x1f%h%x1f%an%x1f%s"+list);
      for (size_t p=0;p<o.size();){
        size_t z=min(o.find('\n',p),o.size());
        string s=o.substr(p,z-p);
        size_t a=s.find('\x1f'),b=s.find('\x1f',a+1),c=s.find('\x1f',b+1);
        known[s.substr(0,a)]={s.substr(a+1,b-a-1),s.substr(b+1,c-b-1),s.substr(c+1)};
        p=z+1;
      }
    }
    vector<Details> r;
    for (u32 i:pos) r.push_back(known[e.hash(i)]);
    return r;
  }
  vector<Change> changes(string text,bool anyCase,const Found&F,const vector<u32>&pos)const{
    if (anyCase) text=lower(text);
    map<u32,map<u64,vector<u32>>> by;
    {
      vector<bool> want(e.nc);
      for (u32 x:pos) want[x]=true;
      for (auto&h:F.hits){
        u32 c=e.commitOf(h.doc);
        if (want[c]) by[c][h.doc].push_back(h.job);
      }
    }
    vector<Change> r(pos.size());
    e.pool(pos.size(),4,[&](size_t i){
      auto&docs=by.at(pos[i]);
      auto&C=r[i];
      C.files=docs.size();
      for (auto&[doc,jobs]:docs){
        if (C.file.size()==3) break;
        File f;
        f.path=path(doc);
        for (u32 j:jobs){
          const u8*last=0;
          e.matches(F.jobs[j],text,anyCase,[&,d=doc](u64 in,u8 sign,const u8*x,const u8*b,const u8*end){
            if (in!=d) return;
            const u8*l=x;  // start of the line
            while (l>b&&l[-1]!='\n') l--;
            if (l==last) return;
            last=l;
            if (++f.n>4) return;
            auto*z=(const u8*)memchr(x,'\n',end-x);
            if (!z) z=end;
            const u8*a=l;
            if (x-l>110){ a=x-60; while (a<x&&(*a&0xC0)==0x80) a++; }  // long line: show the part around the match
            size_t n=min<size_t>(z-a,max<size_t>(240,x-a+text.size()+40));
            f.lines.push_back({sign==1,(a!=l?"…":"")+string((const char*)a,n)+(a+n<z?"…":"")});
          });
        }
        C.file.push_back(std::move(f));
      }
    });
    return r;
  }
};

static shared_ptr<Index> openIndex(){
  auto x=make_shared<Index>();
  int rc;
  string m=run("rev-parse --path-format=absolute --git-common-dir 2>&1",&rc);
  if (rc)
    say(m.find("not a git repository")!=string::npos
        ?"This folder isn't a git project. Go to one first, then try again.":"git can't open this project:\n"
        +m);
  string gd=line(m);
  Want w=wanted();
  if (w.tip.empty()) say("This project has no commits yet.");
  string d=gd+"/git-ever";
  mkdir(d.c_str(),0755);
  int lock=open((d+"/lock").c_str(),O_CREAT|O_RDWR|O_CLOEXEC,0644);
  if (lock<0) say("Can't write to "+d);
  update(d,w,lock);
  flock(lock,LOCK_SH);
  State s=rdState(d);
  x->e.loadList(d,s.segs,s.n);
  Order O=order(d,s,w);
  auto&rank=O.rank;
  flock(lock,LOCK_UN);
  close(lock);
  x->e.setOrder(rank);
  x->date.resize(x->e.nc);
  x->other.resize(x->e.nc);
  for (u32 i=0;i<rank.size();i++)
    if (rank[i]!=~0u){ x->date[rank[i]]=O.date[i]; x->other[rank[i]]=O.other[i]; }
  string top=line(run("rev-parse --show-toplevel 2>/dev/null"));
  if (top.empty()) top=gd;
  (void)!chdir(top.c_str());  // the folder we started in may not exist on another branch
  return x;
}
