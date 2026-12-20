# Makes a random project, keeps changing its history, and checks that git ever finds exactly what git finds.
#   python3 test/random_history.py <folder for the project, deleted first> <seed>
import os
import random
import sys
from concurrent.futures import ThreadPoolExecutor

from project import Project

folder, seed = sys.argv[1], int(sys.argv[2])
random.seed(seed)
project = Project(folder)
git = project.git
branches = ["main"]
clock = 1_100_000_000

# Pieces of text that could confuse a search, or a program that reads the output of git.
WORDS = [
    b"foo", b"Foo", b"foofoo", b"aa", b"aaa", b"\tx = 1;", b"  ", b"{", b"}", b"+", b"-", b"caf\xc3\xa9", b"\xff\xfe",
    b"--- a/f", b"+++ b/f", b"@@ -1 +1 @@", b"\\ No newline at end of file", b"diff --git a/a b/b", b"Binary files",
    b"\x01", b"\r", b"\x0c", b"\x1b[0m", b"\xe2\x80\xa8", b"\xf0\x9f\x98\x80", b"Subproject commit",
]
NAMES = ["a", "b", "A", "dir/a", "dir/sub/b", "sp ace", "tab\tname", 'q"uote', "ünï", "-dash", "new\nline", "x.c", "end "]


def random_line():
    return b" ".join(random.choice(WORDS) for _ in range(random.randrange(6)))


def random_content():
    content = random.choice([b"\n", b"\n", b"\r\n"]).join(random_line() for _ in range(random.choice([0, 1, 3, 20, 60])))
    if random.random() < 0.7:
        content += b"\n"
    if random.random() < 0.08:
        content += b"\0 this makes it a binary file"
    return content


def random_text():
    line = random_line()
    start = random.randrange(len(line) + 1)
    return line[start:start + random.choice([1, 2, 3, 5, 9])] or random.choice(WORDS)


def change_a_file():
    files = [f for f in git("ls-files", "-z").decode().split("\0") if os.path.isfile(os.path.join(folder, f))]
    name = random.choice(NAMES) + random.choice(["", "", "1", "2"])
    action = random.choice(["new", "new", "edit", "edit", "edit", "delete", "rename", "copy", "link", "mode", "settings", "submodule"])
    if action == "settings":
        project.write(".gitattributes", random.choice(["* text=auto\n", "*.c -diff\n", "a binary\n", "* diff=odd\n"]))
    elif action == "submodule":
        git("update-index", "--add", "--cacheinfo", f"160000,{random.getrandbits(160):040x},submodule")
    elif action == "link":
        if not os.path.lexists(os.path.join(folder, "link")):
            os.symlink(random.choice(WORDS[:3]), os.path.join(folder, "link"))
    elif action == "new" or not files:
        project.write(name, random_content())
    else:
        file = random.choice(files)
        path = os.path.join(folder, file)
        with open(path, "rb") as opened:
            content = opened.read()
        if action == "edit":
            lines = content.split(b"\n")
            start = random.randrange(len(lines))
            lines[start:start + random.randrange(3)] = [random_line() for _ in range(random.randrange(3))]
            project.write(file, b"\n".join(lines))
        elif action == "delete":
            os.remove(path)
        elif action == "rename":
            git("mv", "-k", "--", file, name + " renamed")
        elif action == "copy":
            project.write(name + " copy", content)
        elif action == "mode":
            os.chmod(path, random.choice([0o644, 0o755]))


def commit():
    global clock
    clock += random.choice([0, 1, 60, 90_000, -5_000])  # some computers have a wrong clock
    git("add", "-A", "--", ":!submodule")
    git("commit", "-q", "--allow-empty", "-m", "change", GIT_COMMITTER_DATE=f"{clock} +0000")


def change_the_history():
    action = random.choice(["branch", "switch", "switch", "merge", "merge", "amend", "undo", "rebase", "tag", "delete", "detach",
                            "clean up", "replace"])
    other = random.choice(branches)
    if action == "branch":
        branches.append(f"branch{len(branches)}")
        git("checkout", "-q", "-b", branches[-1])
    elif action == "switch":
        git("checkout", "-q", "-f", other, may_fail=True)
    elif action == "merge":
        git("merge", "-q", "-X", "theirs", "--no-edit", other, may_fail=True)
        git("merge", "--abort", may_fail=True)
    elif action == "amend":
        git("commit", "-q", "--amend", "--allow-empty", "-m", "amended")
    elif action == "undo":
        git("reset", "-q", "--hard", "HEAD~3", may_fail=True)
    elif action == "rebase":
        git("rebase", "-q", "--onto", "HEAD~4", "HEAD~2", may_fail=True)
        git("rebase", "--abort", may_fail=True)
    elif action == "tag":
        git("tag", "-f", f"tag{random.randrange(9)}")
    elif action == "delete":
        git("branch", "-D", other, may_fail=True)
    elif action == "detach":
        git("checkout", "-q", "--detach")
    elif action == "clean up":  # really deletes commits that aren't on any branch or tag
        git("reflog", "expire", "--expire=now", "--all")
        git("gc", "-q", "--prune=now")
    elif action == "replace":
        commits = git("rev-list", "--topo-order", "--no-merges", "HEAD").decode().split()
        if len(commits) > 1:
            newer, older = sorted(random.sample(range(len(commits)), 2))
            git("replace", commits[newer], commits[older])
            check(5)
            git("replace", "-d", commits[newer])
    git("reset", "-q", "--hard")
    git("clean", "-fdq")


def check(count):
    global searches, found
    texts = [random_text() for _ in range(count)]
    options = [["-i"] if text.isascii() and random.random() < 0.5 else [] for text in texts]
    with ThreadPoolExecutor(4) as threads:
        for number in threads.map(lambda text, option: project.compare(os.fsdecode(text), *option), texts, options):
            searches += 1
            found += number


searches = found = 0
for step in range(1, 401):
    for _ in range(random.choice([1, 1, 2, 4])):
        change_a_file()
    commit()
    if random.random() < 0.3:
        change_the_history()
    if step % 10 == 0:
        check(40 if step % 100 == 0 else 8)
print(f"Project {seed}: {searches} searches found the same {found} commits as git")
