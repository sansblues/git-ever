// git ever: was this ever in your code? Instantly finds every commit that added or removed a piece of text.
#include "index.h"
#include <ctime>
#include <fnmatch.h>
static const char*HELP=
    R"(git ever "text"    list every commit that added or removed this exact text

Options:
  --lines               also show the files and the exact lines
  -i                    ignore upper and lower case
  --limit N             show N commits (normally 10)
  --oldest              show the oldest first
  --path PATH           only this file or folder; wildcards work: "*.py"
  --after YYYY-MM-DD    only commits on or after this day
  --before YYYY-MM-DD   only commits before this day

Put -- before text that starts with two dashes: git ever -- "--verbose"

Not searched: binary files, stashes, uncommitted changes, changes made only in
a merge commit, and commits that are no longer on any branch or tag.
)";
// Text that is safe to print in a terminal: no control characters, valid UTF-8.
static string clean(const string&s){
  string o;
  for (size_t i=0;i<s.size();){
    u8 c=s[i],d=i+1<s.size()?s[i+1]:0;
    size_t l=c<0x80?1:c>=0xC2&&c<0xE0?2:c>=0xE0&&c<0xF0?3:c>=0xF0&&c<0xF5?4:0;
    bool ok=l&&i+l<=s.size();
    for (size_t k=1;ok&&k<l;k++) ok=((u8)s[i+k]&0xC0)==0x80;
    if (ok) ok=!(c==0xE0&&d<0xA0)&&!(c==0xED&&d>=0xA0)&&!(c==0xF0&&d<0x90)&&!(c==0xF4&&d>=0x90);
    if (!ok){ o+="\uFFFD"; i++; continue; }
    if (c=='\t') o+="    ";
    else if (c<32||c==127||(c==0xC2&&d<0xA0)) o+='?';
    else o.append(s,i,l);
    i+=l;
  }
  return o;
}
static string day(u32 t){
  time_t x=t;
  tm g;
  localtime_r(&x,&g);
  char b[16];
  strftime(b,16,"%Y-%m-%d",&g);
  return b;
}
static u32 parseDay(const string&s){
  tm g{};
  char*e=strptime(s.c_str(),"%Y-%m-%d",&g);
  if (!e||*e) say("Write dates as YYYY-MM-DD, for example 2019-11-13.");
  g.tm_isdst=-1;
  return (u32)max<time_t>(0,mktime(&g));
}
// A path as typed, seen from the current folder -> seen from the top of the project ("" is everything).
static string fromTop(const string&typed){
  vector<string> v;
  string all=line(run("rev-parse --show-prefix"))+typed+"/",part;
  for (char c:all){
    if (c!='/'){ part+=c; continue; }
    if (part==".."){
      if (v.empty()) say("That path is outside this project.");
      v.pop_back();
    } else if (part.size()&&part!=".") v.push_back(part);
    part="";
  }
  string r;
  for (auto&p:v) r+=(r.size()?"/":"")+p;
  return r;
}
static const char*s(size_t n){ return n==1?"":"s"; }
static size_t letters(const string&t){ return count_if(t.begin(),t.end(),[](char c){ return (c&0xC0)!=0x80; }); }
static string commas(size_t n){
  string t=to_string(n);
  for (int i=(int)t.size()-3;i>0;i-=3) t.insert(i,",");
  return t;
}

// Keep only changes in files under `p`.
static void onlyPath(const Index&x,Found&F,const string&p){
  bool wild=p.find_first_of("*?[")!=string::npos;
  map<u32,int> net;
  vector<Hit> keep;
  for (size_t i=0,j;i<F.hits.size();i=j){
    u64 doc=F.hits[i].doc;
    int t=0;
    for (j=i;j<F.hits.size()&&F.hits[j].doc==doc;j++) t+=F.hits[j].d;
    string f=x.path(doc);
    if (f!=p&&!f.starts_with(p+"/")&&!(wild&&!fnmatch(p.c_str(),f.c_str(),0))) continue;
    net[x.e.commitOf(doc)]+=t;
    keep.insert(keep.end(),F.hits.begin()+i,F.hits.begin()+j);
  }
  F.hits=keep;
  F.ids.clear();
  F.net.clear();
  for (auto&[c,n]:net){ F.ids.push_back(c); F.net.push_back(n); }
}

