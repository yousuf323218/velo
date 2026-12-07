#!/bin/sh
# Velo installer — one command, x86-64 and ARM64 (AArch64) Linux, Termux and macOS.
#
#   curl -fsSL https://raw.githubusercontent.com/yousuf323218/velo/main/install.sh | bash
#
# What it does:
#   1. Installs build tools (gcc/clang, curl, git, tar, gzip, xz)
#      — on Termux it also installs nodejs, python and php, because the
#      downloaded glibc runtimes cannot run under Termux (Bionic libc)
#   2. Clones https://github.com/yousuf323218/velo into ~/.velo/src
#   3. Builds velo + vil (native, from C source — x86-64 or AArch64
#      assembly, whichever machine this is)
#   4. Runs `vil setup --fix` — downloads Node/Python/PHP/Composer
#      into ~/.velo/runtimes (official sources, sha256-checked, no sudo)
#      On Termux this step uses the pkg runtimes instead (see step 1).
#   5. Puts `velo` and `vil` on your PATH, so `velo` just works.
#
# Env vars: VELO_HOME (default ~/.velo), VELO_SKIP_DEPS=1, VELO_SKIP_SETUP=1

set -u
REPO="https://github.com/yousuf323218/velo.git"
VELO_HOME="${VELO_HOME:-$HOME/.velo}"
SRC="$VELO_HOME/src"

say() { printf '%s\n' "$*"; }
die() { printf 'Velo install failed: %s\n' "$*" >&2; exit 1; }

# ---------- 1. CPU: Velo emits native assembly, x86-64 or AArch64 ----------
ARCH="$(uname -m 2>/dev/null || echo unknown)"
case "$ARCH" in
    x86_64|amd64|aarch64|arm64) ;;
    *)
        die "Velo supports 64-bit x86-64 and ARM64 (aarch64) only, but this machine is '$ARCH'.
32-bit ARM, RISC-V and other CPUs are not supported yet."
        ;;
esac

# ---------- 2. Where are we? ----------
OS="$(uname -s 2>/dev/null || echo Linux)"
IS_TERMUX=0
if [ -n "${PREFIX:-}" ]; then
    case "$PREFIX" in *com.termux*) IS_TERMUX=1 ;; esac
fi
if [ "$(uname -o 2>/dev/null || echo "")" = "Android" ]; then IS_TERMUX=1; fi

# sudo, or root, or neither
if [ "$(id -u 2>/dev/null || echo 1000)" = "0" ]; then
    PRIV=""
elif command -v sudo >/dev/null 2>&1; then
    PRIV="sudo"
else
    PRIV=""
fi

# compiler: gcc preferred, clang works too (Termux has clang, not gcc)
CC="${CC:-}"
if [ -z "$CC" ]; then
    if command -v gcc >/dev/null 2>&1; then CC=gcc;
    elif command -v clang >/dev/null 2>&1; then CC=clang;
    else CC=gcc; fi
fi

# ---------- 3. Build tools ----------
if [ "${VELO_SKIP_DEPS:-0}" != "1" ]; then
    say "Installing build tools..."
    if [ "$IS_TERMUX" = "1" ]; then
        # Termux runs on Bionic libc, so the glibc Node/Python/PHP
        # binaries that `vil setup --fix` downloads cannot run there.
        # Install the runtimes from Termux packages instead.
        # NOTE: `pkg install` also runs an apt update, and a broken
        # third-party repo (404 on update) fails the whole command even
        # when every package installed fine. So on failure, check what
        # is actually present instead of dying outright.
        pkg install -y clang curl git tar gzip xz nodejs python php 2>/dev/null || {
            # Fallback: retry each missing package on its own, WITH the
            # error shown (no 2>/dev/null), so a real apt error is visible
            # instead of a bare "failed".
            for p in clang curl git tar gzip xz nodejs python php; do
                case "$p" in
                    nodejs) b=node ;; python) b=python ;; *) b=$p ;;
                esac
                if ! command -v "$b" >/dev/null 2>&1; then
                    say "Installing $p ..."
                    apt-get install -y "$p" || pkg install -y "$p" || say "(could not install $p — see the error above)"
                fi
            done
            MISSING=""
            for t in clang curl git tar gzip xz node python php; do
                command -v "$t" >/dev/null 2>&1 || MISSING="$MISSING $t"
            done
            if [ -n "$MISSING" ]; then
                die "still missing:$MISSING — run 'pkg install nodejs php' and send the error it prints"
            fi
            say "pkg reported an error, but all tools are present — continuing."
        }
        CC=clang
    elif [ "$OS" = "Darwin" ]; then
        if ! command -v cc >/dev/null 2>&1; then
            die "macOS needs a C compiler first. Run: xcode-select --install"
        fi
        if ! command -v git >/dev/null 2>&1 && command -v brew >/dev/null 2>&1; then
            brew install git curl
        fi
    else
        ID="unknown"
        if [ -f /etc/os-release ]; then
            ID="$(. /etc/os-release; printf '%s' "${ID:-unknown}")"
        fi
        case "$ID" in
            ubuntu|debian|linuxmint|pop|kali|raspbian)
                export DEBIAN_FRONTEND=noninteractive
                $PRIV apt-get update -qq \
                    || die "apt-get update failed (need sudo or root?)"
                $PRIV apt-get install -y -qq gcc curl git tar gzip xz-utils \
                    || die "apt-get install failed"
                ;;
            arch|manjaro|endeavouros|garuda)
                $PRIV pacman -Sy --noconfirm --needed gcc curl git tar gzip xz \
                    || die "pacman install failed"
                ;;
            fedora|rhel|centos|rocky|alma|ol)
                if command -v dnf >/dev/null 2>&1; then
                    $PRIV dnf install -y -q gcc curl git tar gzip xz \
                        || die "dnf install failed"
                else
                    $PRIV yum install -y -q gcc curl git tar gzip xz \
                        || die "yum install failed"
                fi
                ;;
            alpine)
                $PRIV apk add --no-cache gcc curl git tar gzip xz musl-dev \
                    || die "apk install failed"
                say "Note: Alpine uses musl, not glibc. Velo itself builds fine,"
                say "but the bundled Node/Python runtimes are glibc builds and may"
                say "not run. If 'vil setup' fails, install node/python3/php with apk."
                ;;
            *)
                say "Unknown distro '$ID' — skipping the package-manager step."
                say "Make sure you have: gcc (or clang), curl, git, tar, gzip, xz."
                for t in gcc curl git tar gzip xz; do
                    command -v "$t" >/dev/null 2>&1 || die "missing tool: $t (install it, then re-run this script)"
                done
                ;;
        esac
    fi
