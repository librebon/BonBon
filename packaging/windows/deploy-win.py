#!/usr/bin/env python3
"""Stage a Windows build into a self-contained folder: the exe, the private JPEG encoder DLLs,
the Qt plugins it needs, and every DLL in the import closure (found by walking `objdump -p`),
then zip it and, when makensis exists, build an NSIS installer.

Fails if any imported DLL is neither bundled nor a Windows system DLL.
"""
import argparse, os, re, shutil, subprocess, sys, zipfile

TC = "x86_64-w64-mingw32"
SYSTEM = set("""kernel32 user32 gdi32 gdiplus advapi32 shell32 ole32 oleaut32 ws2_32 msvcrt comdlg32 comctl32 winmm
version userenv netapi32 mpr authz imm32 dwmapi uxtheme setupapi shlwapi crypt32 bcrypt bcryptprimitives wtsapi32
d3d11 d3d12 dxgi d3d9 dcomp opengl32 dwrite d2d1 secur32 ncrypt iphlpapi dnsapi winhttp wininet rpcrt4 shcore usp10
msimg32 cfgmgr32 powrprof ntdll propsys hid windowscodecs winspool.drv synchronization dbghelp psapi normaliz
mscms wldap32 credui msi glu32 avrt mfplat mf mfreadwrite ksuser""".split())

def is_system(n):
    l = n.lower()
    return l.startswith(("api-ms-win-", "ext-ms-")) or l[:-4] in SYSTEM

_od = {}
def objdump(path):
    if path not in _od:
        _od[path] = subprocess.run([TC + "-objdump", "-p", path], stdout=subprocess.PIPE, text=True, check=True).stdout
    return _od[path]

def imports(path):
    return re.findall(r"DLL Name: (\S+)", objdump(path))

def imported_symbols(path):
    """{dll_lower: {symbol, ...}} for by-name imports"""
    res = {}
    for blk in objdump(path).split("\tDLL Name: ")[1:]:
        lines = blk.split("\n")
        syms = res.setdefault(lines[0].strip().lower(), set())
        for l in lines[2:]:
            if not l.strip():
                break
            m = re.match(r"\s*[0-9a-f]+\s+\S+\s+[0-9a-f]+\s+(\S+)$", l)
            if m:
                syms.add(m.group(1))
    return res

def exported_symbols(path):
    return set(re.findall(r"^\s*\[\s*\d+\]\s+\+base\[\s*\d+\]\s+[0-9a-f]+\s+(\S+)", objdump(path), re.M))

