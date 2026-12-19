# changes.py <git repository> <scratch folder, deleted first>
# Change a repository's history in awkward ways and compare ever with real git (same commits, same order) after every step.
import os,random,re,shutil,signal,subprocess as sp,sys,time
from concurrent.futures import ThreadPoolExecutor
os.environ.update(GIT_CONFIG_COUNT='1',GIT_CONFIG_KEY_0='core.abbrev',GIT_CONFIG_VALUE_0='12') # commits are compared by their first 12 characters
SRC,D=os.path.abspath(sys.argv[1]),sys.argv[2]; EVER=os.path.abspath('git-ever'); ex=ThreadPoolExecutor(12); tot=0; rnd=random.Random(5)
E=dict(os.environ,GIT_AUTHOR_NAME='T',GIT_AUTHOR_EMAIL='t@example.com',GIT_COMMITTER_NAME='T',GIT_COMMITTER_EMAIL='t@example.com')
def git(*a,inp=None,env=None,**k): return sp.run(['git','-C',D,*a],env=env or E,input=inp,stdout=sp.PIPE,stderr=sp.PIPE,check=True,**k).stdout
REFS=('HEAD','--branches','--remotes','--tags')
ROW=rb'[0-9a-f]{12}  \d{4}-\d\d-\d\d  added    .*\n' # one commit, one line
def oracle(q,*x):
    names='--name-only' in x; o=git('-c','diff.renames=true','-c','color.ui=false','-c','log.showSignature=false','-c','core.quotePath=false','log','-S'+q,'--format=%x01%H','--no-textconv','--no-ext-diff','--no-color',*x,*([] if names else ['--numstat']),*REFS,env=dict(E,GIT_ATTR_SOURCE='4b825dc642cb6eb9a060e54bf8d69288fbee4904')).decode(errors='surrogateescape')
    return o if names else ''.join('\x01'+c.split('\n')[0]+'\n' for c in o.split('\x01')[1:] if any(l and not l.startswith('-\t-\t') for l in c.split('\n')[1:]))
def ever(q,*x,env=None):
    r=sp.run([EVER,'--limit','1000000',*x,'--',q],cwd=D,stdout=sp.PIPE,stderr=sp.PIPE); 
    if r.returncode: print('EVER FAILED',q,x,r.stderr.decode()); sys.exit(1)
    return re.findall(r'^([0-9a-f]{12})  \d{4}-\d\d-\d\d  (?:added  |removed|moved  )  ',r.stdout.decode(errors='replace'),re.M)
Q=['strbuf_detach(','if','sha1_to_hex(','{','return -1;','die("','struct commit','é','TODO','\t\tfree(','no_such_zz','#include "cache.h"']
def check(name,qs=Q):
    global tot; t=time.time(); ever(qs[0]); up=time.time()-t; G=list(ex.map(oracle,qs)); H=list(ex.map(ever,qs))
    for q,g,h in zip(qs,G,H):
        g=[x[:12] for x in re.findall('\x01([0-9a-f]{40})',g)]; tot+=1
        if g!=h: print(f'MISMATCH after {name!r}: {q!r} git {len(g)} ever {len(h)} same set {set(g)==set(h)} missing {[x for x in g if x not in h][:3]} extra {[x for x in h if x not in g][:3]}'); sys.exit(1)
    for q in [q for q in qs if q.isascii()][:4]: # ignoring case
        g=[x[:12] for x in re.findall('\x01([0-9a-f]{40})',oracle(q.swapcase(),'-i'))]; h=ever(q.upper(),'-i'); tot+=1; assert g==h,('-i',name,q,len(g),len(h))
    r=sp.run([EVER,'--limit','1000000','--',qs[0]],cwd=D,stdout=sp.PIPE).stdout.decode(errors='replace'); off={x[:12] for x in git('rev-list','--no-merges',*REFS[1:],'^HEAD').decode().split()}
    for h,l in re.findall(r'^([0-9a-f]{12})  \d{4}-\d\d-\d\d  (?:added  |removed|moved  )  (.*)',r,re.M): assert l.endswith('(not on this branch)')==(h in off),('label',name,h)
    print(f'ok  {name:58s} {len(qs)} searches, first one incl. index update {up*1e3:.0f} ms',flush=True)
