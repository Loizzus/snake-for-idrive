#!/usr/bin/env python3
"""Builds Snake for the NBT Evo head unit into dist/. Needs: pip install ziglang pyelftools

  python build.py            the head unit's program and menu page
  python build.py --test     also builds and runs the tests (needs Linux or WSL, and pip install unicorn)
"""
import argparse, concurrent.futures, os, re, shutil, struct, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
BUILD, DIST, SRC = ROOT / "build", ROOT / "dist", ROOT / "src"
ZIG = [sys.executable, "-m", "ziglang"]

OURS = "main game draw sfx carbus most most_second display process unpack audio".split()

# strict_align: QNX ends a program that reads 2 or 4 bytes at an address that is not a multiple of that. It must be said
# here: Zig ignores -mno-unaligned-access without a word.
ARM = ["-target", "arm-freestanding-eabi", "-mcpu=generic+v7a+vfp3d16+strict_align", "-mfloat-abi=softfp",
       "-ffreestanding", "-fno-builtin", "-fsigned-char", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
       "-fno-stack-protector", "-fno-sanitize=all", "-D__QNX__", "-isystem", str(SRC / "qnx/include")]
LANGUAGE = ["-ffile-prefix-map=%s=." % ROOT, "-O2", "-fwrapv", "-fno-strict-aliasing", "-g0"]


def run(args, **kw):
    r = subprocess.run([str(a) for a in args], capture_output=True, text=True, **kw)
    if r.returncode:
        sys.exit("failed: %s\n%s%s" % (" ".join(str(a) for a in args[:12]), r.stdout, r.stderr))
    return r.stdout + r.stderr


