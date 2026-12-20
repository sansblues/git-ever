# Checks the output, the options, and projects that are unusual or broken.
#   python3 test/special_cases.py <folder for the projects, deleted first>
import os
import shutil
import signal
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

from project import Project

base = os.path.abspath(sys.argv[1])
shutil.rmtree(base, ignore_errors=True)
os.makedirs(base)


def titles(project, *arguments, folder=""):
    result = project.run(*arguments, folder=folder)
    assert result.returncode == 0, result
    return [line.split("Test  ")[1] for line in result.stdout.decode().splitlines() if "Test  " in line]


def stops(project, message, *arguments, **options):
    result = project.run(*arguments, **options)
    assert result.returncode == 1 and message in result.stderr.decode(), result


print("output and options")
p = Project(base + "/options")
day = lambda number: {"GIT_COMMITTER_DATE": f"2024-03-{number:02}T12:00:00"}
p.commit("Add login", {"src/login.py": "def login():\n    check(password)\n", "notes.txt": "nothing\n"}, **day(1))
p.commit("Move the check", {"src/login.py": "def login():\n", "src/check.py": "check(password)\n"}, **day(2))
p.commit("Explain", {"docs/login.md": "Use check(password)!\n--verbose ->name\n"}, **day(3))
p.git("checkout", "-q", "-b", "other")
p.commit("Remove the check", {"src/check.py": "CHECK(PASSWORD)\n"}, **day(4))
p.git("checkout", "-q", "main")
ids = p.git("log", "--format=%H", "other").decode().split()
shown = p.run("--lines", "check(password)")
assert shown.stdout.decode() == f"""\
{ids[0]}  2024-03-04  removed  Test  Remove the check (not on this branch)
  src/check.py
    - check(password)

{ids[1]}  2024-03-03  added    Test  Explain
  docs/login.md
    + Use check(password)!

{ids[2]}  2024-03-02  moved    Test  Move the check
  src/check.py
    + check(password)
  src/login.py
    - check(password)

{ids[3]}  2024-03-01  added    Test  Add login
  src/login.py
    + check(password)
""", shown.stdout.decode()
removed, explained, moved, added = "Remove the check (not on this branch)", "Explain", "Move the check", "Add login"
assert titles(p, "check(password)") == [removed, explained, moved, added]
assert titles(p, "check(password)", "--oldest") == [added, moved, explained, removed]
assert titles(p, "check(password)", "--limit", "2") == [removed, explained]
assert b"Showing the newest 2 of 4. To see more, use --limit" in p.run("check(password)", "--limit", "2").stderr
assert titles(p, "-i", "Check(Password)") == [explained, moved, added]  # only its case changed on the other branch
assert titles(p, "->name") == titles(p, "--", "--verbose") == [explained]
assert b"To ignore upper and lower case, add -i" in p.run("Check(password)").stdout
assert b"git ever \"text\"" in p.run().stdout and p.run("-h").stdout == p.run("--help").stdout == p.run().stdout

print("paths")
assert titles(p, "check(password)", "--path", "docs") == [explained]
assert titles(p, "check(password)", "--path", "*.py") == [removed, moved, added]
assert titles(p, "check(password)", "--path", "src/login.py") == [moved, added]
assert titles(p, "check(password)", "--path", "login.py", folder="src") == [moved, added]
assert titles(p, "check(password)", "--path", "../docs/", folder="src") == [explained]
assert titles(p, "check(password)", "--path", ".", folder="src") == [removed, moved, added]
assert titles(p, "check(password)", "--path", "src/log") == []
stops(p, "outside this project", "x", "--path", "../x")

print("wrong use")
stops(p, "Give one piece of text", "two", "texts")
stops(p, "Give one line of text", "")
stops(p, "Give one line of text", "two\nlines")
stops(p, "Unknown option --color", "x", "--color")
stops(p, "--limit needs a value", "x", "--limit")
stops(p, "--limit needs a number", "x", "--limit", "all")
stops(p, "isn't a git project", "x", folder="/")

print("unusual files")
p = Project(base + "/files")
p.commit("Files", {
    "binary": b"needle\0\n",
    "hidden.txt": "needle in a file that git diff would hide\n",
    ".gitattributes": "hidden.txt -diff\n",
    "strange.txt": b"\xff needle \x1b[31m \xc2\x9b red\tend\n",
    "long.txt": b"x" * 300_000 + b" needle " + b"y" * 300_000,
    "large 1.txt": "".join(f"line {number}\n" for number in range(140_000)),
    "large 2.txt": "needle\n",
})
assert titles(p, "needle", "--path", "large 2.txt") == ["Files"]
assert titles(p, "needle", "--path", "binary") == []
assert titles(p, "needle", "--path", "hidden.txt") == ["Files"]
output = p.run("--lines", "needle", "--path", "strange.txt").stdout
assert b"+ \xff needle ?[31m ? red    end\n" in output, output
output = p.run("--lines", "needle", "--path", "long.txt").stdout
assert b" needle " in output and len(output) < 500, output