shutil.rmtree(D,ignore_errors=True); sp.run(['git','clone','-q','-n','--shared','--no-tags',SRC,D],check=True); fp=git('rev-list','--first-parent','HEAD').decode().split(); base=len(fp)-4000; main=git('branch','--show-current').decode().strip()
git('checkout','-q','-B','work',fp[base]); git('branch','-D',main); git('remote','remove','origin')
for k,v in {'diff.noprefix':'true','color.ui':'always','diff.context':'5','diff.interHunkContext':'5','diff.algorithm':'patience','log.decorate':'full','diff.renames':'copies','core.quotePath':'true','diff.external':'/bin/false','log.date':'relative','diff.colorMoved':'zebra'}.items(): git('config',k,v)
check('first index, with hostile git settings')
p=sp.Popen([EVER,'x'],cwd=D,stdout=sp.DEVNULL,stderr=sp.DEVNULL); p.wait()
for i in range(1,31): git('reset','-q','--soft',fp[base-i]); check(f'one step forward ({i})',[rnd.choice(Q)]) if i%10 else check(f'one step forward ({i}, small updates get merged)')
git('reset','-q','--hard',fp[base-500]); p=sp.Popen([EVER,'x'],cwd=D,stdout=sp.DEVNULL,stderr=sp.DEVNULL); time.sleep(.12); p.send_signal(signal.SIGKILL); p.wait(); check('470 steps forward, indexing killed halfway')
git('reset','-q','--hard',fp[base-200]); check('back in time by 300 steps')
def w(n,b): os.makedirs(os.path.dirname(os.path.join(D,n)) or D,exist_ok=True); open(os.path.join(D,n),'wb').write(b)
def commit(m): git('add','-A'); git('commit','-q','--allow-empty','-m',m)
git('checkout','-q','-b','odd'); w('a file.txt',b'alpha_zz one\nalpha_zz two\r\nlast alpha_zz no newline'); w('d/\xc3\xa9t\xc3\xa9.c'.encode('latin1').decode('utf-8'),b'alpha_zz\tcaf\xc3\xa9\n'); w('q"uote.c',b'alpha_zz\n'); w('bin.dat',bytes(range(256))*40+b'alpha_zz\0alpha_zz\n'+bytes(range(256))); w('empty',b''); commit('odd names, binary file, no final newline')
w('diff.txt',b'diff --git a/x b/y\n@@ -1 +1 @@\n--- a/alpha_zz\n+++ b/alpha_zz\n\\ No newline alpha_zz\n\x01'+b'0'*40+b'\n'); commit('text that looks like a diff'); git('mv','a file.txt','b file.txt'); commit('pure rename'); git('mv','b file.txt','c.txt'); w('c.txt',b'alpha_zz one\nalpha_zz two\r\nlast alpha_zz\nalpha_zz extra\n'); commit('rename and edit'); os.remove(D+'/q"uote.c'); commit('delete'); w('bin.dat',b'\0\1alpha_zz'); commit('binary shrinks')
w('long.txt',b'x'*300000+b'alpha_zz'+b'y'*300000+b'\n'); w('bad.txt',b'\xff\xfealpha_zz\xc3\x28\x1b[31m\n'); commit('very long line, invalid text, escape codes')
O=['alpha_zz','alpha_zz one','--- a/alpha_zz','alpha_zz\tcafé','\\ No newline','diff --git a/x','aaaa','xx','if']; check('odd files and names',O)
git('commit','-q','--amend','-m','amended'); check('amended commit',O); git('checkout','-q','work'); check('switch branch',Q+O[:2]); git('merge','-q','--no-ff','-m','merge odd','odd'); check('merge commit',Q+O[:3])
git('checkout','-q','odd'); git('rebase','-q','--onto','HEAD~4','HEAD~2'); check('rebase that drops commits',O); git('checkout','-q','--orphan','fresh'); git('rm','-rfq','--cached','.'); w('only.c',b'alpha_zz lonely\n'); git('add','only.c'); git('commit','-q','-m','unrelated start'); check('unrelated history (1 commit)',O)
git('checkout','-qf','work'); git('reflog','expire','--expire=now','--all'); git('branch','-D','fresh'); git('gc','-q','--prune=now'); w('z.c',b'alpha_zz after gc\n'); git('add','z.c'); git('commit','-q','-m','after gc'); check('old commits deleted by git gc',Q+O[:2])
w('z.c',b'alpha_zz after gc\nbeta_zz\n'); git('add','z.c'); git('commit','-q','-m','parallel'); R=list(ex.map(ever,['beta_zz']*8)); assert all(len(r)==1 for r in R),R; print('ok  8 searches at the same time right after a commit')
commit('empty 1'); check('commit that changes nothing',O[:4]); commit('empty 2'); assert not git('diff','HEAD~','HEAD'); check('really empty commit',O[:4]); commit('empty 3'); check('second really empty commit',O[:4]); commit('empty 4'); w('z.c',b'alpha_zz again\n'); git('add','z.c'); git('commit','-q','-m','after empty'); check('more empty commits, then a real one',O[:4]); X=D+'/.git/git-ever/'
sg=sorted(f for f in os.listdir(X) if f.startswith('seg')); os.remove(X+sg[0]); check('index file deleted',Q+O[:2]); os.truncate(X+'commits',100); check('index file cut short',Q+O[:2]); os.remove(X+'state'); check('index state lost',Q[:4])
r=git('rev-list','--no-merges','HEAD').decode().split(); git('replace',r[30],r[60]); check('a commit replaced (git replace)',Q); git('replace','-d',r[30]); check('replacement undone',Q)
F=D; D=SH=F+'-sh'; shutil.rmtree(D,ignore_errors=True); sp.run(['git','clone','-q','--bare','--depth','40','--single-branch','-b','work','file://'+F,D],check=True); check('shallow copy (40 deep)',Q+O[:2]); git('fetch','-q','--unshallow'); check('rest of the history downloaded later',Q+O[:2])
shutil.rmtree(D); sp.run(['git','init','-q',D],check=True); r=sp.run([EVER,'x'],cwd=D,stderr=sp.PIPE); assert r.returncode==1 and b'no commits yet' in r.stderr; git('commit','-q','--allow-empty','-m','only'); check('only one empty commit exists',O[:3]); shutil.rmtree(D); D=F
W=D+'-wt'; shutil.rmtree(W,ignore_errors=True); git('worktree','add','-q',W,'odd'); r=sp.run([EVER,'--','alpha_zz'],cwd=W,stdout=sp.PIPE,check=True).stdout.decode(); assert re.search(r'after gc \(not on this branch\)',r); print('ok  second worktree labels what is on the other branch')
for q,pth in [('if','builtin-log.c'),('die("','Documentation'),('strbuf_detach(','builtin-apply.c'),('return','t'),('alpha_zz','d'),('{','*.h'),('if','./compat/')]: # path filter against git's own list of changed files
    want=[]; P=pth.strip('./') if pth.startswith('./') else pth
    for part in oracle(q,'--name-only').split('\x01')[1:]:
        h,*f=[x for x in part.split('\n') if x]; import fnmatch
        if any(x==P or x.startswith(P+'/') or ('*' in P and fnmatch.fnmatchcase(x,P)) for x in f): want.append(h[:12])
    g=ever(q,'--path',pth); tot+=1; assert want==g,('path',q,pth,len(want),len(g))
