#!/usr/bin/env bash
# Cross-compile Libreworks or Bonbon for 64-bit Windows from Linux with MinGW-w64, then package
# a self-contained folder + zip (and an NSIS installer when makensis is installed).
#
#   packaging/windows/build-win.sh [libreworks|bonbon]      (or: make windows / make bonbon-windows)
#
# One-time host packages (Debian 13 / Ubuntu 24.04+):
#   sudo apt install g++-mingw-w64-x86-64-posix cmake ninja-build pkgconf zstd python3-pip \
#                    qt6-base-dev qt6-tools-dev-tools nsis       # nsis optional, wine optional (smoke test)
#   pip install --user aqtinstall        (or: pipx install aqtinstall)
#
# What it downloads into $LW_WIN_DEPS (default ./win-deps, ~1.3 GB, reused between runs):
#   qt/<ver>/mingw_64     Qt for Windows/MinGW from the Qt online archive (aqtinstall)
#   qt/<ver>/gcc_64       only if the host Qt is not the same version (moc/rcc/uic must match)
#   sysroot/mingw64       MSYS2 "mingw64" prebuilt libraries (fetch-msys2-deps.py) + zopfli (built here)
#
# Environment overrides: LW_WIN_DEPS, LW_WIN_QT_VERSION (default 6.8.2), LW_WIN_BUILD (build dir),
# LW_WIN_OUT (where the zip goes, default dist/windows), JOBS.
set -euo pipefail
BRAND=${1:-libreworks}
case "$BRAND" in libreworks) CMBRAND=Libreworks ;; bonbon) CMBRAND=Bonbon ;; *) echo "usage: $0 [libreworks|bonbon]" >&2; exit 2 ;; esac
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(cd "$HERE/../.." && pwd)
DEPS=${LW_WIN_DEPS:-$SRC/win-deps}
QTV=${LW_WIN_QT_VERSION:-6.8.2}
BUILD=${LW_WIN_BUILD:-$SRC/build-win64-$BRAND}
OUT=${LW_WIN_OUT:-$SRC/dist/windows}
JOBS=${JOBS:-$(nproc)}
TC=x86_64-w64-mingw32
mkdir -p "$DEPS"

need() { command -v "$1" >/dev/null || { echo "missing: $1 ($2)" >&2; exit 1; }; }
need $TC-g++-posix "apt install g++-mingw-w64-x86-64-posix"
need cmake "apt install cmake"; need ninja "apt install ninja-build"; need zstd "apt install zstd"
need python3 "apt install python3"
command -v pkgconf >/dev/null || need pkg-config "apt install pkgconf"
AQT=(aqt); command -v aqt >/dev/null || AQT=(python3 -m aqt)
"${AQT[@]}" version >/dev/null 2>&1 || { echo "missing: aqtinstall (pip install --user aqtinstall)" >&2; exit 1; }

# 1. Qt for MinGW
WINQT=$DEPS/qt/$QTV/mingw_64
if [ ! -f "$WINQT/lib/cmake/Qt6/Qt6Config.cmake" ]; then
  "${AQT[@]}" install-qt windows desktop "$QTV" win64_mingw -m qtimageformats -O "$DEPS/qt"
fi
# Host tools of the same Qt version: the system Qt if it matches, else a Linux Qt from the archive.
HOSTV=$( (qtpaths6 --qt-query QT_VERSION || /usr/lib/qt6/bin/qtpaths --qt-query QT_VERSION) 2>/dev/null || true)
if [ "$HOSTV" = "$QTV" ]; then
  HOSTQT=/usr
else
  HOSTQT=$DEPS/qt/$QTV/gcc_64
  [ -f "$HOSTQT/lib/cmake/Qt6/Qt6Config.cmake" ] || "${AQT[@]}" install-qt linux desktop "$QTV" linux_gcc_64 -O "$DEPS/qt"
fi

# 2. third-party libraries (MSYS2 mingw64 packages: same msvcrt / SEH / posix-threads ABI as Qt's MinGW)
SYSROOT=$DEPS/sysroot/mingw64
[ -f "$DEPS/sysroot/PACKAGES.txt" ] || python3 "$HERE/fetch-msys2-deps.py" "$DEPS/sysroot"

# 3. zopfli (not packaged by MSYS2): cross-build 1.0.3 into the sysroot
if [ ! -f "$SYSROOT/include/zopfli/zopflipng_lib.h" ]; then
  ZV=1.0.3; ZT=$DEPS/zopfli-$ZV.tar.gz
  [ -f "$ZT" ] || python3 -c "import urllib.request,sys; urllib.request.urlretrieve(sys.argv[1], sys.argv[2])" \
      https://github.com/google/zopfli/archive/refs/tags/zopfli-$ZV.tar.gz "$ZT"
  echo "e955a7739f71af37ef3349c4fa141c648e8775bceb2195be07e86f8e638814bd  $ZT" | sha256sum -c -
  rm -rf "$DEPS/zopfli-src" && mkdir -p "$DEPS/zopfli-src" && tar -xzf "$ZT" -C "$DEPS/zopfli-src" --strip-components=1
  cmake -S "$DEPS/zopfli-src" -B "$DEPS/zopfli-build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DCMAKE_TOOLCHAIN_FILE="$SRC/cmake/toolchains/mingw-w64-x86_64.cmake" -DLW_WIN_SYSROOT="$SYSROOT" \
        -DBUILD_SHARED_LIBS=ON -DZOPFLI_BUILD_SHARED=ON -DCMAKE_INSTALL_PREFIX="$SYSROOT"
  cmake --build "$DEPS/zopfli-build" -j"$JOBS"
  cmake --install "$DEPS/zopfli-build"
  mkdir -p "$SYSROOT/include/zopfli"
  mv -f "$SYSROOT/include/zopflipng_lib.h" "$SYSROOT/include/zopfli.h" "$SYSROOT/include/zopfli/" 2>/dev/null || true
fi

# 4. configure + build the app (tests are not built for Windows by default: LW_WIN_TESTS=1 builds them)
cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DLW_BRAND=$CMBRAND \
      -DCMAKE_TOOLCHAIN_FILE="$SRC/cmake/toolchains/mingw-w64-x86_64.cmake" \
      -DLW_WIN_QT="$WINQT" -DLW_WIN_SYSROOT="$SYSROOT" -DQT_HOST_PATH="$HOSTQT"
if [ "${LW_WIN_TESTS:-0}" = 1 ]; then cmake --build "$BUILD" -j"$JOBS"
else cmake --build "$BUILD" -j"$JOBS" --target "$BRAND"; fi

# 5. stage DLLs/plugins, zip, installer
VER=$(sed -n 's/^project(Libreworks VERSION \([0-9.]*\).*/\1/p' "$SRC/CMakeLists.txt")
python3 "$HERE/deploy-win.py" --exe "$BUILD/$BRAND.exe" --brand "$BRAND" --version "$VER" \
        --qt "$WINQT" --sysroot "$SYSROOT" --jpeg-dir "$BUILD/jpeg-encoders" --src "$SRC" --out "$OUT"