def main():
    ap = argparse.ArgumentParser()
    for a in ("exe", "brand", "version", "qt", "sysroot", "jpeg-dir", "src", "out"):
        ap.add_argument("--" + a, required=a != "jpeg-dir")
    a = ap.parse_args()
    pretty = {"libreworks": "Libreworks", "bonbon": "Bonbon"}[a.brand]
    name = f"{a.brand}-{a.version}-win64"
    stage = os.path.join(a.out, name)
    shutil.rmtree(stage, ignore_errors=True)
    os.makedirs(stage)
    strip = TC + "-strip"
    shutil.copy2(a.exe, stage)
    subprocess.run([strip, os.path.join(stage, os.path.basename(a.exe))], check=True)
    if a.jpeg_dir and os.path.isdir(a.jpeg_dir):
        os.makedirs(os.path.join(stage, "jpeg-encoders"))
        for f in sorted(os.listdir(a.jpeg_dir)):
            if f.endswith(".dll"):
                d = os.path.join(stage, "jpeg-encoders", f)
                shutil.copy2(os.path.join(a.jpeg_dir, f), d)
                subprocess.run([strip, "--strip-unneeded", d], check=True)
    # libheif codec plugins, when the MSYS2 build ships them as separate DLLs.
    # Windows libheif often links the codecs directly (libde265 / libx265 / dav1d), in which
    # case there is no plugin directory and the DLL closure below still bundles those codecs.
    # The app looks for <exe>/libheif/plugins (HeifIO.cpp).
    heif_plugin_dirs = [
        os.path.join(a.sysroot, "lib", "libheif", "plugins"),
        os.path.join(a.sysroot, "lib", "libheif"),
        os.path.join(a.sysroot, "bin", "libheif", "plugins"),
    ]
    heif_plugins = []
    for hd in heif_plugin_dirs:
        if not os.path.isdir(hd):
            continue
        for f in sorted(os.listdir(hd)):
            if f.lower().endswith(".dll") and f.lower().startswith("libheif"):
                heif_plugins.append(os.path.join(hd, f))
        if heif_plugins:
            break
    if heif_plugins:
        dst_dir = os.path.join(stage, "libheif", "plugins")
        os.makedirs(dst_dir, exist_ok=True)
        for srcp in heif_plugins:
            d = os.path.join(dst_dir, os.path.basename(srcp))
            shutil.copy2(srcp, d)
            subprocess.run([strip, "--strip-unneeded", d], check=True)
        print(f"bundled {len(heif_plugins)} libheif plugin(s) in libheif/plugins")
    else:
        print("no separate libheif plugin DLLs in the sysroot (codecs are linked into libheif.dll)")

    # Qt plugins: platform, Windows 11/10 style, image formats, SVG icons
    plug = os.path.join(a.qt, "plugins")
    for sub, keep in (("platforms", ["qwindows.dll"]), ("styles", None), ("imageformats", None), ("iconengines", None)):
        sd = os.path.join(plug, sub)
        if not os.path.isdir(sd):
            continue
        os.makedirs(os.path.join(stage, sub), exist_ok=True)
        for f in sorted(os.listdir(sd)):
            if f.endswith(".dll") and not f.endswith("d.dll.debug") and (keep is None or f in keep):
                shutil.copy2(os.path.join(sd, f), os.path.join(stage, sub, f))
    # Qt TLS backends (Help > Check for Updates uses HTTPS): Schannel (Windows' own TLS) and
    # OpenSSL as fallback. Their DLL imports join the closure below.
    tls = os.path.join(plug, "tls")
    if os.path.isdir(tls):
        os.makedirs(os.path.join(stage, "tls"), exist_ok=True)
        for f in ("qschannelbackend.dll", "qopensslbackend.dll", "qcertonlybackend.dll"):
            if os.path.exists(os.path.join(tls, f)):
                shutil.copy2(os.path.join(tls, f), os.path.join(stage, "tls", f))
    # DLL closure: GCC runtime + third-party from the sysroot (newest libstdc++), Qt from Qt's bin
    search = [os.path.join(a.sysroot, "bin"), os.path.join(a.qt, "bin")]
    bundled = {f.lower() for f in os.listdir(stage)}
    system, missing, queue = set(), set(), []
    for root, _, files in os.walk(stage):
        queue += [os.path.join(root, f) for f in files if f.endswith((".exe", ".dll"))]
    seen = set()
    while queue:
        pe = queue.pop()
        if pe in seen:
            continue
        seen.add(pe)
        for dll in imports(pe):
            l = dll.lower()
            if l in bundled:
                continue
            src = next((os.path.join(d, f) for d in search for f in os.listdir(d) if f.lower() == l), None)
            if src:
                dst = os.path.join(stage, os.path.basename(src))
                shutil.copy2(src, dst)
                bundled.add(l)
                queue.append(dst)
            elif is_system(dll):
                system.add(l)
            else:
                missing.add(f"{dll} (needed by {os.path.relpath(pe, stage)})")
    if missing:
        sys.exit("unresolved DLLs:\n  " + "\n  ".join(sorted(missing)))
    # Symbol-level check: every by-name import from a bundled DLL must be exported by the copy we
    # ship (PE has no symbol versioning, so a too-old/too-new runtime only fails at load time).
    where = {}
    for root, _, files in os.walk(stage):
        for f in files:
            if f.endswith(".dll"):
                where.setdefault(f.lower(), os.path.join(root, f))
    bad = []
    for pe in sorted(seen):
        for dll, syms in imported_symbols(pe).items():
            if dll in where and syms:
                lack = syms - exported_symbols(where[dll])
                if lack:
                    bad.append(f"{os.path.relpath(pe, stage)} -> {dll}: {', '.join(sorted(lack)[:5])}")
    if bad:
        sys.exit("imports not exported by the bundled DLLs:\n  " + "\n  ".join(bad))
    # text files
    shutil.copy2(os.path.join(a.src, "LICENSE"), os.path.join(stage, "LICENSE.txt"))
    shutil.copy2(os.path.join(a.src, "packaging/windows/fonts/OFL.txt"), os.path.join(stage, "NotoSans-OFL.txt"))
    pk = os.path.join(os.path.dirname(a.sysroot), "PACKAGES.txt")
    with open(os.path.join(stage, "THIRD-PARTY.txt"), "w", newline="\r\n") as t:
        t.write(f"{pretty} {a.version} for Windows bundles these libraries (name version licence):\n\n")
        t.write(f"Qt {os.path.basename(os.path.dirname(a.qt))} (LGPL-3.0) from the Qt online archive\n")
        t.write("Noto Sans Regular + Bold (SIL OFL 1.1, see NotoSans-OFL.txt), built into the exe\n")
        t.write("zopfli 1.0.3 (Apache-2.0), mozjpeg 4.1.5 (IJG/BSD), jpegli (BSD-3-Clause) built from source\n")
        if os.path.exists(pk):
            t.write("MSYS2 mingw64 packages (https://packages.msys2.org):\n" + open(pk).read())
    with open(os.path.join(stage, "DLL-CLOSURE.txt"), "w", newline="\r\n") as t:
        t.write("Windows system DLLs imported (not bundled):\n" + "\n".join(sorted(system)) + "\n")
    # zip
    z = os.path.join(a.out, name + ".zip")
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for root, _, files in os.walk(stage):
            for f in sorted(files):
                p = os.path.join(root, f)
                zf.write(p, os.path.relpath(p, a.out))
    print(f"staged {len(seen)} PE files ({len(bundled)} bundled), system DLLs: {', '.join(sorted(system))}")
    print("wrote", z)
    if shutil.which("makensis") and os.environ.get("LW_WIN_NSIS", "1") == "1":
        nsi = os.path.join(os.path.dirname(os.path.abspath(__file__)), "installer.nsi")
        ext = "bon" if a.brand == "bonbon" else "lwd"
        inst = os.path.join(a.out, f"{a.brand}-{a.version}-win64-setup.exe")
        icon = os.path.join(os.path.dirname(nsi), a.brand + ".ico")
        subprocess.run(["makensis", "-V2", f"-DPRODUCT={pretty}", f"-DEXE={a.brand}", f"-DVERSION={a.version}",
                        f"-DSTAGE={os.path.abspath(stage)}", f"-DOUTFILE={os.path.abspath(inst)}", f"-DDOCEXT={ext}",
                        f"-DICON={icon}", nsi], check=True)
        print("wrote", inst)

if __name__ == "__main__":
    main()