P=dict(E,PATH=os.path.dirname(EVER)+':'+E['PATH'])
for sub,typed,top in [('Documentation','.','Documentation'),('Documentation','../builtin-log.c','builtin-log.c'),('t','./t4013/','t/t4013')]: # like git: paths are seen from the current folder
    r=sp.run(['git','-C',D+'/'+sub,'ever','--limit','1000000','--path',typed,'--','if'],env=P,stdout=sp.PIPE,check=True).stdout.decode(errors='replace'); g=re.findall(r'^([0-9a-f]{12})  \d{4}-\d\d-\d\d  (?:added  |removed|moved  )  ',r,re.M); assert g and g==ever('if','--path',top),(sub,typed,len(g)); tot+=1
print('ok  path filter agrees with git, 10 searches, also from a subfolder as "git ever"'); dates=dict(l.split() for l in git('log','--no-merges','--format=%H %ct',*REFS).decode().split('\n') if l)
import calendar
ds=sorted(int(x) for x in dates.values()); DA,DB=[time.strftime('%Y-%m-%d',time.localtime(ds[int(len(ds)*k)])) for k in (.3,.7)]; A,B=[int(time.mktime(time.strptime(x,'%Y-%m-%d'))) for x in (DA,DB)]; g=[x[:12] for x in re.findall('\x01([0-9a-f]{40})',oracle('if')) if A<=int(dates[x])<B]; h=ever('if','--after',DA,'--before',DB); assert g and g==h,('dates',DA,DB,len(g),len(h)); assert ever('if','--oldest')==ever('if')[::-1]; tot+=2; print(f'ok  date filter ({DA} to {DB}, {len(g)} commits) and oldest-first')
# Once git has seen a submodule, it may read a file from the working folder instead of the history. With filters such as Git LFS the two differ.
L=D+'-filter'; shutil.rmtree(L,ignore_errors=True); sp.run(['git','init','-q',L],check=True); lg=lambda *a: sp.run(['git','-C',L,*a],env=E,stdout=sp.PIPE,stderr=sp.DEVNULL).stdout
lg('config','filter.f.clean','sed s/working_text/history_text/'); lg('config','filter.f.smudge','sed s/history_text/working_text/'); open(L+'/.gitattributes','w').write('*.big filter=f\n'); open(L+'/a.big','w').write('working_text\n'); lg('add','.')
lg('update-index','--add','--cacheinfo',f'160000,{1:040x},sub'); lg('commit','-qm','both'); time.sleep(1.2); os.utime(L+'/a.big'); time.sleep(1.2); lg('update-index','-q','--refresh'); assert lg('show','HEAD:a.big')==b'history_text\n'
for t,n in [('working_text',rb'No commit'),('history_text',ROW)]: r=sp.run([EVER,'--',t],cwd=L,stdout=sp.PIPE,check=True).stdout; assert re.match(n,r),r
shutil.rmtree(L); print('ok  text comes from the history, never from the working folder')
M=D+'-super'; shutil.rmtree(M,ignore_errors=True); sp.run(['git','init','-q',M],check=True); sp.run(['git','init','-q',M+'/src'],check=True); open(M+'/src/f','w').write('inside_sub\n'); sg=lambda d,*a: sp.run(['git','-C',d,'-c','protocol.file.allow=always',*a],env=E,stdout=sp.DEVNULL,stderr=sp.DEVNULL,check=True)
sg(M+'/src','add','.'); sg(M+'/src','commit','-qm','s'); sg(M,'submodule','add',M+'/src','mod'); r=sp.run([EVER,'inside_sub'],cwd=M+'/mod',stdout=sp.PIPE,check=True).stdout; assert re.fullmatch(ROW,r),r; shutil.rmtree(M); print('ok  inside a submodule')
out=sp.run([EVER,'--','alpha_zz'],cwd=D,stdout=sp.PIPE).stdout; out.decode('utf-8'); assert not re.search(rb'[\x00-\x09\x0b-\x1f\x7f]',out); print('ok  output is clean text, no escape codes')
r=sp.run([EVER,'--limit','1000000','--lines','--','alpha_zz'],cwd=D,stdout=sp.PIPE,check=True).stdout.decode(); seen=[]; n=0
flat=lambda l: re.sub(r'\s+',' ',l).strip()
for part in re.split(r'^(?=[0-9a-f]{12}  )',r,flags=re.M)[1:]: # every line shown is in git's own diff of that commit; unprintable characters and cut-off ends may differ
    h=part[:12]; seen.append(h); diff=[flat(l[0]+' '+l[1:]) for l in git('show','--format=','--no-ext-diff','--no-color','-U0','-a',h).decode(errors='replace').split('\n') if l[:1] in ('+','-')]; L=[l[4:] for l in part.split('\n') if re.match(r'    [+-] ',l)]; assert L,h
    for l in L: want='.*'.join(re.escape(flat(x)) for x in re.split('[\ufffd?\u2026]+',l)); assert 'alpha_zz' in l and any(re.match(want,d,re.S) for d in diff),(h,l[:200]); n+=1
assert seen==ever('alpha_zz') and len(seen)>5; print(f'ok  --lines shows {n} exact lines of {len(seen)} commits')
r=sp.run([EVER,'if'],cwd=D,stdout=sp.PIPE,stderr=sp.PIPE); assert len(r.stdout.splitlines())==10 and f'newest 10 of {len(ever("if")):,}.' in r.stderr.decode(),r
for a,m in [(['a\nb'],'one line'),(['--limit','3'],'need a text'),([''],'one line'),(['a','b'],'one piece'),(['--bogus','x'],'Unknown option'),(['--after','junk','x'],'YYYY-MM-DD')]: r=sp.run([EVER,*a],cwd=D,stdout=sp.PIPE,stderr=sp.PIPE); assert r.returncode==1 and m in r.stderr.decode(),(a,r)
r=sp.run([EVER],cwd='/',stdout=sp.PIPE,check=True); assert b'--limit' in r.stdout
r=sp.run([EVER,'x'],cwd='/',stderr=sp.PIPE); assert r.returncode==1 and b"isn't a git project" in r.stderr
assert git('status','--porcelain','--untracked-files=no')==b'' ; print(f'ALL OK: {tot} searches matched git exactly, in the same order')
