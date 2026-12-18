#!/usr/bin/env bash
# Package a macOS build of Bonbon (or Libreworks) as a standalone .dmg. Run on macOS.
#
#   packaging/macos/build-dmg.sh [bonbon|libreworks] [build-dir] [out-dir]
#
# Defaults: bonbon, <repo>/build-macos-<brand>, <repo>/dist/macos.
# The build dir must contain the built bundle (<exe>.app, e.g. bonbon.app). If it does not exist,
# the script configures and builds it first (Release, Ninja if available).
#
# Steps: icon (.icns via iconutil) -> copy the bundle as Bonbon.app -> private JPEG encoders into
# Contents/Frameworks -> macdeployqt (Qt frameworks + plugins) -> bundle every other non-system
# dylib (Homebrew libraries, including libhwy, which jpegli's private library links) and rewrite
# their install names to @executable_path/../Frameworks -> check that nothing still points outside
# the bundle -> ad-hoc codesign -> Bonbon-<version>-macOS-<arch>.dmg with an Applications link.
set -euo pipefail

BRAND=${1:-bonbon}
case "$BRAND" in
  bonbon) CMBRAND=Bonbon; PRODUCT=Bonbon; EXE=bonbon ;;
  libreworks) CMBRAND=Libreworks; PRODUCT=Libreworks; EXE=libreworks ;;
  *) echo "usage: $0 [bonbon|libreworks] [build-dir] [out-dir]" >&2; exit 2 ;;
esac
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(cd "$HERE/../.." && pwd)
BUILD=${2:-$SRC/build-macos-$BRAND}
OUT=${3:-$SRC/dist/macos}
JOBS=${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}

[ "$(uname -s)" = Darwin ] || { echo "build-dmg.sh must run on macOS" >&2; exit 1; }

QT_PREFIX=${QT_PREFIX:-$(brew --prefix qt 2>/dev/null || true)}
MACDEPLOYQT=${MACDEPLOYQT:-}
if [ -z "$MACDEPLOYQT" ]; then
  if [ -n "$QT_PREFIX" ] && [ -x "$QT_PREFIX/bin/macdeployqt" ]; then MACDEPLOYQT=$QT_PREFIX/bin/macdeployqt
  else MACDEPLOYQT=$(command -v macdeployqt || true); fi
fi
[ -n "$MACDEPLOYQT" ] && [ -x "$MACDEPLOYQT" ] || { echo "macdeployqt not found (brew install qt)" >&2; exit 1; }
QT_PLUGINS=${QT_PLUGINS:-}
if [ -z "$QT_PLUGINS" ] && [ -n "$QT_PREFIX" ]; then
  QT_PLUGINS=$("$QT_PREFIX/bin/qtpaths" --plugin-dir 2>/dev/null || echo "$QT_PREFIX/share/qt/plugins")
fi

if [ ! -d "$BUILD/$EXE.app" ]; then
  GEN=(); command -v ninja >/dev/null && GEN=(-G Ninja)
  cmake -S "$SRC" -B "$BUILD" "${GEN[@]}" -DCMAKE_BUILD_TYPE=Release -DLW_BRAND=$CMBRAND \
        ${QT_PREFIX:+-DCMAKE_PREFIX_PATH="$QT_PREFIX"} -DCMAKE_OSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-12.0}"
  cmake --build "$BUILD" -j"$JOBS"
fi
VERSION=$(sed -n 's/^project(Libreworks VERSION \([0-9.]*\).*/\1/p' "$SRC/CMakeLists.txt")
ARCH=$(uname -m)

STAGE=$(cd "$(mktemp -d)" && pwd -P)   # physical path, to compare with pwd -P below
trap 'rm -rf "$STAGE"' EXIT
APP="$STAGE/$PRODUCT.app"
cp -R "$BUILD/$EXE.app" "$APP"
chmod -R u+w "$APP"

