pkgname=bluff-wm
pkgver=0.1.0
pkgrel=3
pkgdesc="A lightweight scrolling tiling Wayland window manager"
arch=('x86_64')
url="https://github.com/RSkittle/BLUFF-WM"
license=('GPL2')
depends=('wlroots0.20' 'wayland' 'libxkbcommon' 'libinput' 'freetype2' 'fontconfig' 'ttf-dejavu')
optdepends=('thunar: default file manager' 'alacritty: default terminal' 'rofi: application launcher' 'emacs: default editor' 'zen-browser: default browser' 'xdg-desktop-portal-wlr: screenshot and screen-share portal' 'xdg-desktop-portal-gtk: desktop portal fallback')
makedepends=('zig' 'wayland-protocols' 'pkgconf')
source=("git+https://github.com/RSkittle/BLUFF-WM.git")
sha256sums=('SKIP')

build() {
  cd "$srcdir/BLUFF-WM"
  zig build -Doptimize=ReleaseSafe -Dwlroots-pkg=wlroots-0.20
}

package() {
  cd "$srcdir/BLUFF-WM"
  install -Dm755 zig-out/bin/bluff-wm "$pkgdir/usr/bin/bluff-wm"
  install -Dm755 /dev/null "$pkgdir/usr/share/wayland-sessions/.keep" 2>/dev/null || true
  rm -f "$pkgdir/usr/share/wayland-sessions/.keep"
  install -Dm644 blfs/desktop/bluff-wm.desktop "$pkgdir/usr/share/wayland-sessions/bluff-wm.desktop"
}
