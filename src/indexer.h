#pragma once
#include "segment.h"
#include <thread>
#include <mutex>
#include <unistd.h>
static string repo=".",out;
static u32 slotBase=0;
static const size_t SEGTEXT=64u<<20;
static vector<string> commits;
static atomic<size_t> nextChunk{0};
static size_t CH;
static atomic<int> segNo{0};
// Git must decide what is binary from the content alone, whatever .gitattributes says. Newer versions do with an
// empty attribute source, older ones with --bare in a folder that has no such file (see below).
static const string GIT=
    "GIT_NO_LAZY_FETCH=1 GIT_ATTR_SOURCE=4b825dc642cb6eb9a060e54bf8d69288fbee4904 git -c core.quotePath=false -c diff.renames=true -c diff.renameLimit=1000 -c diff.orderFile=/dev/null -c diff.submodule=short -c diff.relative=false -c i18n.logOutputEncoding=UTF-8 -c log.showRoot=true -c log.showSignature=false ";
static string q(const string&s){
  string r="'";
  for (char c:s) r+= c=='\''?string("'\\''"):string(1,c);
  return r+"'";
}
static string segName(){ char nm[64]; snprintf(nm,64,"/seg%05d",segNo++); return out+nm; }
static void work(int id){
  Seg sg;
  string buf;
  size_t c;
  while ((c=nextChunk++)*CH<commits.size()){
    size_t a=c*CH,b=min(commits.size(),a+CH);
    string lf=out+"/.list"+to_string(id);
    FILE*l=fopen(lf.c_str(),"w");
    if (!l) die("list");
    for (size_t i=a;i<b;i++) fprintf(l,"%s\n",commits[i].c_str());
    fclose(l);
    string cmd=
        "GIT_DIR="
        +q(out.substr(0,out.rfind('/')))
        +" "
        +GIT
        +"-C "
        +q(out)
        +" --bare log --no-walk=unsorted --stdin --format=%x01%H -p -U0 -M --no-color --no-ext-diff --no-textconv --inter-hunk-context=0 --ignore-submodules=none --src-prefix=a/ --dst-prefix=b/ < "
        +q(lf);
    FILE*p=popen(cmd.c_str(),"r");
    if (!p) die("popen");
    setvbuf(p,0,_IOFBF,1<<20);
    char*ln=0;
    size_t cap=0;
    ssize_t n;
    size_t ci=a;
    bool started=false;
    long rem=0,add=0;
    u32 doc=0;
    while ((n=getline(&ln,&cap,p))>0){
      if (ln[n-1]=='\n') n--;
      if (rem>0&&n&&ln[0]=='-'){ sg.line(doc,0,ln+1,n-1); rem--; continue; }
      if (add>0&&n&&ln[0]=='+'){ sg.line(doc,1,ln+1,n-1); add--; continue; }
      if (n&&ln[0]=='\\') continue;
      if (rem||add) die("diff parse error in "+commits[ci]);
      if (n&&ln[0]==1){
        if (started) ci++;
        started=true;
        if (ci>=b||commits[ci].compare(0,string::npos,ln+1,n-1)) die("commit order mismatch");
        gCommits++;
        if (sg.raw>SEGTEXT) sg.flush(segName());
      } else if (n>11&&!memcmp(ln,"diff --git ",11)){
        doc=sg.docCommit.size();
        sg.docCommit.push_back(slotBase+ci);
        sg.paths.append(ln+11,n-11);
        sg.paths+='\n';
      } else if (n>3&&!memcmp(ln,"@@ ",3)){
        long x=1,y=1;
        char*e;
        strtol(ln+4,&e,10);
        if (*e==',') x=strtol(e+1,&e,10);
        strtol(e+2,&e,10);
        if (*e==',') y=strtol(e+1,&e,10);
        rem=x;
        add=y;
      }
    }
    free(ln);
    if (rem||add) die("truncated diff");
    if (pclose(p)) die("git log failed");
    unlink(lf.c_str());
  }
  sg.flush(segName());
}