# 1. Icon (.icns). The app icons are at most 512 px, so there is no 512@2x entry.
ICONSET="$STAGE/$PRODUCT.iconset"
mkdir -p "$ICONSET" "$APP/Contents/Resources"
if [ "$BRAND" = bonbon ]; then ICO="$SRC/packaging/icons/bonbon"; I() { echo "$ICO/$1x$1/bonbon.png"; }
else I() { echo "$SRC/packaging/libreworks.png"; }; fi
cp "$(I 16)"  "$ICONSET/icon_16x16.png"
cp "$(I 32)"  "$ICONSET/icon_16x16@2x.png"
cp "$(I 32)"  "$ICONSET/icon_32x32.png"
cp "$(I 64)"  "$ICONSET/icon_32x32@2x.png"
cp "$(I 128)" "$ICONSET/icon_128x128.png"
cp "$(I 256)" "$ICONSET/icon_128x128@2x.png"
cp "$(I 256)" "$ICONSET/icon_256x256.png"
cp "$(I 512)" "$ICONSET/icon_256x256@2x.png"
cp "$(I 512)" "$ICONSET/icon_512x512.png"
iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/$PRODUCT.icns"

# 2. Private MozJPEG / jpegli encoders (dlopen()ed by JpegIO.cpp from ../Frameworks)
FW="$APP/Contents/Frameworks"
mkdir -p "$FW"
for l in liblw-mozjpeg.dylib liblw-jpegli.dylib; do
  if [ -f "$BUILD/jpeg-encoders/$l" ]; then cp -f "$BUILD/jpeg-encoders/$l" "$FW/$l"
  else echo "warning: $BUILD/jpeg-encoders/$l missing (built with -DLW_BUILD_JPEG_ENCODERS=OFF?)" >&2; fi
done

# 3. Qt frameworks and plugins
"$MACDEPLOYQT" "$APP" -always-overwrite

