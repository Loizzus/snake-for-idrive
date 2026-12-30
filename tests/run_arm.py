"""Runs the finished ARM files in a CPU emulator (pip install unicorn), with the C library, screen and iDrive played by
Python. This checks what the PC build cannot: the start-up code, the relocations, the ARM helper functions and the calls
between the compiled code and libraries built by another compiler.

  python tests/run_arm.py unpack        lets the program unpack what the installer sends
  python tests/run_arm.py game          starts the game, plays, saves and ends on SIGTERM; writes build/test/arm.ppm
  python tests/run_arm.py page          the menu page: created by iDrive, focus starts Snake, losing it ends Snake
  python tests/run_arm.py math          the division helpers against Python
"""
import array, ctypes, math, os, random, re, struct, subprocess, sys, tempfile, time
from pathlib import Path
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_PROT_ALL
from unicorn.arm_const import *
from unicorn import UC_HOOK_BLOCK, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE

ROOT = Path(__file__).resolve().parent.parent
STUBS, DATA, HEAP, STACK = 0x70000000, 0x71000000, 0x20000000, 0x7F000000
HEAP_SIZE = 256 << 20           # blocks are only used again for the same size, so this is far more than the game needs
STACK_SIZE = 512 * 1024         # what QNX gives the main thread
M32 = 0xFFFFFFFF


class Fault(ctypes.Structure):          # as in align.c
    _fields_ = [("address", ctypes.c_uint64), ("size", ctypes.c_uint32), ("pc", ctypes.c_uint32), ("reg_read", ctypes.c_void_p),
                ("stop", ctypes.c_void_p), ("pc_register", ctypes.c_int32)]


def access_checker():
    """align.c, built for this computer. Several tests may start at once: each builds its own, the first one stays."""
    global checker
    if not checker:
        source = Path(__file__).with_name("align.c")
        lib = ROOT / "build/test" / ("align-%d.dll" % source.stat().st_mtime)
        if not lib.exists():
            lib.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=lib.parent) as d:
                subprocess.run([sys.executable, "-m", "ziglang", "cc", "-shared", "-O2", "-o", Path(d) / "align.dll", source], check=True)
                try:
                    os.rename(Path(d) / "align.dll", lib)
                except OSError:
                    assert lib.exists()
        checker = ctypes.CDLL(str(lib))
    return checker.check_access


checker = None


