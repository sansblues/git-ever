#!/bin/sh
# Installs git ever into ~/.local. It doesn't need sudo.
set -e

main() {
  url=${GIT_EVER_URL:-https://github.com/sansblues/git-ever/releases/latest/download}
  case "$(uname -s) $(uname -m)" in
    "Linux x86_64") program=git-ever-linux-x86_64 ;;
    "Linux aarch64" | "Linux arm64") program=git-ever-linux-aarch64 ;;
    "Darwin arm64" | "Darwin x86_64") program=git-ever-macos ;;
    *) stop "git ever works on 64-bit macOS, Linux and WSL, not on $(uname -s) $(uname -m)." ;;
  esac

  command -v git >/dev/null || stop "Install git first."
  version=$(git version | sed 's/[^0-9]*\([0-9]*\)\.\([0-9]*\).*/\1 \2/')
  [ $((${version% *} * 1000 + ${version#* })) -ge 2034 ] || stop "git ever needs git 2.34 or newer. You have $(git version)."

  bin=$HOME/.local/bin
  man=$HOME/.local/share/man/man1
  mkdir -p "$bin" "$man"
  trap 'rm -f "$bin/git-ever.new" "$man/git-ever.1.new"' EXIT
  curl -fsSL -o "$bin/git-ever.new" "$url/$program"
  curl -fsSL -o "$man/git-ever.1.new" "$url/git-ever.1"
  chmod 755 "$bin/git-ever.new"
  mv "$bin/git-ever.new" "$bin/git-ever"
  mv "$man/git-ever.1.new" "$man/git-ever.1"

  echo 'Installed. Go to any git project and run: git ever "any text"'
  case ":$PATH:" in
    *":$bin:"*) ;;
    *)
      echo
      echo "One more step: add this line to your ~/.bashrc or ~/.zshrc, then open a new terminal:"
      echo '  export PATH="$HOME/.local/bin:$PATH"'
      ;;
  esac
}

stop() {
  echo "$1" >&2
  exit 1
}

main
