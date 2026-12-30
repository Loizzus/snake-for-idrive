"""Runs the car's code on a PC. The game is built as a 32-bit Linux program, like the head unit's word size, with undefined
behaviour turned into a crash, and played through scripts. On Windows the programs run in WSL."""
import concurrent.futures, os, re, shutil, struct, subprocess, sys, time
from pathlib import Path

TARGET = ["-target", "x86-linux-musl", "-static", "-g", "-O1"]


def unix(path):
    path = Path(path).resolve()
    return "/mnt/%s%s" % (path.drive[0].lower(), path.as_posix()[2:]) if os.name == "nt" else str(path)


def execute(program, *args, env=None, timeout=40, cwd=None):
    cmd = ["env"] + ["%s=%s" % kv for kv in (env or {}).items()] + ["timeout", "-s", "KILL", str(timeout), unix(program), *map(str, args)]
    if os.name == "nt":
        cmd = ["wsl", "-e"] + cmd
    r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
    return r.returncode, r.stdout + r.stderr


class Script:
    """Presses over time, in the words of fake_car.c."""
    def __init__(self):
        self.t, self.knob, self.count, self.lines = 300, 100, 0, []

    def add(self, text):
        self.lines.append("%d %s" % (self.t, text))
        return self

    def wait(self, ms):
        self.t += ms
        return self

    def controller(self, push=0, tilt=0):
        self.count = (self.count + 1) % 255
        return self.add("most e5 3 c46 %02x%04x%02x%02x0000ff" % (self.count, self.knob & 0xFFFF, push, tilt))

    def turn(self, clicks, gap=60):
        for _ in range(abs(clicks)):
            self.knob += 1 if clicks > 0 else -1
            self.controller().wait(gap)
        return self

    def push(self, ms=100):
        return self.controller(push=1).wait(ms).controller().wait(250)

    def tilt(self, way, ms=100):
        return self.controller(tilt={"up": 1, "right": 4, "down": 7, "left": 10}[way]).wait(ms).controller().wait(250)

    def button(self, name, ms=100):
        i = ["menu", "back", "option", "com", "media", "nav", "map"].index(name)
        self.add("most e5 3 c47 " + "".join("01" if k == i else "00" for k in range(7))).wait(ms)
        return self.add("most e5 3 c47 " + "00" * 7).wait(100)

    def drive(self, ms=0, gear=3, speed=0):       # what iDrive tells the menu page
        return self.add("car %s %s" % (gear, speed)).wait(ms)

    def bus_parked(self):       # the same from the car itself, for a game started from a shell
        return self.add("most 5 0 228 03").wait(100)

    def state(self):
        return self.add("state")


TITLE, PLAY, COUNT, DEAD, PAUSE = 1, 0, 2, 3, 4         # enum page in draw.h


class Game:
    def __init__(self, exe, work, name, conf="", size="1280x480"):
        self.exe, self.dir, self.name, self.size = exe, work / name, name, size
        shutil.rmtree(self.dir, ignore_errors=True)
        self.dir.mkdir(parents=True)
        (self.dir / "snake.conf").write_text(conf)

    def play(self, script, linked=True, limit=40, **more):
        (self.dir / "script.txt").write_text("\n".join(script.lines) + "\n", newline="\n")
        (self.dir / "link.car").write_bytes(b"\0" * 12)
        env = {"SNAKE_SCRIPT": unix(self.dir / "script.txt"), "SNAKE_SIZE": self.size, "SNAKE_LINK": unix(self.dir), **more}
        code, out = execute(self.exe, "--home", unix(self.dir), *(["--child"] if linked else []), env=env, timeout=limit)
        log = self.dir / "link.log"
        out += log.read_text(errors="replace") if linked and log.exists() else ""
        (self.dir / "output.txt").write_text(out)
        states = [dict(re.findall(r"(\w+)=(\S+)", l)) for l in out.splitlines() if l.startswith("STATE")]
        states = [{k: int(v) if re.fullmatch(r"-?\d+", v) else v for k, v in s.items()} for s in states]
        assert code == 0, "%s: exit %s\n%s" % (self.name, code, out[-1500:])
        assert "FAKE CAR" not in out and not re.search("cannot (write|reach)", out), out[-2000:]
        calls = re.findall(r"audioconn (-.) \d", out)
        assert not calls or calls[-1] == "-r", "the radio did not come back"
        assert "LATE" not in out, "the computer was too busy for a fair test: " + re.search("LATE.*", out)[0]
        return states, out

    def shot(self, name):
        return "shot " + unix(self.dir / name)

    def keys(self):
        return struct.unpack("<II", (self.dir / "link.keys").read_bytes())[1]


