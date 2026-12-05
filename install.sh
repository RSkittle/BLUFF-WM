#!/bin/sh
set -eu

REPO_URL="${BLUFF_REPO_URL:-https://github.com/RSkittle/BLUFF-WM.git}"
PREFIX="${PREFIX:-/usr/local}"
ZIG_VERSION="${ZIG_VERSION:-0.14.1}"
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
WORK="$SCRIPT_DIR"
TMP_ROOT=

as_root() {
  if [ "$(id -u)" -eq 0 ]; then
    "$@"
  elif command -v sudo >/dev/null 2>&1; then
    sudo "$@"
  else
    echo "sudo or root access is required to install system dependencies" >&2
    exit 1
  fi
}

ensure_tmp_root() {
  if [ -z "$TMP_ROOT" ]; then
    TMP_ROOT=$(mktemp -d "${TMPDIR:-/tmp}/bluff-wm-install.XXXXXX")
    trap 'if [ -n "$TMP_ROOT" ]; then rm -rf "$TMP_ROOT"; fi' EXIT HUP INT TERM
  fi
}

install_dependencies() {
  if command -v pacman >/dev/null 2>&1; then
    as_root pacman -S --needed --noconfirm git curl tar pkgconf zig wayland \
      libxkbcommon libinput freetype2 fontconfig ttf-dejavu \
      wayland-protocols xkeyboard-config xorg-xwayland rofi dbus \
      firefox mousepad thunar alacritty
    if ! pkg-config --exists wlroots-0.20; then
      if command -v yay >/dev/null 2>&1; then
        yay -S --needed --noconfirm wlroots0.20
      elif command -v paru >/dev/null 2>&1; then
        paru -S --needed --noconfirm wlroots0.20
      elif [ "$(id -u)" -ne 0 ] && command -v makepkg >/dev/null 2>&1; then
        ensure_tmp_root
        git clone --depth=1 https://aur.archlinux.org/wlroots0.20.git \
          "$TMP_ROOT/wlroots0.20"
        (cd "$TMP_ROOT/wlroots0.20" && makepkg -si --noconfirm)
      else
        echo "wlroots0.20 is missing; install it with an AUR helper and rerun" >&2
        exit 1
      fi
    fi
  elif command -v apt-get >/dev/null 2>&1; then
    as_root apt-get update
    as_root apt-get install -y git curl ca-certificates tar pkg-config \
      wayland-protocols xkb-data libwlroots-dev libwayland-dev libxkbcommon-dev \
      libinput-dev libfreetype6-dev libfontconfig1-dev fonts-dejavu-core \
      xwayland rofi dbus-daemon firefox mousepad thunar alacritty
  elif command -v dnf >/dev/null 2>&1; then
    as_root dnf install -y git curl tar pkgconf-pkg-config \
      wlroots-devel wayland-devel wayland-protocols-devel libxkbcommon-devel \
      libinput-devel freetype-devel fontconfig-devel xkeyboard-config \
      google-noto-sans-fonts dbus-daemon firefox mousepad thunar alacritty \
      xorg-x11-server-Xwayland rofi
  elif command -v zypper >/dev/null 2>&1; then
    as_root zypper --non-interactive install git curl tar pkg-config \
      wlroots-devel wayland-devel wayland-protocols libxkbcommon-devel \
      libinput-devel freetype2-devel fontconfig-devel xkeyboard-config \
      xwayland rofi dbus-1 firefox mousepad thunar alacritty
  else
    echo "Unsupported package manager; install Zig, wlroots, Wayland, XWayland, rofi, and development headers manually" >&2
  fi
}

find_wlroots_pkg() {
  for package in wlroots-0.20 wlroots-0.19 wlroots-0.18 wlroots-0.17 wlroots; do
    if pkg-config --exists "$package"; then
      printf '%s\n' "$package"
      return 0
    fi
  done
  return 1
}

install_dependencies

if [ ! -f "$WORK/build.zig" ]; then
  if ! command -v git >/dev/null 2>&1; then
    echo "git is required to clone BLUFF-WM" >&2
    exit 1
  fi
  ensure_tmp_root
  WORK="$TMP_ROOT/BLUFF-WM"
  git clone --depth=1 "$REPO_URL" "$WORK"
fi

if ! WLROOTS_PKG=$(find_wlroots_pkg); then
  echo "No supported wlroots pkg-config package was found after dependency installation" >&2
  exit 1
fi

if ! command -v zig >/dev/null 2>&1; then
  ensure_tmp_root
  ZIG="$TMP_ROOT/zig/zig"
  mkdir -p "$TMP_ROOT/zig"
  ARCH=$(uname -m)
  case "$ARCH" in
    x86_64) ZIG_ARCH=x86_64 ;;
    aarch64) ZIG_ARCH=aarch64 ;;
    *) echo "Unsupported architecture: $ARCH" >&2; exit 1 ;;
  esac
  curl -fL "https://ziglang.org/download/$ZIG_VERSION/zig-$ZIG_ARCH-linux-$ZIG_VERSION.tar.xz" -o "$TMP_ROOT/zig.tar.xz"
  tar -xf "$TMP_ROOT/zig.tar.xz" -C "$TMP_ROOT/zig" --strip-components=1
else
  ZIG=$(command -v zig)
fi

cd "$WORK"
"$ZIG" build -Doptimize=ReleaseSafe -Dwlroots-pkg="$WLROOTS_PKG"
as_root install -Dm755 zig-out/bin/bluff-wm "$PREFIX/bin/bluff-wm"
as_root install -Dm644 blfs/desktop/bluff-wm.desktop "$PREFIX/share/wayland-sessions/bluff-wm.desktop"

echo "BLUFF-WM installed to $PREFIX/bin/bluff-wm"
