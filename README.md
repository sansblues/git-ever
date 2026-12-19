# git ever

[![Build and test](https://github.com/sansblues/git-ever/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/sansblues/git-ever/actions/workflows/build.yml)

Search every line of code your project has ever had. Like Git's built-in history search, but instant.

Under the hood, it builds an index of your project's history and keeps it up to date.

## How it works

1. Run `git ever "any text"`.
2. The first time, it builds the index, so it may take longer.
3. It lists every commit that added or removed this text.

Here, it looks for a hacked version of a package:

```
$ git ever litellm==1.82.8
a907277  2026-03-25  removed  Daniel Novak  Roll back litellm, 1.82.8 was hacked
cef2dfa  2026-03-24  added    Emma Larsen   Bump litellm to 1.82.8
```

Today's code looks clean, but you did use the hacked version for a day. Time to change your passwords!

## Install

```sh
curl -fsSL https://raw.githubusercontent.com/sansblues/git-ever/main/install.sh | sh
```

## Options

```sh
# show the files and exact lines
git ever --lines "timeout = 30"

# only search python files
git ever --path "*.py" "timeout = 30"

# ignore upper and lower case
git ever -i "todo"
```

Run `git ever -h` for all options. Regex, binary files and uncommitted changes aren't supported.

## Benchmarks

Measured on Git's own source code. Identical answers, just a lot less waiting :)

| Commits | `git log --all -S` | `git ever` |
|--:|--:|--:|
| 1,000 | 0.1 s | 0.02 s |
| 5,000 | 0.7 s | 0.02 s |
| 10,000 | 1.6 s | 0.02 s |
| 30,000 | 8.4 s | 0.03 s |
| 62,000 | 27 s | 0.05 s |

## License

MIT
