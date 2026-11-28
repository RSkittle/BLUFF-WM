#!/bin/sh
set -eu

REPO_URL="${BLUFF_REPO_URL:-https://github.com/RSkittle/BLUFF-WM.git}"
PREFIX="${PREFIX:-/usr/local}"
ZIG_VERSION="${ZIG_VERSION:-0.14.1}"
TMPDIR="${TMPDIR:-/tmp}"
WORK="$TMPDIR/bluff-wm-install"

if ! command -v git >/dev/null 2>&1; then
  echo "git is required" >&2
  exit 1
fi

if [ -e "$WORK" ]; then
  rm -rf "$WORK"
fi

git clone --depth=1 "$REPO_URL" "$WORK"
cd "$WORK"

ZIG="$WORK/.zig/zig"
mkdir -p "$WORK/.zig"
if ! command -v zig >/dev/null 2>&1; then
  ARCH=$(uname -m)
  case "$ARCH" in
    x86_64) ZIG_ARCH=x86_64 ;;
    aarch64) ZIG_ARCH=aarch64 ;;
    *) echo "Unsupported architecture: $ARCH" >&2; exit 1 ;;
  esac
  curl -fL "https://ziglang.org/download/$ZIG_VERSION/zig-$ZIG_ARCH-linux-$ZIG_VERSION.tar.xz" -o "$WORK/zig.tar.xz"
  tar -xf "$WORK/zig.tar.xz" -C "$WORK/.zig" --strip-components=1
else
  ZIG=$(command -v zig)
fi

"$ZIG" build -Doptimize=ReleaseSafe
install -Dm755 zig-out/bin/bluff-wm "$PREFIX/bin/bluff-wm"
install -Dm755 zig-out/bin/bluff-wm "$PREFIX/bin/bluff-wm"
install -Dm755 /dev/null "$PREFIX/share/wayland-sessions/.bluff-keep" 2>/dev/null || true
rm -f "$PREFIX/share/wayland-sessions/.bluff-keep"
install -Dm644 blfs/desktop/bluff-wm.desktop "$PREFIX/share/wayland-sessions/bluff-wm.desktop"

echo "BLUFF-WM installed to $PREFIX/bin/bluff-wm"