fi

for t in curl git tar; do
    command -v "$t" >/dev/null 2>&1 || die "missing tool: $t"
done
command -v "$CC" >/dev/null 2>&1 || die "no C compiler found (tried $CC)"

# ---------- 4. Get the source ----------
if [ -d "$SRC/.git" ]; then
    say "Updating Velo in $SRC ..."
    git -C "$SRC" pull --ff-only 2>/dev/null || say "(could not update — using the copy already there)"
else
    say "Cloning Velo into $SRC ..."
    mkdir -p "$VELO_HOME"
    git clone --depth 1 "$REPO" "$SRC" || die "git clone failed — check your internet"
fi

# ---------- 5. Build ----------
say "Building velo + vil with $CC ..."
cd "$SRC/v6" || die "v6 folder missing in the repo"
"$CC" -O2 -o velo velo.c || die "failed to build velo"
"$CC" -O2 -o vil vil.c || die "failed to build vil"
cp vil vpm 2>/dev/null || true

# ---------- 6. Runtimes (Node/Python/PHP/Composer, inside Velo only) ----------
if [ "${VELO_SKIP_SETUP:-0}" != "1" ]; then
    say "Fetching runtimes (Node, Python, PHP, Composer) — one time, ~400 MB ..."
    ./vil setup --fix || say "(some runtimes could not be fetched — run './vil setup --fix' again later)"
fi

# ---------- 7. Put velo + vil on PATH ----------
if [ "$IS_TERMUX" = "1" ]; then
    BIN="$PREFIX/bin"
else
    BIN="$HOME/.local/bin"
fi
mkdir -p "$BIN"
cp velo vil vpm "$BIN/" 2>/dev/null || cp velo vil "$BIN/"
chmod +x "$BIN/velo" "$BIN/vil" 2>/dev/null || true

# make sure the bin dir is on PATH in future shells
for rc in "$HOME/.bashrc" "$HOME/.zshrc"; do
    if [ -f "$rc" ] || [ "$rc" = "$HOME/.bashrc" ]; then
        if ! grep -qs "$BIN" "$rc" 2>/dev/null; then
            printf '\n# Velo\nexport PATH="%s:$PATH"\n' "$BIN" >> "$rc" 2>/dev/null || true
        fi
    fi
done
export PATH="$BIN:$PATH"

# ---------- 8. Verify ----------
say ""
if velo 2>&1 | grep -q "Use: velo"; then
    say "Velo is ready."
else
    die "'velo' is installed in $BIN but did not run. Try: export PATH=\"$BIN:\$PATH\""
fi
say ""
say "Try it:"
say "  velo $SRC/v6/examples/hello.velo"
say "  $SRC/v6/examples/hello"
say ""
say "Package manager:"
say "  vil pip install fastapi     vil npm install express"
say "  vil setup                   check Node/Python/PHP/Composer"
say ""
say "If this shell does not know 'velo' yet, run: source ~/.bashrc"