def compile_all(jobs):
    """jobs: (source, object, flags). An object newer than its source, every header and this file is kept."""
    headers = [f for d in (SRC, ROOT / "tests") for f in d.rglob("*") if f.suffix in (".h", ".cpp", "") and f.is_file()]
    newest = max(f.stat().st_mtime for f in headers + [Path(__file__), ROOT / "tests/run_tests.py"])

    def one(job):
        source, obj, flags = job
        if obj.exists() and obj.stat().st_mtime > max(newest, source.stat().st_mtime):
            return ""
        obj.parent.mkdir(parents=True, exist_ok=True)
        cxx = source.suffix == ".cpp"
        return run(ZIG + ["c++" if cxx else "cc", "-c", source, "-o", obj] + flags)
    # Half the processors: this must not slow down whatever else the computer is doing.
    with concurrent.futures.ThreadPoolExecutor(max(1, (os.cpu_count() or 2) // 2)) as pool:
        for text in pool.map(one, jobs):
            if text.strip():
                print(text.strip())


def stub_library(name, symbols, data=()):
    """An empty library with the right name and symbols: the linker only needs to know what the car's own one offers."""
    d = BUILD / "stubs"
    d.mkdir(parents=True, exist_ok=True)
    c = d / (name + ".c")
    c.write_text("".join("char %s[4];\n" % s if s in data else "void %s(void) {}\n" % s for s in symbols))
    run(ZIG + ["cc", "-c", c, "-o", d / (name + ".o"), "-fPIC", "-w"] + ARM)
    run(ZIG + ["ld.lld", "-m", "armelf_linux_eabi", "-shared", "--hash-style=sysv", "-soname", name, "-o", d / name, d / (name + ".o")])
    return d / name


def finish_elf(path):
    """QNX 6.5's loader expects the EABI version it was built with, and no softfp/hardfp marker."""
    data = bytearray(path.read_bytes())
    struct.pack_into("<I", data, 36, 0x05000002)
    path.write_bytes(data)


LINK = ["ld.lld", "-m", "armelf_linux_eabi", "--hash-style=sysv", "--no-rosegment", "-z", "norelro", "-z", "nognustack",
        "-z", "max-page-size=4096", "-z", "common-page-size=4096", "--gc-sections", "--no-undefined", "-s"]


def build_car():
    o = BUILD / "arm"
    flags = ARM + LANGUAGE + ["-ffunction-sections", "-fdata-sections"]
    jobs = [(SRC / "snake" / (n + ".c"), o / (n + ".o"), flags + ["-Wall", "-Wextra", "-fno-math-errno"]) for n in OURS]
    pic = flags + ["-fPIC", "-fvisibility=hidden"]
    # The compiler must not turn memcpy's own helper into a call to itself.
    jobs += [(SRC / "qnx/rt.c", o / "rt.o", pic), (SRC / "qnx/rt.c", o / "rt_plugin.o", pic + ["-DPLUGIN"]),
             (SRC / "qnx/start.S", o / "start.o", ARM), (SRC / "qnx/note.S", o / "note.o", ARM),
             (SRC / "plugin/snake_plugin.cpp", o / "snake_plugin.o", pic + ["-Wall", "-fno-exceptions", "-std=c++03", "-nostdinc++",
              "-fno-threadsafe-statics", "-fno-use-cxa-atexit"])]
    compile_all(jobs)

    libc_names = [w for line in (SRC / "qnx/libc.txt").read_text().splitlines() if not line.startswith("#") for w in line.split()]
    libc = stub_library("libc.so.3", libc_names, {"_Stderr"})
    program = DIST / "Snake/nbt-snake"
    (program.parent / "menu").mkdir(parents=True, exist_ok=True)
    run(ZIG + LINK + ["-T", SRC / "qnx/program.ld", "--dynamic-linker=/usr/lib/ldqnx.so.2", "-o", program]
        + sorted(j[1] for j in jobs if j[1].name not in ("rt_plugin.o", "snake_plugin.o"))
        # The DSI library that most.c opens needs libsocket already in place.
        + [stub_library("libsocket.so.3", []),
           stub_library("libm.so.2", ["sin"]), libc])

    plugin = DIST / "Snake/menu/libSnake.so"
    frameworks = [w for w in plugin_imports(o / "snake_plugin.o", o / "rt_plugin.o") if w not in libc_names]
    app = [w for w in frameworks if "PluginApp" in w]
    std = [w for w in frameworks if w in ("_Znwj", "_ZdlPv", "_ZTVN10__cxxabiv120__si_class_type_infoE")]
    core = [w for w in frameworks if w not in app and w not in std]
    data = {w for w in frameworks if w.startswith(("_ZTI", "_ZTV"))}
    unknown = [w for w in core if not w.startswith(("_ZN3bmw", "_ZNK3bmw"))]
    if unknown:
        sys.exit("the menu page needs symbols nobody offers: %s" % unknown)
    run(ZIG + LINK + ["-T", SRC / "qnx/library.ld", "-shared", "-soname", "libSnake.so", "-o", plugin,
        o / "snake_plugin.o", o / "rt_plugin.o", o / "note.o", stub_library("libAppFramework.A.so", app, data),
        stub_library("libCoreFramework.A.so", core, data), stub_library("libstdc++.so.6", std, data), libc])
    for f in (program, plugin):
        finish_elf(f)
        print("%s: %d KB" % (f.relative_to(ROOT), f.stat().st_size // 1024))


def plugin_imports(*objects):
    from elftools.elf.elffile import ELFFile
    wanted, have = set(), set()
    for path in objects:
        with open(path, "rb") as f:
            for s in ELFFile(f).get_section_by_name(".symtab").iter_symbols():
                (wanted if s["st_shndx"] == "SHN_UNDEF" else have).add(s.name)
    return sorted(w for w in wanted - have if w)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--test", action="store_true")
    a = p.parse_args()
    build_car()
    for n in ("menu/Snake.xml", "menu/Snake.manifest", "snake.conf", "snake.sh"):
        shutil.copy(ROOT / "package" / Path(n).name, DIST / "Snake" / n)
    if a.test:
        sys.path.insert(0, str(ROOT / "tests"))
        import run_tests
        run_tests.main(sys.modules[__name__])


if __name__ == "__main__":
    main()
