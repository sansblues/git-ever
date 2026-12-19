# Compare git ever with real git on random text.
# random_compare.py real <git dir> <work dir> <searches> <jobs> [skip first]
# random_compare.py made <work dir> <seed> <jobs>
import os,random,re,shutil,subprocess as sp,sys,time
from concurrent.futures import ThreadPoolExecutor
os.environ.update(GIT_CONFIG_COUNT='1',GIT_CONFIG_KEY_0='core.abbrev',GIT_CONFIG_VALUE_0='12') # commits are compared by their first 12 characters
EVER=os.path.abspath('git-ever'); E=dict(os.environ,GIT_AUTHOR_NAME='T',GIT_AUTHOR_EMAIL='t@example.com',GIT_COMMITTER_NAME='T',GIT_COMMITTER_EMAIL='t@example.com',GIT_ALLOW_PROTOCOL='file')
def room():
    m={l.split(':')[0]:int(l.split()[1]) for l in open('/proc/meminfo')} if os.path.exists('/proc/meminfo') else {'MemAvailable':9e9}
    if min(shutil.disk_usage(x).free for x in ('/','/mnt/c') if os.path.exists(x))<1000e6 or m['MemAvailable']<1500000: print('STOPPED: disk or memory is nearly full',flush=True); os._exit(3)
def git(*a,check=True,env=None,**k):
    r=sp.run(['git','-C',D,*a],env=env or E,stdout=sp.PIPE,stderr=sp.PIPE,**k)
    if check and r.returncode: raise SystemExit(f'git {a} failed: {r.stderr.decode(errors="replace")[:500]}')
    return r.stdout
REFS=('HEAD','--branches','--remotes','--tags')
anycase=lambda q: q.isascii() and len(q)%2==0 # ignore case for half of the searches
def both(q):
    room(); i=['-i'] if anycase(q) else []; o=git('-C','/','--git-dir',os.path.abspath(D+'/.git' if os.path.isdir(D+'/.git') else D),'--bare','log',*i,*REFS,b'-S'+q,'--format=%x01%H','--numstat','--no-textconv','--no-ext-diff',env=dict(E,LC_ALL='C',GIT_INDEX_FILE='/nonexistent',GIT_ATTR_SOURCE='4b825dc642cb6eb9a060e54bf8d69288fbee4904'))
    g=[c[:12].decode() for c in o.split(b'\x01')[1:] if any(l and not l.startswith(b'-\t-\t') for l in c.split(b'\n')[1:])] # all but matches in binary files
    r=sp.run([EVER,'--limit','1000000',*i,'--',q],cwd=D,stdout=sp.PIPE,stderr=sp.PIPE)
    if r.returncode: return q,g,['ERROR '+r.stderr.decode(errors='replace')]
    h=re.findall(r'^([0-9a-f]{12})  (\d{4}-\d\d-\d\d)  (?:added  |removed|moved  )  .*?( \(not on this branch\))?$',r.stdout.decode(errors='replace'),re.M)
    if any(d!=time.strftime('%Y-%m-%d',time.localtime(DATE[c])) for c,d,o in h if c in DATE): return q,g,['WRONG DATE']
    if any((c in OFF)!=bool(o) for c,d,o in h): return q,g,['WRONG BRANCH LABEL']
    return q,g,[c for c,d,o in h]
def compare(qs,j,name):
    global DATE,OFF
    sp.run([EVER,'foo'],cwd=D,stdout=sp.DEVNULL,check=True); bad=0; n=0; hit=0
    DATE={l.split()[0][:12]:int(l.split()[1]) for l in git('log','--no-merges','--format=%H %ct',*REFS).decode().splitlines()}; OFF={x[:12] for x in git('rev-list','--no-merges',*REFS[1:],'^HEAD').decode().split()}
    with ThreadPoolExecutor(j) as ex:
        for q,g,h in ex.map(both,qs):
            n+=1; hit+=len(g)
            if mode=='real': print(f'{n} compared, {bad+(g!=h)} different, {len(g)} commits: {q!r}',flush=True)
            if g!=h: bad+=1; print(f'MISMATCH {name} {q!r}: git {len(g)} ever {len(h)}; missing {[x for x in g if x not in h][:3]} extra {[x for x in h if x not in g][:3]}',flush=True)
    return n,bad,hit
mode=sys.argv[1]
if mode=='real':
    src,D,N,J=os.path.abspath(sys.argv[2]),sys.argv[3],int(sys.argv[4]),int(sys.argv[5]); os.path.isdir(D) or sp.run(['git','clone','-q','--shared','--bare',src,D],check=True); skip=int((sys.argv+[0])[6]) if len(sys.argv)>6 else 0; R=random.Random(11); cs=git('rev-list','--no-merges','HEAD').split(); Q=set()
    while len(Q)<N:
        L=[l[1:] for l in git('show','-U0','-a','--format=',R.choice(cs)).split(b'\n') if l[:1] in b'+-' and l[:3] not in(b'+++',b'---') and len(l)>3]
        if not L: continue
        l=R.choice(L); k=R.choice([2,3,4,6,10,20,40,80]); i=R.randrange(max(1,len(l)-k+1)); q=l[i:i+k]
        if q and b'\0' not in q: Q.add(q)
    n,b,h=compare(sorted(Q)[skip:],J,'real'); print(f'REAL: {n-b}/{n} random pieces of git history identical, {h} commits listed')
