#!/usr/bin/env python3
"""Download prebuilt MinGW-w64 (MSYS2 "mingw64", msvcrt/SEH/posix-threads) third-party
libraries and unpack them into a cross sysroot, resolving dependencies from the repo DB.

Usage: fetch-msys2-deps.py SYSROOT [pkg ...]
Only needs python3, curl-free stdlib (urllib) and the `zstd` command-line tool.
The packages are unpacked as SYSROOT/mingw64/{bin,include,lib,...}.
"""
import io, os, re, subprocess, sys, tarfile, urllib.request

REPO = os.environ.get("LW_MSYS2_MIRROR", "https://repo.msys2.org/mingw/mingw64")
PFX = "mingw-w64-x86_64-"
# What Libreworks links against (CMakeLists.txt) — everything else is pulled in as a dependency.
DEFAULT = ["zlib", "libpng", "libjpeg-turbo", "giflib", "libwebp", "libtiff", "libavif", "libjxl",
           "libheif", "libraw", "openexr", "imath", "libdeflate", "zstd", "libimagequant", "zopfli"]
# Toolchain / build-only packages we never want (we cross-compile with the host's MinGW gcc
# and use Qt from the Qt archives).
# The GCC runtime DLLs (gcc-libs / cc-libs, libwinpthread) ARE kept: they are the newest libstdc++ /
# libgcc_s_seh / libwinpthread of the three toolchains involved (Qt's, the host's, MSYS2's), so the
# one copy we bundle satisfies every DLL.
SKIP = {"winpthreads", "winpthreads-git", "crt", "crt-git", "headers", "headers-git", "gcc", "python", "qt6-base",
        "omp", "llvm", "llvm-libs", "glib2", "gettext", "gettext-runtime",
        "libiconv", "libsystre", "libtre", "ncurses", "bzip2-runtime"}

def get(url):
    with urllib.request.urlopen(url, timeout=120) as r:
        return r.read()

def unzstd(data):
    return subprocess.run(["zstd", "-dc"], input=data, stdout=subprocess.PIPE, check=True).stdout

def load_db():
    raw = get(f"{REPO}/mingw64.db")
    try:
        tf = tarfile.open(fileobj=io.BytesIO(raw))
    except tarfile.ReadError:
        tf = tarfile.open(fileobj=io.BytesIO(unzstd(raw)))
    pkgs, provides = {}, {}
    for m in tf.getmembers():
        if not m.name.endswith("/desc"):
            continue
        txt = tf.extractfile(m).read().decode()
        f = {}
        for blk in txt.strip().split("\n\n"):
            lines = blk.strip().split("\n")
            f[lines[0].strip("%")] = lines[1:]
        name = f["NAME"][0]
        pkgs[name] = f
        for p in f.get("PROVIDES", []):
            provides.setdefault(re.split(r"[<>=]", p)[0], name)
    return pkgs, provides

def main():
    sysroot = os.path.abspath(sys.argv[1])
    want = [PFX + p for p in (sys.argv[2:] or DEFAULT)]
    pkgs, provides = load_db()
    todo, done = list(want), []
    while todo:
        n = todo.pop()
        n = n if n in pkgs else provides.get(n, n)
        if n in done or n[len(PFX):] in SKIP:
            continue
        if n not in pkgs:
            print("warning: no package", n); continue
        done.append(n)
        for d in pkgs[n].get("DEPENDS", []):
            todo.append(re.split(r"[<>=]", d)[0])
    os.makedirs(sysroot, exist_ok=True)
    cache = os.path.join(sysroot, ".pkgcache"); os.makedirs(cache, exist_ok=True)
    with open(os.path.join(sysroot, "PACKAGES.txt"), "w") as manifest:
        for n in sorted(done):
            fn = pkgs[n]["FILENAME"][0]
            path = os.path.join(cache, fn)
            if not os.path.exists(path):
                print("fetch", fn); open(path, "wb").write(get(f"{REPO}/{fn}"))
            data = unzstd(open(path, "rb").read()) if fn.endswith(".zst") else open(path, "rb").read()
            with tarfile.open(fileobj=io.BytesIO(data)) as tf:
                tf.extractall(sysroot, members=[m for m in tf.getmembers() if not m.name.startswith(".")],
                              filter="tar" if hasattr(tarfile, "data_filter") else None)
            manifest.write(f"{n} {pkgs[n]['VERSION'][0]} {' '.join(pkgs[n].get('LICENSE', []))}\n")
    print(f"{len(done)} packages in {sysroot}/mingw64")

if __name__ == "__main__":
    main()