def turn_of(a, b):
    return (b["want"] - a["want"] + 180) % 360 - 180


def test_playing(new):
    """Title, a new game, steering, speed, and the end of it at the edge."""
    g = new("playing")
    s = Script().drive(300).add(g.shot("title.ppm")).state()
    s.push().state().turn(4, 60).wait(100).state().turn(-4, 60).wait(100).state()
    s.add("do mass 400").wait(2500).add(g.shot("game.ppm")).state()
    s.controller(push=1).wait(600).state().add(g.shot("boost.ppm")).controller().wait(100).state()
    s.add("do edge").wait(500).state().push().wait(100).state().wait(700).add(g.shot("dead.ppm")).push().wait(100).state().add("term")
    (title, start, right, back, big, fast, slow, dead, early, again, end), out = g.play(s)
    assert title["page"] == TITLE and title["demo"] == 1 and title["visible"] == 1 and title["order"] == "0x500,0x50e,0x100,0x20", title
    assert start["page"] == PLAY and start["demo"] == 0 and start["mass"] >= 10
    assert 55 <= turn_of(start, right) <= 65 and abs(turn_of(start, back)) <= 2, (start, right, back)
    assert fast["boost"] == 1 and slow["boost"] == 0
    assert dead["page"] == DEAD and dead["alive"] == 0 and dead["best"] >= dead["score"]
    assert early["page"] == DEAD and again["page"] == PLAY and again["score"] < 200
    steps = (big["ticks"] - start["ticks"]) / (big["ms"] - start["ms"]) * 1000
    assert 55 < steps < 63, "the game runs at %.0f steps per second" % steps

def test_buttons(new):
    """MENU pauses and comes back to the page; BACK and NAV let iDrive go."""
    g = new("buttons")
    s = Script().drive(300).push().wait(300).button("option").wait(200).state().button("menu").wait(200).state()
    s.wait(2100).state().tilt("left").add("term")
    (pause, count, on, end), out = g.play(s)
    assert (pause["page"], count["page"], on["page"]) == (PAUSE, COUNT, PLAY) and g.keys()
    g.play(Script().drive(300).push().tilt("left").button("nav").add("term"))
    assert g.keys() == 0


def test_shell(new):
    """Started from a shell there is no menu page: the car itself reports the gear, and BACK ends the game."""
    g = new("shell")
    (st, late), out = g.play(Script().wait(3000).push().state().wait(300).state().button("back"), linked=False)
    assert st["page"] == PLAY and "asked to" in out
    (st, end), out = g.play(Script().bus_parked().push().state().add("term"), linked=False)
    assert st["page"] == COUNT        # carries on with the game that BACK left


def test_rival(new):
    g = new("rival")
    s = Script().drive(300).push().add("do mass 150").wait(1800).state().add("do rival").wait(900).add(g.shot("rival.ppm")).state().add("term")
    (before, after, end), out = g.play(s)
    assert after["rivals"] == 1 and after["score"] >= before["score"] + 250 and after["page"] == PLAY, (before, after)

def test_other_library(new):
    g = new("second")
    (st, end), out = g.play(Script().drive(300).push().wait(300).state().add("term"), SNAKE_SILENT="1", limit=50)
    assert st["page"] == PLAY and "trying the other library" in out


def size_test(size):
    def test(new):
        g = new("size" + size, size=size)
        s = Script().drive(300).add(g.shot("title.ppm")).push().add("do mass 900").wait(3000).add(g.shot("game.ppm")).add("term")
        g.play(s)
    test.__name__ = "test_size_" + size
    return test