else:
    D,seed,J=sys.argv[2],int(sys.argv[3]),int(sys.argv[4]); R=random.Random(seed); shutil.rmtree(D,ignore_errors=True); os.makedirs(D); git('init','-q','-b','main'); git('config','core.autocrlf','false'); git('config','gc.auto','0'); git('config','commit.gpgsign','false')
    W=[b'foo',b'Foo',b'foofoo',b'aa',b'aaa',b'\tx = 1;',b'  ',b'caf\xc3\xa9',b'\xff\xfe',b'}',b'{',b'+',b'-',b'--- a/f',b'+++ b/f',b'@@ -1 +1 @@',b'\\ No newline at end of file',b'diff --git a/a b/b',b'\x01',b'\r',b'\x0c',b'\x1b[0m',b'\xe2\x80\xa8',b'\xf0\x9f\x98\x80',b'Binary files',b'Subproject commit']
    line=lambda: b' '.join(R.choice(W) for _ in range(R.randrange(0,6))); tot=bad=hits=0; clock=1.1e9; br=['main']
    def body(): x=R.choice([b'\n',b'\n',b'\r\n']).join(line() for _ in range(R.choice([0,1,3,20,60]))); x+=b'\n' if R.random()<.7 else b''; return x+(b'\0'+bytes(R.randrange(256) for _ in range(50)) if R.random()<.08 else b'')
    files=lambda:[f for f in git('ls-files','-z').decode('utf8','surrogateescape').split('\0') if f and (os.path.isfile(D+'/'+f) or os.path.islink(D+'/'+f))]
    def put(f,b):
        p=D+'/'+f
        if os.path.isdir(p) and not os.path.islink(p): return
        try: os.makedirs(os.path.dirname(p),exist_ok=True)
        except (FileExistsError,NotADirectoryError): return
        if os.path.lexists(p): os.remove(p)
        open(p,'wb').write(b)
    for step in range(1,601):
        for _ in range(R.choice([1,1,2,4])):
            F=files(); o=R.random(); nm=R.choice(['a','b','A','dir/a','dir/sub/b','sp ace','tab\tname','q"uote','ünï','-dash','new\nline','x.c','x.bin','trail '])+R.choice(['','','1','2'])
            if o<.3 or not F: put(nm,body())
            elif o<.6:
                f=R.choice(F); p=D+'/'+f
                if os.path.islink(p): continue
                L=open(p,'rb').read().split(b'\n'); i=R.randrange(len(L)); L[i:i+R.randrange(3)]=[line() for _ in range(R.randrange(3))]; put(f,b'\n'.join(L))
            elif o<.7: git('rm','-qf','--',R.choice(F),check=False)
            elif o<.82: git('mv','-k','--',R.choice(F),nm+'r',check=False)
            elif o<.88:
                f=R.choice(F); p=D+'/'+f
                if not os.path.islink(p): put(nm+'c',open(p,'rb').read())
            elif o<.92:
                p=D+'/'+nm+'l'
                if not os.path.lexists(p) and os.path.isdir(os.path.dirname(p)): os.symlink(R.choice(['foo','aa foo','café']),p)
            elif o<.95:
                p=D+'/'+R.choice(F)
                if not os.path.islink(p): os.chmod(p,R.choice([0o644,0o755]))
            elif o<.97: put('.gitattributes',R.choice([b'* text=auto\n',b'*.c -diff\n',b'a binary\n',b'*.c diff=cpp\n* -text\n',b'* diff=odd\n']))
            else: git('add','-A'); git('update-index','--add','--cacheinfo','160000,%040x,submod'%R.getrandbits(160),check=False)
        git('add','-A','--',':!submod',check=False); clock+=R.choice([0,1,60,-5000,90000]); E['GIT_COMMITTER_DATE']=E['GIT_AUTHOR_DATE']=f'{int(clock)} +0000'; git('commit','-q','--allow-empty','-m','s'); o=R.random()
        if o<.05: b=f'b{step}'; git('checkout','-q','-f','-b',b,check=False); br.append(b)
        elif o<.11: git('checkout','-q','-f',R.choice(br),check=False); git('clean','-fdq')
        elif o<.16: git('merge','-q','-X',R.choice(['ours','theirs']),'--no-edit',R.choice(br),check=False); git('add','-A',check=False); git('commit','-q','--allow-empty','-m','m',check=False); git('ls-files','-u') and git('reset','-q','--hard')
        elif o<.18: git('commit','-q','--amend','--allow-empty','-m','am')
        elif o<.19: git('reset','-q','--hard','HEAD~3',check=False); git('clean','-fdq')
        elif o<.22: git('tag',f't{step}')
        elif o<.24: git('branch','-D',R.choice(br),check=False)
        elif o<.25: git('checkout','-q','-f','--detach',check=False)
        if step>=40 and step%40<3:
            Q=set(W)-{b'\0'}
            Q=set(R.sample(sorted(Q),8)) if step%40 else Q
            while len(Q)<(45 if step%40==0 else 12): l=line(); i=R.randrange(len(l)+1); q=l[i:i+R.choice([1,2,3,5,9])]; Q|={q} if q else set()
            n,b,h=compare(sorted(Q),J,f'seed {seed} step {step}'); tot+=n; bad+=b; hits+=h
            if bad>6: break
    print(f"MADE seed {seed}: {tot-bad}/{tot} identical, {hits} commits listed, {git('rev-list','--count','--all').decode().strip()} commits, {git('rev-list','--merges','--count','--all').decode().strip()} merges")
    if not bad: shutil.rmtree(D)
sys.exit(1 if bad else 0) if mode=='made' else sys.exit(1 if b else 0)
