// Keeps the index in .git/git-ever in step with all branches and tags through new commits, rebases and branch
// switches.
#pragma once
#include "engine.h"
#include "indexer.h"
#include <map>
#include <set>
#include <sys/file.h>
#include <sys/statvfs.h>
[[noreturn]] static void say(const string&m){ fprintf(stderr,"%s\n",m.c_str()); exit(1); }
static string run(const string&c,int*rc=0){
  FILE*p=popen((GIT+"-C "+q(repo)+" "+c).c_str(),"r");
  string o;
  char b[65536];
  size_t n;
  while ((n=fread(b,1,sizeof b,p))>0) o.append(b,n);
  int r=pclose(p);
  if (rc)*rc=r;
  return o;
}
static string line(string s){ return s.substr(0,s.find('\n')); }
struct State{ u32 n=0,next=0; string view="-"; vector<string> segs,tips; };
static State rdState(const string&d){
  State s;
  FILE*f=fopen((d+"/state").c_str(),"r");
  if (!f) return s;
  char k[16],v[128];
  while (fscanf(f,"%15s %127s",k,v)==2){
    string a=k;
    if (a=="format"&&string(v)!="3"){ s=State(); break; }
    /* made by another version: build it again */ if (a=="commits") s.n=strtoul(v,0,10);
    if (a=="next") s.next=strtoul(v,0,10);
    if (a=="view") s.view=v;
    if (a=="seg") s.segs.push_back(v);
    if (a=="tip") s.tips.push_back(v);
  }
  fclose(f);
  return s;
}
static void wrState(const string&d,const State&s){
  FILE*f=fopen((d+"/state.tmp").c_str(),"w");
  if (!f) say("Can't write to "+d);
  fprintf(f,"format 3\ncommits %u\nnext %u\nview %s\n",s.n,s.next,s.view.c_str());
  for (auto&x:s.segs) fprintf(f,"seg %s\n",x.c_str());
  for (auto&x:s.tips) fprintf(f,"tip %s\n",x.c_str());
  if (fflush(f)||fsync(fileno(f))||fclose(f)||rename((d+"/state.tmp").c_str(),(d+"/state").c_str()))
    say("Can't save the index. Is the disk full?");
}
static double freeMB(const char*p){
  struct statvfs v;
  return statvfs(p,&v)?1e18:(double)v.f_bavail*v.f_frsize/1e6;
}
static string sname(u32 i){ char b[32]; snprintf(b,32,"seg%05u",i); return b; }
static string slurp(const string&fn){
  string o;
  FILE*f=fopen(fn.c_str(),"rb");
  if (!f) return o;
  char b[65536];
  size_t n;
  while ((n=fread(b,1,sizeof b,f))>0) o.append(b,n);
  fclose(f);
  return o;
}
// What makes git show old commits differently: a shallow clone's cut-off, grafts and replaced objects.
static string view(const string&d){
  string g=d.substr(0,d.rfind('/')),x=slurp(g+"/shallow")+"|"+slurp(g+"/info/grafts")+"|"
      +run("for-each-ref --format='%(refname) %(objectname)' refs/replace");
  u64 h=1469598103934665603ull;
  for (u8 c:x) h=(h^c)*1099511628211ull;
  char b[32];
  snprintf(b,32,"%016llx",(unsigned long long)h);
  return b;
}
static bool intact(const string&d,const State&s){
  struct stat st;
  if (s.n&&(stat((d+"/commits").c_str(),&st)||st.st_size<40ll*s.n)) return false;
  for (auto&x:s.segs) if (stat((d+"/"+x).c_str(),&st)||st.st_size<(off_t)sizeof(Hdr)) return false;
  return true;
}
static void sweep(const string&d,const State&s,bool all){
  vector<string> del;
  DIR*D=opendir(d.c_str());
  while (auto*e=readdir(D)){
    string x=e->d_name;
    if ((!x.compare(0,3,"seg")&&find(s.segs.begin(),s.segs.end(),x)==s.segs.end())||(all
        &&(!x.compare(0,6,"order-")||x=="commits")))
      del.push_back(x);
  }
  closedir(D);
  for (auto&x:del) unlink((d+"/"+x).c_str());
}
static void compact(const string&d,State&s){
  // many small updates -> one segment
  vector<string> small,keep;
  for (auto&x:s.segs){
    Map m=mp(d+"/"+x);
    (((const Hdr*)m.p)->rawText<(8u<<20)?small:keep).push_back(x);
    munmap((void*)m.p,m.n);
  }
  if (small.size()<=24) return;
  Seg g;
  for (auto&x:small){
    Engine e;
    e.loadList(d,{x},s.n);
    auto&h=e.hdr(0);
    u32 base=g.docCommit.size();
    auto*dc=(const u32*)(e.seg[0].p+h.offDoc);
    g.docCommit.insert(g.docCommit.end(),dc,dc+h.ndoc);
    string P(h.pathRaw,0);
    uLongf n=h.pathRaw;
    if (uncompress((u8*)P.data(),&n,e.seg[0].p+h.offPath,h.pathZ)!=Z_OK) die("paths");
    g.paths+=P;
    vector<u8> r;
    for (u64 i=0;i<h.nblk;i++){
      auto&k=e.blks(0)[i];
      r.resize(k.raw);
      if (LZ4_decompress_safe((const char*)e.seg[0].p+k.off,(char*)r.data(),k.z,k.raw)!=(int)k.raw)
        die("corrupt block");
      const u8*p=r.data();
      u64 nr=gv(p);
      const u8*a=p;
      for (u64 j=0;j<nr;j++){gv(p);gv(p);}
      u32 doc=0;
      while (nr--){
        doc+=gv(a);
        u64 l=gv(a);
        const u8*z=p+(l>>1);
        while (p<z){
          auto*t=(const u8*)memchr(p,'\n',z-p);
          g.line(base+doc,l&1,(const char*)p,t-p);
          p=t+1;
        }
      }
    }
  }
  string nm=sname(s.next++);
  g.flush(d+"/"+nm);
  keep.push_back(nm);
  s.segs=keep;
  wrState(d,s);
  for (auto&x:small) unlink((d+"/"+x).c_str());
}
// What to search: the current commit first, then the tips of all other branches and tags.
struct Want{ vector<string> tip; vector<u32> when; string head()const{return tip[0];} };
static Want wanted(){
  Want w;
  string o=run("rev-list --no-walk=unsorted --timestamp HEAD --branches --remotes --tags 2>/dev/null");
  set<string> seen;
  for (size_t p=0;p<o.size();){
    size_t z=o.find('\n',p),sp=o.find(' ',p);
    string h=o.substr(sp+1,z-sp-1);
    if (seen.insert(h).second){
      w.tip.push_back(h);
      w.when.push_back(strtoul(o.c_str()+p,0,10));
    }
    p=z+1;
  }
  return w;
}
static string orderName(const string&head,const vector<string>&tips){
  u64 h=1469598103934665603ull;
  for (auto&t:tips) if (t!=head) for (u8 c:t) h=(h^c)*1099511628211ull;
  char b[32];
  snprintf(b,32,"-%016llx",(unsigned long long)h);
  return "order-"+head+b;
}
static string revList(const string&d,const string&opts,const string&in){
  string lf=d+"/.revs"+to_string(getpid());
  FILE*f=fopen(lf.c_str(),"w");
  if (!f||fwrite(in.data(),1,in.size(),f)!=in.size()||fclose(f)) say("Can't write to "+d);
  int rc;
  string o=run("rev-list --no-merges "+opts+" --stdin < "+q(lf),&rc);
  unlink(lf.c_str());
  if (rc) say("git couldn't list the commits.");
  return o;
}
// For each stored commit: its position in `git log` order (~0: not reachable any more), its date, and whether
// it is missing from the current branch.
struct Order{ vector<u32> rank,date,other; };
static Order order(const string&d,const State&s,const Want&w){
  Order O;
  string fn=d+"/"+orderName(w.head(),w.tip);
  auto take=[&](const string&f){
    Map m=mp(f,false);
    size_t k=m.n/12;
    if (!m.n||m.n%12||k>s.n) return false;
    auto*a=(const u32*)m.p;
    O.rank.assign(a,a+k);
    O.date.assign(a+k,a+2*k);
    O.other.assign(a+2*k,a+3*k);
    O.rank.resize(s.n,~0u);
    O.date.resize(s.n,0);
    O.other.resize(s.n,0);
    munmap((void*)m.p,m.n);
    return true;
  };  // commits stored after that order was saved can't be part of it
  if (take(fn)){ utimensat(AT_FDCWD,fn.c_str(),0,0); return O; }
  auto save=[&]{
    string tmp=fn+".tmp"+to_string(getpid());
    FILE*f=fopen(tmp.c_str(),"wb");
    if (f){
      bool ok=true;
      for (auto*v:{&O.rank,&O.date,&O.other}) ok&=fwrite(v->data(),4,s.n,f)==s.n;
      if (fclose(f)||!ok||rename(tmp.c_str(),fn.c_str())) unlink(tmp.c_str());
    }
    vector<pair<time_t,string>> old;
    DIR*D=opendir(d.c_str());
    while (auto*e=readdir(D))
      if (!strncmp(e->d_name,"order-",6)){
        struct stat st;
        string x=d+"/"+e->d_name;
        if (!stat(x.c_str(),&st)) old.push_back({st.st_mtime,x});
      }
    closedir(D);
    sort(old.rbegin(),old.rend());
    for (size_t i=4;i<old.size();i++) if (old[i].second!=fn) unlink(old[i].second.c_str());
  };
  {
    // Usual case, new commits in a straight line on top of a saved order: put them in front. Only exact if
    // they are newer than every other tip.
    string o=run("rev-list --parents --timestamp -n 300 "+w.head());
    vector<pair<string,u32>> ch;
    string want=w.head();
    u32 newest=0,least=~0u;
    for (size_t i=1;i<w.when.size();i++) newest=max(newest,w.when[i]);
    for (size_t p=0;p<o.size();){
      size_t e=o.find('\n',p);
      string l=o.substr(p,e-p);
      p=e+1;
      size_t sp=l.find(' ');
      string h=l.substr(sp+1,40);
      if (h!=want||l.size()!=sp+1+40+1+40) break;
      ch.push_back({h,(u32)strtoul(l.c_str(),0,10)});
      least=min(least,ch.back().second);
      if (least<=newest&&w.tip.size()>1) break;
      want=l.substr(sp+42,40);
      string f=d+"/"+orderName(want,vector<string>(w.tip.begin()+1,w.tip.end()));
      if (access(f.c_str(),R_OK)) continue;
      size_t q=p<o.size()?o.find('\n',p):string::npos;
      u32 pd=q==string::npos?0:strtoul(o.c_str()+p,0,10);
      bool tie=q==string::npos;
      for (size_t i=1;i<w.tip.size();i++) tie|=w.tip[i]!=want&&w.when[i]==pd;
      if ((tie&&w.tip.size()>1)||!take(f)) break;
      for (auto&x:O.rank) if (x!=~0u) x+=ch.size();
      map<string,u32> left;
      for (u32 i=0;i<ch.size();i++) left[ch[i].first]=i;
      Map cm=mp(d+"/commits");
      for (u32 i=s.n;i--&&left.size();){
        auto it=left.find(string((const char*)cm.p+40ull*i,40));
        if (it!=left.end()){
          O.rank[i]=it->second;
          O.date[i]=ch[it->second].second;
          O.other[i]=0;
          left.erase(it);
        }
      }
      if (left.size()) die("index is missing a commit");
      save();
      return O;
    }
  }
  O.rank.assign(s.n,~0u);
  O.date.assign(s.n,0);
  O.other.assign(s.n,0);
  Map cm=mp(d+"/commits");
  vector<pair<u64,u32>> ix(s.n);
  auto h16=[](const char*p){
    u64 x=0;
    for (int i=0;i<16;i++) x=x<<4|(p[i]<='9'?p[i]-'0':p[i]-'a'+10);
    return x;
  };
  for (u32 i=0;i<s.n;i++) ix[i]={h16((const char*)cm.p+40ull*i),i};
  sort(ix.begin(),ix.end());
  auto slot=[&](const char*h){
    auto it=lower_bound(ix.begin(),ix.end(),make_pair(h16(h),0u));
    while (it!=ix.end()&&memcmp(cm.p+40ull*it->second,h,40)) ++it;
    if (it==ix.end()) die("index is missing a commit");
    return it->second;
  };
  string in;
  for (auto&t:w.tip) in+=t+"\n";
  string o=revList(d,"--timestamp",in);
  u32 r=0;
  for (const char*p=o.c_str();*p;p=strchr(p,'\n')+1){
    char*e;
    u32 t=strtoul(p,&e,10),i=slot(e+1);
    O.rank[i]=r++;
    O.date[i]=t;
  }
  if (w.tip.size()>1){
    in="^"+in;
    o=revList(d,"",in);
    for (size_t i=0;i<o.size();i+=41) O.other[slot(o.c_str()+i)]=1;
  }
  save();
  return O;
}
static State update(const string&d,const Want&w,int lock){
  string vw=view(d);
  auto ready=[&](State&s){
    s=rdState(d);
    set<string> have(s.tips.begin(),s.tips.end());
    for (auto&t:w.tip) if (!have.count(t)) return false;
    return s.view==vw&&intact(d,s);
  };
  State s;
  if (ready(s)) return s;
  flock(lock,LOCK_EX);
  if (ready(s)) return s;
  bool fresh=s.view!=vw||!intact(d,s);
  if (fresh){ s=State(); s.view=vw; unlink((d+"/state").c_str()); }
  sweep(d,s,fresh);
  if (line(run("rev-parse --show-object-format"))!="sha1")
    say("This repository uses SHA-256 commit IDs, which aren't supported yet.");
  if (!run("config --get extensions.partialClone").empty())
    say("This is a partial clone: some old file contents were never downloaded, so its history can't be indexed. Use a full clone.");
  string in;
  for (auto&t:w.tip) in+=t+"\n";
  for (auto&t:s.tips) in+="^"+t+"\n";
  string o=revList(d,"--ignore-missing",in);
  commits.clear();
  for (size_t i=0;i<o.size();i+=41) commits.push_back(o.substr(i,40));
  if (s.n&&commits.size()){
    set<string> fresh(commits.begin(),commits.end());
    {
      Map cm=mp(d+"/commits");
      for (u32 i=0;i<s.n;i++){
        auto it=fresh.find(string((const char*)cm.p+40ull*i,40));
        if (it!=fresh.end()) fresh.erase(it);
      }
      munmap((void*)cm.p,cm.n);
    }
    erase_if(commits,[&](const string&c){return !fresh.count(c);});
  }  // a branch that came back
  FILE*f;
  if (commits.size()){
    if (!s.n){
      double pk=0;
      string c=run("count-objects -v");
      for (const char*k:{"size-pack: ","size: "}){
        size_t i=c.find(string("\n")+k);
        if (i==string::npos&&c.compare(0,strlen(k),k)==0) i=0;
        else if (i!=string::npos) i++;
        if (i!=string::npos) pk+=strtod(c.c_str()+i+strlen(k),0)/1e3;
      }
      double need=pk*.8+50,have=min(freeMB(d.c_str()),freeMB("/mnt/c"));
      if (have-need<1000)
        say("Not enough disk space: the index could need up to "+to_string((long)need)+" MB and only "
            +to_string((long)have)+" MB is free. At least 1,000 MB must stay free.");
    }
    if (truncate((d+"/commits").c_str(),40ull*s.n)&&s.n) die("commit list");
    f=fopen((d+"/commits").c_str(),s.n?"ab":"wb");
    if (!f) say("Can't write to "+d);
    for (auto&x:commits) fwrite(x.data(),1,40,f);
    if (fflush(f)||fsync(fileno(f))||fclose(f)) say("Can't save the index. Is the disk full?");
    out=d;
    slotBase=s.n;
    segNo=s.next;
    nextChunk=0;
    int W=min<size_t>(max(1u,thread::hardware_concurrency()*3/4),commits.size()/50+1);
    CH=max<size_t>(50,min<size_t>(2000,commits.size()/(W*8)+1));
    atomic<bool> fin{false};
    bool tty=isatty(2),shown=false;
    thread pr([&]{
      for (int i=0;!fin;i++){
        usleep(100000);
        if (i%10==9&&(tty||!shown)){
          if (tty) fprintf(stderr,"\rBuilding the index: %d%% ",(int)(100*gCommits/commits.size()));
          else fputs("Building the index...\n",stderr);
          shown=true;
        }
      }
    });
    vector<thread> t;
    for (int i=0;i<W;i++) t.emplace_back(work,i);
    for (auto&x:t) x.join();
    fin=true;
    pr.join();
    if (tty&&shown) fputs("\rBuilding the index: done\n",stderr);
    if (gCommits!=commits.size()) die("missing commits");
    for (u32 i=s.next;i<(u32)segNo;i++)
      if (!access((d+"/"+sname(i)).c_str(),F_OK)) s.segs.push_back(sname(i));
    /* commits without changes write no segment */ s.next=segNo;
    s.n+=commits.size();
  }
  s.tips=w.tip;
  wrState(d,s);
  compact(d,s);
  return s;
}