int main(int c,char**v){
  string text,path;
  bool has=false,raw=false,oldest=false,anyCase=false,lines=false,opts=false;
  size_t limit=10;
  u32 after=0,before=~0u;
  for (int i=1;i<c;i++){
    string a=v[i];
    auto val=[&]{ if (i+1>=c) say(a+" needs a value."); return string(v[++i]); };
    if (raw||a.size()<2||a[0]!='-'||(a[1]!='-'&&a!="-h"&&a!="-i")){
      if (has) say("Give one piece of text. Put it in quotes if it contains spaces.");
      text=a;
      has=true;
    } else if (a=="--") raw=true;
    else if (a=="-h"||a=="--help"){
      fputs(HELP,stdout);
      return 0;
    } else {
      opts=true;
      if (a=="--limit") limit=max(1l,min(10000000l,atol(val().c_str())));
      else if (a=="--oldest") oldest=true;
      else if (a=="--lines") lines=true;
      else if (a=="-i") anyCase=true;
      else if (a=="--path") path=val();
      else if (a=="--after") after=parseDay(val());
      else if (a=="--before") before=parseDay(val());
      else say("Unknown option "+a+". See: git ever -h");
    }
  }
  if (!has){
    if (opts) say("Those options need a text to search for. See: git ever -h");
    fputs(HELP,stdout);
    return 0;
  }
  if (text.empty()||text.find('\n')!=string::npos)
    say("Give one line of text to search for. For longer code, use its most distinctive line.");
  if (path.size()) path=fromTop(path);
  auto x=openIndex();
  Found F=x->e.search(text,anyCase);
  if (path.size()) onlyPath(*x,F,path);  // positions, newest first
  vector<u32> all;
  for (u32 p:F.ids) if (x->date[p]>=after&&x->date[p]<before) all.push_back(p);
  string where=string(after||before!=~0u?" in that period":"")+(path.size()?" under "+clean(path):"");
  if (all.empty()){
    printf("No commit added or removed this %stext%s.%s\n",anyCase?"":"exact ",where.c_str(),anyCase?""
        :" To ignore upper and lower case, add -i");
    return 0;
  }
  vector<u32> shown(all.begin(),all.begin()+min(limit,all.size()));
  if (oldest) shown.assign(all.rbegin(),all.rbegin()+min(limit,all.size()));
  bool color=isatty(1)&&!getenv("NO_COLOR");
  auto paint=[&](const char*code,const string&t){ return color?string("\033[")+code+"m"+t+"\033[0m":t; };
  auto who=x->details(shown);
  for (auto&w:who){ w.author=clean(w.author); w.title=clean(w.title); }
  size_t idWidth=0,nameWidth=0;
  for (auto&w:who){
    idWidth=max(idWidth,w.id.size());
    nameWidth=max(nameWidth,min<size_t>(20,letters(w.author)));
  }
  vector<Change> C;
  if (lines) C=x->changes(text,anyCase,F,shown);
  for (size_t i=0;i<shown.size();i++){
    u32 p=shown[i];
    auto&w=who[i];
    int n=F.net[lower_bound(F.ids.begin(),F.ids.end(),p)-F.ids.begin()];
    string row=paint("33",w.id)+string(idWidth-w.id.size()+2,' ')+day(x->date[p])+"  "
        +paint(n>0?"32":n<0?"31":"2",n>0?"added  ":n<0?"removed":"moved  ")+"  "+w.author
        +string(nameWidth-min(nameWidth,letters(w.author))+2,' ')+paint("1",w.title)
        +(x->other[p]?" (not on this branch)":"");
    printf("%s%s\n",lines&&i?"\n":"",row.c_str());
    if (!lines) continue;
    for (auto&f:C[i].file){
      printf("  %s\n",clean(f.path).c_str());
      for (auto&l:f.lines){
        size_t a=min(l.text.find_first_not_of(" \t"),l.text.size());
        puts(("    "+paint(l.add?"32":"31",(l.add?"+ ":"- ")+clean(l.text.substr(a)))).c_str());
      }
      if (f.n>f.lines.size())
        printf("    and %zu more matching line%s\n",f.n-f.lines.size(),s(f.n-f.lines.size()));
    }
    if (C[i].files>C[i].file.size())
      printf("  and %zu more file%s\n",C[i].files-C[i].file.size(),s(C[i].files-C[i].file.size()));
  }
  if (all.size()>shown.size()){  // not part of the list, so it stays out of pipes
    fflush(stdout);
    fprintf(stderr,"\nShowing the %s %s of %s. To see more, use --limit\n",oldest?"oldest":"newest",
        commas(shown.size()).c_str(),commas(all.size()).c_str());
  }
}