class Machine:
    def __init__(self, path, base=0):
        self.uc = uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        uc.mem_map(STUBS, 0x10000)
        uc.mem_map(DATA, 0x10000)
        uc.mem_map(HEAP, HEAP_SIZE)
        uc.mem_map(STACK - STACK_SIZE, STACK_SIZE)
        uc.reg_write(UC_ARM_REG_C1_C0_2, uc.reg_read(UC_ARM_REG_C1_C0_2) | 0xF << 20)
        uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        self.heap, self.names, self.done, self.base = HEAP, [], None, base
        self.sizes, self.free_blocks = {}, {}
        self.f = f = ELFFile(open(path, "rb"))
        for s in f.iter_segments():
            if s["p_type"] == "PT_LOAD":
                a = base + s["p_vaddr"]
                uc.mem_map(a & ~4095, ((a & 4095) + s["p_memsz"] + 4095) & ~4095, UC_PROT_ALL)
                uc.mem_write(a, s.data())
        self.link(self.find_dynamic())
        self.watch_alignment()
        uc.hook_add(UC_HOOK_CODE, self.imported, begin=STUBS, end=STUBS + 0xFFFF)

    def watch_alignment(self):
        from unicorn.unicorn_py3.unicorn import uclib
        address = lambda f: ctypes.cast(f, ctypes.c_void_p).value
        self.fault = Fault(0, 0, 0, address(uclib.uc_reg_read), address(uclib.uc_emu_stop), UC_ARM_REG_PC)
        add = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p,
                               ctypes.c_uint64, ctypes.c_uint64)(address(uclib.uc_hook_add))
        hook = ctypes.c_size_t()
        assert add(self.uc._uch, ctypes.byref(hook), UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, address(access_checker()),
                   ctypes.addressof(self.fault), 1, 0) == 0

    def run(self, begin, until):
        self.uc.emu_start(begin, until)
        f = self.fault
        assert not f.size, "SIGBUS in the car: ip=%08x reads or writes %d bytes at %08x" % (f.pc - self.base, f.size, f.address)

    def find_dynamic(self):
        """Where the car's loader finds the dynamic section. For a library it reads the headers from the file. For a
        program it knows only what the kernel passes on, and the kernel passes the headers on only from PT_PHDR."""
        headers = [(s["p_type"], s["p_vaddr"]) for s in self.f.iter_segments()]
        if self.f.header.e_type == "ET_EXEC":
            table = next((s for s in self.f.iter_segments() if s["p_type"] == "PT_PHDR"), None)
            assert table, "SIGSEGV in the car's loader, ref=00000000: the program has no PT_PHDR"
            raw = [struct.unpack("<8I", self.uc.mem_read(table["p_vaddr"] + 32 * i, 32)) for i in range(table["p_memsz"] // 32)]
            headers = [({2: "PT_DYNAMIC"}.get(h[0]), h[2]) for h in raw]
        return self.base + next(a for kind, a in headers if kind == "PT_DYNAMIC")

    def link(self, at):
        """Relocates as the car's loader does: from the dynamic section in memory, never from the section table."""
        tags = {}
        while self.r32(at):
            tags[self.r32(at)] = self.r32(at + 4)
            at += 8
        strings, symbols, table = (self.base + tags[t] for t in (5, 6, 4))      # DT_STRTAB, DT_SYMTAB, DT_HASH
        buckets, count = self.r32(table), self.r32(table + 4)
        symbol = lambda i: (self.text(strings + self.r32(symbols + 16 * i)), self.r32(symbols + 16 * i + 4), self.r32(symbols + 16 * i + 12) >> 16)

        def lookup(name):
            h = 0
            for c in name.encode():
                h = (h << 4) + c
                h = (h ^ (h & 0xF0000000) >> 24) & 0x0FFFFFFF
            i = self.r32(table + 8 + 4 * (h % buckets))
            while i and symbol(i)[0] != name:
                i = self.r32(table + 8 + 4 * (buckets + i))
            return self.base + symbol(i)[1] if i and symbol(i)[2] else 0

        self.exports = {}
        for i in range(1, count):
            name, _, section = symbol(i)
            if section and name:
                self.exports[name] = lookup(name)
                assert self.exports[name], "not in the hash table: " + name
        for start, size in ((17, 18), (23, 2)):         # DT_REL, DT_RELSZ and DT_JMPREL, DT_PLTRELSZ
            for r in range(self.base + tags.get(start, 0), self.base + tags.get(start, 0) + tags.get(size, 0), 8):
                at, info = self.base + self.r32(r), self.r32(r + 4)
                if info & 255 == 23:                    # RELATIVE
                    self.w32(at, self.r32(at) + self.base)
                else:
                    name = symbol(info >> 8)[0]
                    self.w32(at, (lookup(name) or self.stub(name)) + (self.r32(at) if info & 255 == 2 else 0))

    def stub(self, name):
        if name.startswith(("_ZTV", "_ZTI", "_Stderr")):
            return DATA + 0x100 * (hash(name) % 200)
        if name not in self.names:
            self.names.append(name)
            self.uc.mem_write(STUBS + 4 * self.names.index(name), bytes.fromhex("1eff2fe1"))     # bx lr
        return STUBS + 4 * self.names.index(name)

    def r32(self, a): return struct.unpack("<I", self.uc.mem_read(a, 4))[0]
    def w32(self, a, v): self.uc.mem_write(a, struct.pack("<I", v & M32))

    def text(self, a):
        out = bytearray()
        while True:
            c = self.uc.mem_read(a, 1)[0]
            if not c:
                return out.decode("latin-1")
            out.append(c)
            a += 1

    def arg(self, i):
        return self.uc.reg_read(UC_ARM_REG_R0 + i) if i < 4 else self.r32(self.uc.reg_read(UC_ARM_REG_SP) + 4 * (i - 4))

    def imported(self, uc, address, size, _):
        name = self.names[(address - STUBS) // 4]
        self.lowest = min(self.lowest, uc.reg_read(UC_ARM_REG_SP))
        assert uc.reg_read(UC_ARM_REG_SP) % 8 == 0, "the stack is not aligned at a call of " + name
        result = getattr(self, "do_" + name)()
        if result is not None:
            uc.reg_write(UC_ARM_REG_R0, result & M32)
        high, self.high = self.high, None
        for r in (UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R12):    # a real library uses these freely
            uc.reg_write(r, 0xDEAD0000 + address % 4096)
        if high is not None:
            uc.reg_write(UC_ARM_REG_R1, high)

    def call(self, address, *args, wide=False):
        for i, a in enumerate(args[:4]):
            self.uc.reg_write(UC_ARM_REG_R0 + i, a & M32)
        sp = STACK - 0x1000
        for i, a in enumerate(args[4:]):
            self.w32(sp + 4 * i, a)
        self.uc.reg_write(UC_ARM_REG_SP, sp)
        self.uc.reg_write(UC_ARM_REG_LR, STUBS + 0xF000)
        self.run(address, STUBS + 0xF000)
        lo = self.uc.reg_read(UC_ARM_REG_R0)
        return lo | self.uc.reg_read(UC_ARM_REG_R1) << 32 if wide else lo

    high = None     # the second half of a double that a function returns
    # ---- libc ----
    def do_malloc(self):
        n = (self.arg(0) + 15) & ~7
        if self.free_blocks.get(n):
            return self.free_blocks[n].pop()
        a = self.heap
        self.heap += n
        assert self.heap < HEAP + (HEAP_SIZE), "out of memory"
        self.sizes[a] = n
        self.uc.mem_write(a, b"\xA5" * min(n, 4096))        # fresh memory is not zero
        return a
    def do_free(self):
        a = self.arg(0)
        if a: self.free_blocks.setdefault(self.sizes[a], []).append(a)
    do__Znwj, do__ZdlPv = do_malloc, do_free
    def do_calloc(self):
        n = self.arg(0) * self.arg(1)
        self.uc.reg_write(UC_ARM_REG_R0, n)
        a = self.do_malloc()
        self.uc.mem_write(a, bytes(n))
        return a
    def do_realloc(self):
        old, n = self.arg(0), self.arg(1)
        self.uc.reg_write(UC_ARM_REG_R0, n)
        a = self.do_malloc()
        if old:
            self.uc.mem_write(a, bytes(self.uc.mem_read(old, min(n, self.sizes[old]))))
            self.free_blocks.setdefault(self.sizes[old], []).append(old)
        return a
    def do_memcpy(self):
        d, s, n = self.arg(0), self.arg(1), self.arg(2)
        if n: self.uc.mem_write(d, bytes(self.uc.mem_read(s, n)))
    do_memmove = do_memcpy
    def do_memset(self):
        if self.arg(2): self.uc.mem_write(self.arg(0), bytes([self.arg(1) & 255]) * self.arg(2))
    def do_memcmp(self):
        a, b = [bytes(self.uc.mem_read(self.arg(i), self.arg(2))) for i in (0, 1)]
        return self.compare(a, b)
    def do_strlen(self): return len(self.text(self.arg(0)))
    def put(self, a, s): self.uc.mem_write(a, s.encode("latin-1") + b"\0")
    def compare(self, a, b): return (a > b) - (a < b)
    def do_strcmp(self): return self.compare(self.text(self.arg(0)), self.text(self.arg(1)))
    def do_strcasecmp(self): return self.compare(self.text(self.arg(0)).lower(), self.text(self.arg(1)).lower())
    def do_strncmp(self): n = self.arg(2); return self.compare(self.text(self.arg(0))[:n], self.text(self.arg(1))[:n])
    def do_strncasecmp(self): n = self.arg(2); return self.compare(self.text(self.arg(0))[:n].lower(), self.text(self.arg(1))[:n].lower())
    def do_strcpy(self): self.put(self.arg(0), self.text(self.arg(1)))
    def do_strncpy(self): n = self.arg(2); self.uc.mem_write(self.arg(0), self.text(self.arg(1)).encode("latin-1")[:n].ljust(n, b"\0"))
    def find(self, i): return self.arg(0) + i if i >= 0 else 0
    def do_strchr(self): return self.find((self.text(self.arg(0)) + "\0").find(chr(self.arg(1) & 255)))
    def do_strrchr(self): return self.find((self.text(self.arg(0)) + "\0").rfind(chr(self.arg(1) & 255)))
    def do_strstr(self): return self.find(self.text(self.arg(0)).find(self.text(self.arg(1))))
    def do_strcspn(self): s, bad = self.text(self.arg(0)), self.text(self.arg(1)); return next((i for i, c in enumerate(s) if c in bad), len(s))
    def do_strdup(self):
        s = self.text(self.arg(0))
        self.uc.reg_write(UC_ARM_REG_R0, len(s) + 1)
        a = self.do_malloc()
        self.put(a, s)
        return a
    def do_atoi(self): m = re.match(r"\s*[-+]?\d+", self.text(self.arg(0))); return int(m[0]) if m else 0
    def do___get_errno_ptr(self): return DATA + 0xF000

    def format(self, fmt, next_arg):
        def one(m):
            flags, width, prec, length, c = m.groups()
            if c == "%": return "%"
            if width == "*": width = str(next_arg())
            if prec == ".*": prec = ".%d" % next_arg()
            if c in "fg": raise AssertionError("floating point output is not covered")
            v = next_arg()
            if c == "s":
                s = self.text(v)
                return ("%" + flags + width + "s") % (s[:int(prec[1:])] if prec else s)
            if c == "c": return chr(v & 255)
            if c in "di" and v >> 31: v -= 1 << 32
            return ("%" + flags + width + (prec or "") + {"i": "d", "u": "d", "p": "x"}.get(c, c)) % v
        return re.sub(r"%([-+ 0#]*)(\d*|\*)(\.\d+|\.\*)?([lhz]*)([a-zA-Z%])", one, fmt)
    def variadic(self, first):
        i = iter(range(first, 99))
        return lambda: self.arg(next(i))
    def list(self, a):
        i = iter(range(99))
        return lambda: self.r32(a + 4 * next(i))
    def limited(self, a, n, s):
        if n: self.put(a, s[:n - 1])
        return len(s)
    def log(self, s): self.output += s
    output = ""
    def do_printf(self): self.log(self.format(self.text(self.arg(0)), self.variadic(1)))
    def do_fprintf(self): self.log(self.format(self.text(self.arg(1)), self.variadic(2)))
    def do_vfprintf(self): self.log(self.format(self.text(self.arg(1)), self.list(self.arg(2))))
    def do_snprintf(self): return self.limited(self.arg(0), self.arg(1), self.format(self.text(self.arg(2)), self.variadic(3)))
    def do_vsnprintf(self): return self.limited(self.arg(0), self.arg(1), self.format(self.text(self.arg(2)), self.list(self.arg(3))))
    def do_puts(self): self.log(self.text(self.arg(0)) + "\n")
    def do_putchar(self): self.log(chr(self.arg(0) & 255))
    def do_fflush(self): return 0
    # ---- time, threads, signals ----
    clock, lowest = 5000, STACK
    def do_clock_gettime(self):
        assert self.arg(0) == 2, "clock"
        ms = int(self.clock)
        self.clock += 0.05
        self.uc.mem_write(self.arg(1), struct.pack("<II", ms // 1000, ms % 1000 * 1000000))
        return 0
    def nothing(self): return 0
    do_pthread_mutex_init = do_pthread_mutex_lock = do_pthread_mutex_unlock = do_close = nothing


class Game(Machine):
    """The program, from its entry point as the loader leaves things."""
    def __init__(self, files, *args):
        super().__init__(ROOT / "dist/Snake/nbt-snake")
        self.args, self.files, self.open_files, self.next_file = ("/snake/nbt-snake", *args), files, {}, 0x5000
        self.thread, self.state, self.heard, self.connected, self.instructions = None, None, bytearray(), False, 0
        self.handlers, self.frames, self.after, self.cwd, self.picture = {}, 0, None, "/", None

    def start(self):
        strings, words = STACK - 0x400, []
        for s in (*self.args, "PATH=/bin"):
            self.put(strings, s)
            words.append(strings)
            strings += 64
        sp = STACK - 0x800
        # argc, argv, envp, auxiliary vector
        self.uc.mem_write(sp, struct.pack("<%dI" % (len(words) + 7), len(words) - 1, *words[:-1], 0, words[-1], 0, 6, 4096, 0, 0))
        self.sp0 = sp
        self.uc.reg_write(UC_ARM_REG_SP, sp)
        self.uc.reg_write(UC_ARM_REG_R0, 0x1234)
        self.run(self.f.header.e_entry, 0)
        if self.done is None and self.thread:
            self.play_sound()
            self.run(self.uc.reg_read(UC_ARM_REG_PC), 0)

    def do__init_libc(self):
        n = len(self.args)
        assert self.arg(0) == n and self.arg(1) == self.sp0 + 4 and self.arg(2) == self.sp0 + 8 + 4 * n, "argc, argv, envp"
        assert self.r32(self.arg(3)) == 6 and self.arg(4) == 0x1234, "auxv, exit function"
    def do_exit(self):
        self.done = self.arg(0)
        self.uc.emu_stop()
    def do_signal(self): self.handlers[self.arg(0)] = self.arg(1); return 0
    def do_getppid(self): return 1
    def do_unsetenv(self): return 0
    def do_getenv(self): return 0
    def do_setenv(self): assert self.text(self.arg(0)) == "GRAPHICS_ROOT"; return 0
    def do_dlopen(self): return 88 if self.text(self.arg(0)).endswith(("/libasound.so", "libscreen.so.1")) else 0
    def do_dlerror(self): return 0
    def do_dlsym(self): return self.stub(self.text(self.arg(1)))
    def do_usleep(self):
        self.clock += self.arg(0) / 1000 + (3000 if self.frames == 1 else 0)     # the wait for the car takes one picture
        if self.frames >= 3 and self.thread and self.sound_blocks:
            self.uc.emu_stop()      # start() lets the sound play, then comes back here
            return 0
        if self.frames >= self.last_frame and 15 in self.handlers:
            self.uc.reg_write(UC_ARM_REG_R0, 15)
            self.uc.reg_write(UC_ARM_REG_PC, self.handlers.pop(15))     # returns to where usleep would have
        return None

    # ---- the sound thread, run in one go in the middle of the game ----
    sound_blocks = 60
    def do_pthread_create(self):
        self.thread = self.arg(2), self.arg(3)
        return 0
    def play_sound(self):
        (f, a), self.thread = self.thread, None
        before = self.uc.context_save()
        self.uc.mem_map(0x60000000, 0x20000)
        self.uc.reg_write(UC_ARM_REG_SP, 0x60020000)
        self.uc.reg_write(UC_ARM_REG_R0, a)
        self.uc.reg_write(UC_ARM_REG_LR, STUBS + 0xF000)
        lowest, self.lowest = self.lowest, 0x60020000
        count = self.uc.hook_add(UC_HOOK_BLOCK, self.count_block)
        self.run(f, STUBS + 0xF000)
        self.uc.hook_del(count)
        self.instructions = 0
        self.sound_stack, self.lowest = 0x60020000 - self.lowest, lowest
        self.uc.context_restore(before)
    def count_block(self, uc, address, size, _): self.instructions += size // 4
    def do_sin(self): return self.real(math.sin)
    def do_log10(self): return self.real(math.log10)
    def do_pow(self): return self.real(math.pow, 2)
    def real(self, f, n=1):         # doubles travel in pairs of ordinary registers
        v = f(*struct.unpack("<%dd" % n, struct.pack("<%dI" % (2 * n), *(self.arg(i) for i in range(2 * n)))))
        lo, self.high = struct.unpack("<2I", struct.pack("<d", v))
        return lo
    def do_open(self): return 9
    def do_spawn(self):
        argv = [self.text(self.r32(self.arg(4) + 4 * i)) for i in range(3)]
        assert self.arg(1) == 3 and argv[0].endswith("audioconn") and argv[2] == "0xb8" and argv[1] in ("-b", "-r"), argv
        self.connected = argv[1] == "-b"
        return 321
    def do_waitpid(self): self.w32(self.arg(1), 0); return self.arg(0)
    def do_snd_pcm_open_preferred(self): assert self.arg(3) == 1; self.w32(self.arg(0), 0x6666); self.state = "open"; return 0
    def do_snd_pcm_plugin_params(self):
        p = struct.unpack("<188i", self.uc.mem_read(self.arg(1), 752))
        assert self.arg(0) == 0x6666 and self.state == "open"
        assert {4 * i: v for i, v in enumerate(p) if v} == {4: 1, 24: 1, 28: 4, 32: 44100, 36: 2, 472: 2, 476: 1, 488: 4096, 492: 1, 496: 5}, p
        self.state = "set"
        return 0
    def do_snd_pcm_plugin_prepare(self): assert self.state == "set"; self.state = "ready"; return 0
    def do_snd_pcm_plugin_write(self):
        assert self.state == "ready" and self.connected and self.arg(2) == 4096
        self.heard += self.uc.mem_read(self.arg(1), 4096)
        self.sound_blocks -= 1
        if not self.sound_blocks:
            self.uc.emu_stop()
        return 4096

    # ---- files ----
    def path(self, a):
        s = self.text(a)
        return "/" + "/".join(p for p in (s if s[0] == "/" else self.cwd + "/" + s).split("/") if p not in ("", "."))
    def do_access(self): return 0 if self.path(self.arg(0)) in self.files else -1
    def do_mkdir(self): return 0
    def do_chdir(self): self.cwd = self.path(self.arg(0)); return 0
    def do_fopen(self):
        p, mode = self.path(self.arg(0)), self.text(self.arg(1))
        if mode[0] == "w": self.files[p] = bytearray()
        if p not in self.files: return 0
        self.next_file += 16
        self.open_files[self.next_file] = [self.files[p], 0]
        return self.next_file
    def do_fclose(self): del self.open_files[self.arg(0)]; return 0
    def do_fseek(self):
        f, whence = self.open_files[self.arg(0)], self.arg(2)
        f[1] = self.arg(1) + (len(f[0]) if whence == 2 else f[1] if whence == 1 else 0) & M32
        return 0
    def do_ftell(self): return self.open_files[self.arg(0)][1]
    def do_fread(self):
        f = self.open_files[self.arg(3)]
        size, n = self.arg(1), self.arg(2)
        part = f[0][f[1]:f[1] + size * n]
        self.uc.mem_write(self.arg(0), bytes(part))
        f[1] += len(part)
        return len(part) // size if size else 0
    def do_fwrite(self):
        f, n = self.open_files[self.arg(3)], self.arg(1) * self.arg(2)
        f[0][f[1]:f[1] + n] = self.uc.mem_read(self.arg(0), n)
        f[1] += n
        return self.arg(2)
    def do_fscanf(self):
        f = self.open_files[self.arg(0)]
        assert self.text(self.arg(1)) == "%d %d %d"
        numbers = bytes(f[0]).split()
        for i, n in enumerate(numbers[:3]): self.w32(self.arg(2 + i), int(n))
        return len(numbers[:3])
    def do_fgetc(self):
        f = self.open_files[self.arg(0)]
        f[1] += 1
        return f[0][f[1] - 1] if f[1] <= len(f[0]) else -1
    def do_fgets(self):
        f = self.open_files[self.arg(2)]
        line = bytes(f[0][f[1]:f[1] + self.arg(1) - 1]).split(b"\n")[0]
        if f[1] >= len(f[0]): return 0
        line += f[0][f[1] + len(line):f[1] + len(line) + 1]
        f[1] += len(line)
        self.uc.mem_write(self.arg(0), line + b"\0")
        return self.arg(0)
    def do_remove(self): return 0 if self.files.pop(self.path(self.arg(0)), None) is not None else -1
    def do_rename(self): self.files[self.path(self.arg(1))] = self.files.pop(self.path(self.arg(0))); return 0

    # ---- libscreen ----
    def object(self): self.w32(self.arg(0), 0x4444); return 0
    do_screen_create_context = do_screen_create_window_type = object
    do_screen_create_window_group = do_screen_destroy_window = do_screen_destroy_context = Machine.nothing
    do_screen_set_window_property_iv = do_screen_set_window_property_cv = do_screen_set_window_property_pv = Machine.nothing
    def do_screen_get_context_property_iv(self): self.w32(self.arg(2), 1); return 0
    def do_screen_get_context_property_pv(self): self.w32(self.arg(2), 0x5555); return 0
    def do_screen_create_window_buffers(self): self.uc.mem_map(0x40000000, 1280 * 480 * 8); return 0
    def do_screen_get_window_property_pv(self): self.w32(self.arg(2), 1); self.w32(self.arg(2) + 4, 2); return 0
    def do_screen_get_buffer_property_pv(self): self.w32(self.arg(2), 0x40000000 + (self.arg(0) - 1) * 1280 * 480 * 4); return 0
    def do_screen_get_buffer_property_iv(self): return -1       # some units refuse the stride
    def do_screen_post_window(self):
        self.frames += 1
        self.per_picture, self.instructions = self.instructions, 0
        if self.frames == self.last_frame - 1: self.counting = self.uc.hook_add(UC_HOOK_BLOCK, self.count_block)
        self.picture = bytes(self.uc.mem_read(0x40000000 + (self.arg(1) - 1) * 1280 * 480 * 4, 1280 * 480 * 4))
        return 0


def run(game, frames):
    game.last_frame = frames
    try:
        game.start()
    except (UcError, AssertionError, AttributeError) as e:
        sys.exit("FAILED at %x, called from %x: %s\n%s" % (game.uc.reg_read(UC_ARM_REG_PC), game.uc.reg_read(UC_ARM_REG_LR), e, game.output[-1500:]))
    assert game.done == 0, "exit %s\n%s" % (game.done, game.output[-1500:])


def test_game():
    t = time.time()
    game = Game({"/opt/mm/bin/audioconn": bytearray(), "/snake/data/best": bytearray(b"1230 88 1\n"), "/snake/snake.conf": bytearray(b"TURN_DEGREES=20\n")})
    game.sound_blocks = 20
    run(game, 7)               # the first seconds wait for the car, then the title with a game playing itself behind it
    rgb = bytearray(1280 * 480 * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = game.picture[2::4], game.picture[1::4], game.picture[0::4]
    (ROOT / "build/test/arm.ppm").write_bytes(b"P6 1280 480 255\n" + rgb)
    assert len(set(game.picture[i:i + 4] for i in range(0, len(game.picture), 4))) > 1000, "the picture is empty"
    assert "ignored" not in game.output and "cannot" not in game.output, game.output
    assert len(game.heard) == 20 * 4096, "sound"
    print("ok   ARM game: %d pictures, %.1f million instructions for the last, %d KB of stack (%.0f s)" % (
          game.frames, game.per_picture / 1e6, (STACK - game.lowest) // 1024, time.time() - t))


class Page(Machine):
    def __init__(self):
        super().__init__(ROOT / "dist/Snake/menu/libSnake.so", 0x10000000)
        self.calls, self.handler, self.posts, self.focus, self.kills, self.child, self.args = [], None, 0, False, [], 0, None
        for n in self.names:        # iDrive's own functions: note them and carry on
            if n.startswith("_ZN") and not hasattr(self, "do_" + n):
                setattr(self, "do_" + n, lambda n=n: self.calls.append(n))
    def do__ZN3bmw9PluginAppC2ERNS_11IDispatcherENS_11BasicStringIcEEjjNS_20RHMIInterfaceVersionERKNS_6BundleES8_(self):
        self.uc.mem_write(self.arg(0) + 4, b"\xEE" * 348)       # the base class fills its 352 bytes
        assert self.arg(3) == 1 and self.arg(4) == 0 and self.arg(5) == 1
    def do__ZN3bmw11BasicStringIcEC1EPKc(self): self.w32(self.arg(0), self.arg(1))
    def do__ZN3bmw9PluginApp10addHandlerEjjRKNS_8DelegateIbRKNS_6ParcelEvvvEE(self):
        assert self.arg(1) == 100 and self.arg(2) in (1, 11)
        if self.arg(2) == 1: self.handler = self.r32(self.arg(3)), self.r32(self.arg(3) + 4)
    def do__ZNK3bmw6Parcel8readBoolERb(self): self.uc.mem_write(self.arg(1), bytes([self.focus])); return 1
    def do__ZN3bmw9PluginApp11updateModelEjRKNS_11BasicStringIcEE(self): self.shown = self.arg(1), self.text(self.r32(self.arg(2)))
    def do__ZN3bmw9PluginApp4postERKNS_7MessageEj(self): self.posts += 1
    def do_dlopen(self): return 77
    def do_dlsym(self):
        n = self.text(self.arg(1))
        setattr(self, "do_" + n, lambda: self.calls.append((n, self.text(self.r32(self.arg(1))))))
        return self.stub(n)
    def do_creat(self): return 5
    def do_open(self): return 6
    def do_access(self): return 0 if self.store and self.text(self.arg(0)) == STORE_PROGRAM else -1
    def do_write(self): return self.arg(2)
    def do_read(self): return 0
    do_lseek = do_fcntl = do_sigfillset = do_sigemptyset = Machine.nothing
    def do_waitpid(self): return 0
    def do_kill(self): self.kills.append((self.arg(0), self.arg(1))); return 0
    def do_spawn(self):
        fds = [self.r32(self.arg(2) + 4 * i) for i in range(3)]
        argv = [self.text(self.r32(self.arg(4) + 4 * i)) for i in range(4)]
        assert self.arg(1) == 3 and fds == [6, 6, 6] and self.r32(self.arg(3)) == 6 and self.r32(self.arg(4) + 16) == 0
        assert self.text(self.r32(self.arg(5))).startswith("LD_LIBRARY_PATH=")
        self.args = self.text(self.arg(0)), argv
        return 4321


STORE_PROGRAM = "/var/opt/nbtapp/apps/com.github.loizzus.snake/nbt-snake"


def test_page():
    for store in (True, False):
        calls = page(store)
    print("ok   ARM menu page: %d calls to iDrive" % calls)


def page(store):
    p = Page()
    p.store = store
    info = p.exports["pluginAppInfo"]
    abi, name, vendor, version, create, destroy = [p.r32(info + 4 * i) for i in range(6)]
    assert (abi, p.text(name), version) == (1, "Snake", 1)
    p.put(DATA + 0xE000, "Snake")
    app = p.call(create, 1, DATA + 0xE000, 2, 3)
    method = lambda slot: p.r32(p.r32(app) + 4 * slot)
    assert p.call(method(22), app) == 1 and p.handler and p.handler[0] == app and not p.args, "onInit"
    # The slots iDrive calls by number must still be BMW's own where the page has none.
    for slot, want in ((2, "5startEv"), (8, "4postERKNS_7MessageE"), (9, "4postERKNS_7MessageEj"), (18, "11handleEventE"), (26, "13handleMessageE"), (33, "14invokeSdsEventE")):
        assert want in p.names[(method(slot) - STUBS) // 4], (slot, want)
    def focus(on):
        p.focus = on
        assert p.call(p.handler[1], p.handler[0], 0x9999) == 1
    focus(True)
    program, home = (STORE_PROGRAM, "/var/opt/nbtapp/data/com.github.loizzus.snake") if store else ("/var/opt/nbt-snake/nbt-snake", "/var/opt/nbt-snake")
    assert p.args == (program, [program, "--child", "--home", home]), p.args
    subscribed = [c[1] for c in p.calls if isinstance(c, tuple) and "cdsAdd" in c[0]]
    assert sorted(subscribed) == ["driving.gear", "driving.speedActual"], subscribed
    focus(False)
    p.clock += 1000
    p.put(DATA + 0xE100, "")
    assert p.call(method(19), app, 0x534E4B45, 0x9999) == 1
    assert p.kills == [(4321, 15)] and p.posts >= 2
    p.call(method(1), app)
    assert "_ZN3bmw9PluginAppD2Ev" in p.calls
    return len(p.calls)


def test_unpack():
    sys.path.insert(0, str(ROOT / "tools"))
    import nbtsnake
    new = {n: (ROOT / "dist/Snake" / n).read_bytes() for n in ("nbt-snake", "menu/libSnake.so", "snake.conf")}
    sent = nbtsnake.bundle([(n, d, n == "snake.conf") for n, d in new.items()])
    old = {"/car/snake.conf": bytearray(b"mine"), "/car/nbt-snake": bytearray(b"old")}
    for data, want in ((sent, {"/car/snake.conf": b"mine", "/car/nbt-snake": new["nbt-snake"], "/car/menu/libSnake.so": new["menu/libSnake.so"]}),
                       (sent[:-9000] + b"??" + sent[-8998:], old), (sent[:-1], old)):
        g = Game({"/snake/nbt-snake": bytearray(data), **old}, "--unpack", "/car")
        g.last_frame = 0
        g.start()
        assert (g.done == 0) == (want is not old), g.output
        assert {n: bytes(d) for n, d in g.files.items() if n.startswith("/car")} == want, (list(g.files), g.output)
    print("ok   ARM unpacking")


def test_math():
    sys.path.insert(0, str(ROOT))
    import build
    d = build.BUILD / "math"
    d.mkdir(parents=True, exist_ok=True)
    ops = [("%s_%s" % (t.replace(" ", ""), n), t, o) for t in ("int", "unsigned", "long long", "unsigned long long") for n, o in (("div", "/"), ("mod", "%"))]
    (d / "math.c").write_text("".join("%s %s(%s a, %s b) { return a %s b; }\n" % (t, n, t, t, o) for n, t, o in ops))
    flags = build.ARM + build.LANGUAGE + ["-fPIC"]
    build.run(build.ZIG + ["cc", "-c", d / "math.c", "-o", d / "math.o"] + flags)
    build.run(build.ZIG + build.LINK + ["-T", ROOT / "src/qnx/library.ld", "-shared", "-o", d / "math.so", d / "math.o",
              build.BUILD / "arm/rt_plugin.o", build.BUILD / "arm/note.o", build.stub_library("libc.so.3", ["memcpy", "memmove", "memset"])])
    m, rng, n = Machine(d / "math.so", 0x10000000), random.Random(1), 0
    for name, t, op in ops:
        bits, signed = (64 if "long" in t else 32), "unsigned" not in t
        edge = [0, 1, 2, 3, 7, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFFFFFE, 1 << 31, 1 << 62, (1 << 63) - 1, 1 << 63, (1 << 64) - 1]
        for i in range(1500):
            a, b = [rng.choice(edge) if rng.random() < .3 else rng.getrandbits(rng.randint(1, bits)) for _ in "ab"]
            a, b = a % (1 << bits), b % (1 << bits)
            sa, sb = [v - (1 << bits) if signed and v >> (bits - 1) else v for v in (a, b)]
            if not sb or (signed and sa == -(1 << (bits - 1)) and sb == -1):
                continue
            q = abs(sa) // abs(sb) * (-1 if (sa < 0) != (sb < 0) else 1)
            want = (q if op == "/" else sa - q * sb) % (1 << bits)
            got = m.call(m.exports[name], a, b) if bits == 32 else m.call(m.exports[name], a & M32, a >> 32, b & M32, b >> 32, wide=True)
            assert got == want, "%s(%d, %d) = %x, not %x" % (name, sa, sb, got, want)
            n += 1
    print("ok   ARM division: %d cases" % n)


if __name__ == "__main__":
    {"game": test_game, "unpack": test_unpack, "page": test_page, "math": test_math}[sys.argv[1]](*sys.argv[2:])