# Make sure the plugin groups we rely on are present (macdeployqt normally copies them).
if [ -n "$QT_PLUGINS" ]; then
  for grp in platforms imageformats iconengines styles tls; do
    [ -d "$QT_PLUGINS/$grp" ] || continue
    mkdir -p "$APP/Contents/PlugIns/$grp"
    for p in "$QT_PLUGINS/$grp"/*.dylib; do
      [ -e "$p" ] || continue
      b=$(basename "$p")
      [ -e "$APP/Contents/PlugIns/$grp/$b" ] || cp "$p" "$APP/Contents/PlugIns/$grp/$b"
    done
  done
fi
mkdir -p "$APP/Contents/Resources"
[ -f "$APP/Contents/Resources/qt.conf" ] || printf '[Paths]\nPlugins = PlugIns\n' > "$APP/Contents/Resources/qt.conf"

# 4. Bundle every non-system dylib and point references at @executable_path/../Frameworks.
is_system() {
  case "$1" in
    /usr/lib/*|/System/*|@executable_path/*|@loader_path/*) return 0 ;;
    *) return 1 ;;
  esac
}
deps_of() {
  # otool -L lists the library's own install name first for dylibs; skip it.
  local id
  id=$(otool -D "$1" 2>/dev/null | tail -n +2 | head -n 1 || true)
  otool -L "$1" | tail -n +2 | awk '{print $1}' | { if [ -n "$id" ]; then grep -vxF "$id" || true; else cat; fi; }
}
rpaths_of() { otool -l "$1" | awk '/cmd LC_RPATH/{f=1} f && /^ *path /{print $2; f=0}'; }

resolve_dep() {
  local dep=$1 from=$2 name cand rp
  case "$dep" in
    @rpath/*)
      name=${dep#@rpath/}
      for rp in $(rpaths_of "$from") $(rpaths_of "$APP/Contents/MacOS/$EXE"); do
        rp=${rp/@loader_path/$(dirname "$from")}
        rp=${rp/@executable_path/$APP/Contents/MacOS}
        [ -e "$rp/$name" ] && { echo "$rp/$name"; return; }
      done
      for cand in "$FW/$name" "${QT_PREFIX:-/nonexistent}/lib/$name" /opt/homebrew/lib/"$name" /usr/local/lib/"$name"; do
        [ -e "$cand" ] && { echo "$cand"; return; }
      done
      echo ""
      ;;
    *) echo "$dep" ;;
  esac
}

changed=1
while [ $changed = 1 ]; do
  changed=0
  while IFS= read -r -d '' f; do
    file -b "$f" | grep -q 'Mach-O' || continue
    while IFS= read -r dep; do
      [ -n "$dep" ] || continue
      is_system "$dep" && continue
      real=$(resolve_dep "$dep" "$f")
      # Already inside the bundle (e.g. Qt frameworks referenced through @rpath): leave it alone.
      if [ -n "$real" ] && [ -e "$real" ]; then
        realabs=$(cd "$(dirname "$real")" && pwd -P)/$(basename "$real")
        case "$realabs" in "$STAGE"/*) continue ;; esac
      fi
      base=$(basename "$dep")
      if [[ "$dep" == *.framework/* ]]; then continue; fi
      if [ ! -e "$FW/$base" ]; then
        if [ -z "$real" ] || [ ! -e "$real" ]; then
          echo "error: cannot find $dep (needed by $f)" >&2; exit 1
        fi
        cp -L "$real" "$FW/$base"
        chmod u+w "$FW/$base"
        install_name_tool -id "@executable_path/../Frameworks/$base" "$FW/$base"
        changed=1
      fi
      install_name_tool -change "$dep" "@executable_path/../Frameworks/$base" "$f"
    done < <(deps_of "$f")
  done < <(find "$APP/Contents" -type f -print0)
done

# Nothing may still point outside the bundle or the OS.
bad=0
while IFS= read -r -d '' f; do
  file -b "$f" | grep -q 'Mach-O' || continue
  while IFS= read -r dep; do
    [ -n "$dep" ] || continue
    case "$dep" in
      /usr/lib/*|/System/*|@executable_path/*|@loader_path/*) ;;
      @rpath/*) real=$(resolve_dep "$dep" "$f")
        if [ -n "$real" ] && [ -e "$real" ]; then
          realabs=$(cd "$(dirname "$real")" && pwd -P)/$(basename "$real")
          case "$realabs" in "$STAGE"/*) continue ;; esac
        fi
        echo "unresolved @rpath dependency: $dep (in ${f#"$APP"/})" >&2; bad=1 ;;
      *) echo "unbundled dependency: $dep (in ${f#"$APP"/})" >&2; bad=1 ;;
    esac
  done < <(deps_of "$f")
done < <(find "$APP/Contents" -type f -print0)
[ $bad = 0 ] || { echo "bundle still references libraries outside itself" >&2; exit 1; }

# Drop rpaths that point at Homebrew / Qt install dirs (no longer needed).
while IFS= read -r -d '' f; do
  file -b "$f" | grep -q 'Mach-O' || continue
  for rp in $(rpaths_of "$f"); do
    case "$rp" in
      /opt/homebrew/*|/usr/local/*|"${QT_PREFIX:-/nonexistent}"*) install_name_tool -delete_rpath "$rp" "$f" 2>/dev/null || true ;;
    esac
  done
done < <(find "$APP/Contents" -type f -print0)

# 5. Ad-hoc signature (required on Apple Silicon; install_name_tool invalidates any existing one).
codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict --verbose=2 "$APP"

# 6. Disk image with the drag-to-Applications layout.
mkdir -p "$OUT"
DMG="$OUT/$PRODUCT-$VERSION-macOS-$ARCH.dmg"
ln -s /Applications "$STAGE/Applications"
rm -f "$DMG"
hdiutil create -volname "$PRODUCT $VERSION" -srcfolder "$STAGE" -fs HFS+ -format UDZO -ov "$DMG"
echo "created $DMG"