p = Project(base + "/link")
os.symlink("needle", p.folder + "/file")
p.commit("Link")
os.remove(p.folder + "/file")
p.commit("The link becomes a file with the same text", {"file": "needle"})
assert p.compare("needle") == 1

print("text comes from the history, not from the files in the folder")
p = Project(base + "/filter")
p.git("config", "filter.f.clean", "sed s/in_folder/in_history/")
p.git("config", "filter.f.smudge", "sed s/in_history/in_folder/")
p.git("update-index", "--add", "--cacheinfo", "160000," + "1" * 40 + ",submodule")
p.write(".gitattributes", "*.big filter=f\n")
p.write("file.big", "in_folder\n")
p.git("add", ".gitattributes", "file.big")
p.git("commit", "-q", "-m", "Filtered")
assert titles(p, "in_history") == ["Filtered"] and titles(p, "in_folder") == []

print("settings of git that change its output")
p = Project(base + "/settings")
p.commit("One", {"ä b.txt": "needle\n1\n2\n3\n"})
p.commit("Two", {"ä b.txt": "needle\n1\n2\n3\nneedle\n"})
p.git("mv", "ä b.txt", "c.txt")
p.commit("Rename")
for setting in ["diff.noprefix=true", "color.ui=always", "diff.context=5", "diff.interHunkContext=5", "diff.renames=false",
                "diff.external=false", "diff.mnemonicPrefix=true", "diff.relative=true", "log.date=relative",
                "log.showSignature=true", "diff.algorithm=patience", "diff.submodule=log", "core.quotePath=true"]:
    p.git("config", *setting.split("="))
assert titles(p, "needle") == ["Two", "One"]
assert "  ä b.txt\n    + needle\n" in p.run("--lines", "needle").stdout.decode()

print("damaged, deleted or interrupted index")
p = Project(base + "/damaged")
for number in range(60):
    p.commit(f"Commit {number}", {"file.txt": "needle\n" * (number + 1)})
p.compare("needle")
for file in os.listdir(p.index()):
    path = os.path.join(p.index(), file)
    os.truncate(path, os.path.getsize(path) // 2)
    p.compare("needle")
for file in os.listdir(p.index()):
    if os.path.exists(os.path.join(p.index(), file)):
        os.remove(os.path.join(p.index(), file))
    p.compare("needle")
for wait in range(20):
    shutil.rmtree(p.index())
    started = subprocess.Popen([os.path.abspath("git-ever"), "needle"], cwd=p.folder, stdout=subprocess.DEVNULL)
    time.sleep(wait / 200)
    started.send_signal(signal.SIGKILL)
    started.wait()
    p.compare("needle")

print("many searches at the same time, right after a commit")
p.commit("Newest", {"file.txt": "brand new\n"})
with ThreadPoolExecutor(8) as threads:
    assert all(result == ["Newest"] for result in threads.map(lambda _: titles(p, "brand new"), range(16)))

print("unusual projects")
shallow = Project(base + "/shallow", "clone", "--depth", "10", "file://" + p.folder)
assert shallow.compare("needle") == 10
shallow.git("fetch", "-q", "--unshallow")
assert shallow.compare("needle") == 61
bare = Project(base + "/bare", "clone", "--bare", p.folder)
assert bare.compare("needle") == 61
p.git("worktree", "add", "-q", "-b", "second", base + "/worktree", "HEAD~30")
p.commit("After", {"file.txt": "after the worktree\n"})
result = subprocess.run([os.path.abspath("git-ever"), "after the"], cwd=base + "/worktree", capture_output=True)
assert b"After (not on this branch)" in result.stdout, result
outer = Project(base + "/outer")
outer.git("submodule", "add", p.folder, "inner")
assert titles(outer, "brand new", folder="inner") == ["After", "Newest"]
stops(Project(base + "/empty"), "no commits yet", "x")
p.git("config", "uploadpack.allowFilter", "true")
partial = Project(base + "/partial", "clone", "--filter=blob:none", "--no-checkout", "file://" + p.folder)
stops(partial, "partial clone", "x")
sha256 = Project(base + "/sha256", "init", "--object-format=sha256")
sha256.commit("One", {"a": "x\n"})
stops(sha256, "SHA-256", "x")

shutil.rmtree(base)
print("All special cases passed")
