# Helpers for the tests: a throwaway project, and searching it with git ever and with git.
import os
import re
import shutil
import subprocess

PROGRAM = os.path.abspath("git-ever")
ENVIRONMENT = dict(
    os.environ,
    GIT_AUTHOR_NAME="Test", GIT_AUTHOR_EMAIL="test@example.com",
    GIT_COMMITTER_NAME="Test", GIT_COMMITTER_EMAIL="test@example.com",
    GIT_CONFIG_GLOBAL="/dev/null", GIT_ALLOW_PROTOCOL="file",
)
# To ignore .gitattributes, like git ever does, git needs an empty folder here. Older versions need GIT_INDEX_FILE.
NO_ATTRIBUTES = "4b825dc642cb6eb9a060e54bf8d69288fbee4904"
ALL = ["HEAD", "--branches", "--remotes", "--tags"]


class Project:
    def __init__(self, folder, *how):
        self.folder = os.path.abspath(folder)
        shutil.rmtree(self.folder, ignore_errors=True)
        how = how or ["init", "-b", "main"]
        subprocess.run(["git", *how, "-q", self.folder], env=ENVIRONMENT, check=True)
        self.git("config", "core.abbrev", "40")
        self.git("config", "gc.auto", "0")

    def git(self, *arguments, may_fail=False, **environment):
        result = subprocess.run(
            ["git", "-C", self.folder, *arguments], env={**ENVIRONMENT, **environment}, capture_output=True)
        if result.returncode and not may_fail:
            raise SystemExit(f"git {arguments} failed: {result.stderr.decode(errors='replace')}")
        return result.stdout

    def write(self, path, content):
        path = os.path.join(self.folder, path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as file:
            file.write(content if isinstance(content, bytes) else content.encode())

    def commit(self, title, files={}, **environment):
        for path, content in files.items():
            self.write(path, content)
        self.git("add", "-A")
        self.git("commit", "-q", "--allow-empty", "-m", title, **environment)

    def run(self, *arguments, folder=""):
        return subprocess.run(
            [PROGRAM, *arguments], cwd=os.path.join(self.folder, folder), env=ENVIRONMENT, capture_output=True)

    def index(self):
        return os.path.join(self.folder, self.git("rev-parse", "--git-common-dir").decode().strip(), "git-ever")

    # All commits that git ever finds, as (id, date, on another branch).
    def search(self, text, *options):
        result = self.run("--limit", "1000000", *options, "--", text)
        assert result.returncode == 0, result.stderr.decode()
        output = result.stdout.decode(errors="replace")
        if output.startswith("No commit "):
            return []
        row = re.compile(r"(\w{40})  (\d{4}-\d\d-\d\d)  (?:added  |removed|moved  )  .*?( \(not on this branch\))?")
        return [(match[1], match[2], bool(match[3])) for match in map(row.fullmatch, output.splitlines())]

    # The same list from git itself.
    def search_with_git(self, text, *options):
        folder = self.git("rev-parse", "--absolute-git-dir").decode().strip()
        this_branch = set(self.git("rev-list", "HEAD").decode().split())
        output = subprocess.run(
            ["git", f"--git-dir={folder}", "--bare", "log", *ALL, *options, b"-S" + os.fsencode(text), "--numstat",
             "--no-textconv", "--no-ext-diff", "--no-show-signature", "--no-color", "--date=short-local", "--format=%x01%H %cd"],
            env=dict(ENVIRONMENT, LC_ALL="C", GIT_ATTR_SOURCE=NO_ATTRIBUTES, GIT_INDEX_FILE="/none"), capture_output=True, check=True).stdout
        commits = []
        for part in output.split(b"\x01")[1:]:
            first, *files = part.split(b"\n")
            if any(file and not file.startswith(b"-\t-\t") for file in files):  # "-" means a binary file
                commit, date = first.decode().split()
                commits.append((commit, date, commit not in this_branch))
        return commits

    # Both must find the same commits. git ever lists them by date, git doesn't if the clock of a computer was wrong.
    def compare(self, text, *options):
        ours = self.search(text, *options)
        gits = self.search_with_git(text, *options)
        assert sorted(ours) == sorted(gits), (
            f"{text!r} {options}: {len(ours)} commits instead of {len(gits)}, "
            f"too many: {sorted(set(ours) - set(gits))[:3]}, missing: {sorted(set(gits) - set(ours))[:3]}")
        dates = [date for _, date, _ in ours]
        assert dates == sorted(dates, reverse=True), f"{text!r}: not sorted by date"
        return len(ours)
