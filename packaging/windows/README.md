# Windows build (cross-compiled from Linux with MinGW-w64)

`make windows` / `make bonbon-windows` build a 64-bit Windows version of Libreworks / Bonbon on a
Linux machine and package it as a self-contained folder, a zip and (if `makensis` is installed)
an NSIS installer, in `dist/windows/`.

## One-time setup (Debian 13 / Ubuntu 24.04 or newer)

    sudo apt install g++-mingw-w64-x86-64-posix cmake ninja-build pkgconf zstd python3-pip \
                     qt6-base-dev qt6-svg-dev nsis
    pip install --user aqtinstall          # or: pipx install aqtinstall

`nsis` is optional (installer). `wine` is optional (to try the result on Linux).

## Build

    make windows            # -> dist/windows/libreworks-<ver>-win64.zip (+ -setup.exe)
    make bonbon-windows     # -> dist/windows/bonbon-<ver>-win64.zip (+ -setup.exe)

The first run downloads about 1.3 GB into `win-deps/` (reused afterwards; set `LW_WIN_DEPS`
to keep it elsewhere):

| what | from |
|---|---|
| Qt 6.8.2 for MinGW 64-bit (+ qtimageformats) | Qt online archive, via `aqt install-qt windows desktop 6.8.2 win64_mingw` |
| host Qt tools of the same version | the system Qt if it is 6.8.2, else `aqt install-qt linux desktop 6.8.2 linux_gcc_64` |
| libpng, libjpeg-turbo, giflib, libwebp, libtiff, libavif, libjxl, libheif, LibRaw, OpenEXR, Imath, libdeflate, zstd, libimagequant + their dependencies, and the GCC runtime DLLs | MSYS2 `mingw64` packages (`fetch-msys2-deps.py`) |
| zopfli 1.0.3 | GitHub tarball, cross-built by `build-win.sh` |
| mozjpeg, jpegli | `third_party/archives`, cross-built as `lw-mozjpeg.dll` / `lw-jpegli.dll` |

All of it is the same ABI: x86_64, msvcrt, SEH exceptions, posix threads (winpthreads).
Variables: `LW_WIN_QT_VERSION` (6.8.2), `LW_WIN_DEPS`, `LW_WIN_BUILD`, `LW_WIN_OUT`, `JOBS`,
`LW_WIN_TESTS=1` (also build the test programs), `LW_WIN_NSIS=0` (skip the installer).

## Files

- `cmake/toolchains/mingw-w64-x86_64.cmake`: CMake toolchain file (usable on its own with
  `-DLW_WIN_QT=... -DLW_WIN_SYSROOT=...`).
- `build-win.sh`: fetches the dependencies, configures, builds and packages.
- `deploy-win.py`: copies the exe, Qt plugins (platforms/qwindows, styles/qmodernwindowsstyle,
  imageformats, iconengines) and every DLL in the import closure, then checks that every
  imported DLL is bundled or a Windows system DLL **and** that every imported symbol is
  exported by the bundled copy; writes the zip and runs makensis.
- `installer.nsi`: per-machine installer: Start-menu shortcut, `.lwd` (Libreworks) / `.bon`
  (Bonbon, plus Open-with for `.lwd`) file association, Open-with for common images, uninstaller.
- `app.rc.in`, `app.manifest`, `*.ico`: exe icon, document icon, version info, manifest.

## Notes

- libstdc++ is linked statically into our binaries; the bundled `libstdc++-6.dll` (MSYS2's,
  the newest of the toolchains involved) serves Qt and the MSYS2 DLLs.
- Settings live in the registry (`HKCU\Software\Libreworks` or `Bonbon`, Qt's default);
  styles.json lives in `%LOCALAPPDATA%\libreworks\` (or `bonbon\`).
- `--batch` prints to the console it was started from (cmd / PowerShell).
- Tablets use Qt's Windows Ink (WM_POINTER) support; no extra setup.
- UI font: the Linux builds get Noto Sans 9 pt from fontconfig, so the Windows exe embeds Noto
  Sans Regular + Bold (`fonts/`, static instances of Google Fonts' Noto Sans variable font at
  wght 400/700, SIL OFL 1.1 in `fonts/OFL.txt`) and renders text with Qt's FreeType engine
  (`QT_QPA_PLATFORM=windows:fontengine=freetype` unless you set QT_QPA_PLATFORM yourself), so
  glyph metrics and the Properties panel layout match Linux.