TESTS = [test_playing, test_buttons, test_shell, test_rival, test_other_library,
         size_test("1440x540"), size_test("800x480")]


def main(build):
    sys.path.insert(0, str(build.ROOT / "tests"))
    import check_elf
    for f in ("nbt-snake", "menu/libSnake.so"):
        check_elf.check(build.DIST / "Snake" / f)
    o, t = build.BUILD / "test", build.ROOT / "tests"
    link = ['-DLINK_CAR_FILE=(link_path("link.car"))', '-DLINK_KEYS_FILE=(link_path("link.keys"))', '-DLINK_PAGE_LOG=(link_path("link.page"))', '-DLOG_FILE=(link_path("link.log"))',
            "-include", str(t / "include/link_path.h")]
    base = TARGET + ["-fwrapv", "-fno-strict-aliasing", "-fsigned-char", "-fno-math-errno", "-I", str(t / "include")]
    strict = ["-fsanitize=undefined", "-fsanitize-trap=undefined", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-sign-compare"]
    jobs = [(build.SRC / "snake" / (n + ".c"), o / ("our_%s.o" % n), base + strict + link) for n in build.OURS]
    jobs += [(t / "fake_car.c", o / "fake_car.o", base + link + ["-w"]), (t / "test_logic.c", o / "test_logic.o", base + strict),
             (t / "test_plugin.cpp", o / "test_plugin.o", base + strict + link + ["-std=c++11", "-fno-exceptions"])]
    build.compile_all(jobs)
    skip = ("test_logic.o", "test_plugin.o")
    build.run(build.ZIG + ["cc", "-o", o / "snake"] + TARGET + [j[1] for j in jobs if j[1].name not in skip])
    build.run(build.ZIG + ["cc", "-o", o / "logic"] + TARGET + [o / "test_logic.o", o / "our_game.o", o / "our_carbus.o"])
    build.run(build.ZIG + ["c++", "-o", o / "plugin"] + TARGET + [o / "test_plugin.o"])

    def new(name, **kw):
        return Game(o / "snake", o / "games", name, **kw)

    def program(name):
        d = o / ("run_" + name)
        d.mkdir(exist_ok=True)
        code, out = execute(o / name, env={"SNAKE_LINK": unix(d)})
        assert code == 0, "%s: exit %d\n%s" % (name, code, out)
        return out.strip()

    def emulate(*args):     # the finished ARM files, in a CPU emulator
        r = subprocess.run([sys.executable, str(t / "run_arm.py"), *args], capture_output=True, text=True, timeout=90)
        assert r.returncode == 0, (r.stdout + r.stderr)[-1500:]
        return r.stdout.strip()

    def install():
        import test_install
        test_install.test_install(build, o / "snake", o / "install")
        return "ok   installer"

    def play(test):
        test(new)
        return "ok   " + test.__name__

    failed, began = 0, time.monotonic()
    # The games mostly wait for the clock, so they can run side by side; not on every processor, or they come too late.
    with concurrent.futures.ThreadPoolExecutor(max(2, (os.cpu_count() or 2) // 2)) as pool:
        # The slowest first: everything else fits beside it.
        jobs = [*(pool.submit(emulate, name) for name in ("game", "unpack", "page", "math")), pool.submit(install),
                pool.submit(program, "logic"), pool.submit(program, "plugin"), *(pool.submit(play, f) for f in TESTS)]
        ends = {}
        for job in jobs:
            job.add_done_callback(lambda j: ends.setdefault(j, time.monotonic() - began))
        concurrent.futures.wait(jobs)
    # Only now: the installer's test catches everything printed while it runs.
    for job in jobs:
        error = job.exception()
        failed += error is not None
        print("%s (%.0f s)" % ("FAILED %s: %s" % (type(error).__name__, error) if error else job.result(), ends[job]))
    if failed:
        sys.exit("%d of %d tests failed" % (failed, len(jobs)))
