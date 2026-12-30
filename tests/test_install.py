"""tools/nbtsnake.py against a pretend head unit: its shell scripts run for real, in a folder, with the test build of the game.
Only ssh itself and the commands a PC does not have are made up."""
import contextlib, io, shutil, subprocess, sys
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import nbtsnake
from run_tests import Script, unix

TOOLS = {
    # SSH arrives on the other computer; `on` goes to the one with iDrive.
    "uname": 'echo "${NODE:-hu-jacinto}"',
    "on": '[ "$1 $2" = "-f /net/hu-omap/" ] || exit 9; shift 2; NODE=${OTHER:-hu-omap} exec "$@"',
    "df": 'echo "Filesystem 1024-blocks Used Available Capacity Mounted on"; echo "/dev/hd0t178 900000 1 ${FREE:-500000} 1% /var"',
    "slay": 'exit 0',
}


def test_install(build, exe, work):
    shutil.rmtree(work, ignore_errors=True)
    car, tools, files = work / "car", work / "tools", work / "files"
    for d in (car / "shmem", car / "opt/hmi/data/ID5/Plugins/Other", tools, files / "menu"):
        d.mkdir(parents=True)
    for name, text in TOOLS.items():
        (tools / name).write_text("#!/bin/sh\n%s\n" % text, newline="\n")
    for f in ("menu/libSnake.so", "menu/Snake.xml", "menu/Snake.manifest", "snake.conf", "snake.sh"):
        shutil.copy(build.DIST / "Snake" / f, files / f)
    shutil.copy(exe, files / "nbt-snake")
    game, menu = car / "opt/nbt-snake", car / "opt/hmi/data/ID5/Plugins/Snake"
    script = Script().bus_parked().push().wait(1500).add("term")
    (work / "script.txt").write_text("\n".join(script.lines) + "\n", newline="\n")
    env, real, damage = {}, nbtsnake.ssh_command, [None]

    def ssh_command(a, script, words):
        command = real(a, script, words)
        assert command[-2] == "root@car" and command[command.index("-p") + 1] == "6969", command
        assert len(command[-1]) < 8900, "Dropbear takes no longer commands"
        return on_car(command[-1])

    def on_car(command):
        command = command.replace("/var/opt", unix(car / "opt")).replace("/dev/shmem", unix(car / "shmem"))
        settings = {"PATH": unix(tools) + ":/usr/bin:/bin", "SNAKE_SCRIPT": unix(work / "script.txt"), "SNAKE_LINK": unix(car / "shmem"), **env}
        return (["wsl", "-e"] if sys.platform == "win32" else []) + ["env", *("%s=%s" % kv for kv in settings.items()), "sh", "-c", command]

    def bundle(files):
        data = nbtsnake_bundle(files)
        return damage[0](data) if damage[0] else data
    nbtsnake_bundle, nbtsnake.bundle = nbtsnake.bundle, bundle
    nbtsnake.ssh_command, nbtsnake.FILES = ssh_command, files

    def do(*args, ok=True):
        """One command as typed; its output."""
        out, argv, result = io.StringIO(), sys.argv, None
        sys.argv = ["nbtsnake.py", "--host", "car", "--port", "6969", *args]
        try:
            with contextlib.redirect_stdout(out):
                nbtsnake.main()
        except SystemExit as e:
            result = e.code
        finally:
            sys.argv = argv
        assert (result is None) == ok, "%s: %s\n%s" % (args, result, out.getvalue())
        return out.getvalue()

    same = lambda a, b: a.read_bytes() == Path(b).read_bytes()
    names = lambda d: sorted(p.name for p in d.iterdir())
    # Refusals leave nothing behind.
    assert "not installed" in do("play", ok=False) and "not installed" in do("status")
    env["OTHER"] = "something"
    assert "not the iDrive side" in do("install", ok=False)
    env.clear()
    env["FREE"] = "9000"
    assert "Only 9000 KB are free" in do("install", ok=False) and not game.exists()
    env.clear()

    assert "  sound: ok" in do("install")
    assert names(game) == ["data", "menu", "nbt-snake", "snake.conf", "snake.sh"], names(game)
    assert same(game / "nbt-snake", exe) and same(game / "menu/libSnake.so", files / "menu/libSnake.so") and same(game / "snake.sh", files / "snake.sh")
    assert not menu.exists(), "installing must not touch iDrive"

    do("play")
    saves = [game / "data/game"]
    assert saves[0].exists(), "nothing was saved after playing"
    do("menu", "on")
    assert names(menu) == ["Snake.manifest", "Snake.xml", "libSnake.so"] and same(menu / "Snake.xml", files / "menu/Snake.xml")

    before = (game / "snake.conf").read_text()
    assert "TURN_DEGREES=20" in do("set", "TURN_DEGREES=20")
    assert (game / "snake.conf").read_text() == before.replace("TURN_DEGREES=15", "TURN_DEGREES=20")
    for bad in ("INVERT_TURN=x", "TURN_DEGREES=46", "TURN_DEGREES=4", "NOPE=1", "INVERT_TURN"):
        do("set", bad, ok=False)

    # A damaged or cut transfer changes nothing; a good update keeps settings and saves, and renews the menu entry.
    (files / "menu/Snake.xml").write_text("new")
    flip = lambda d: d[:-60000] + bytes([d[-60000] ^ 1]) + d[-59999:]
    for hurt in (flip, lambda d: d[:-1], lambda d: d[:len(d) // 2]):
        damage[0] = hurt
        do("install", ok=False)
        assert names(game) == ["data", "menu", "nbt-snake", "snake.conf", "snake.sh"] and not same(game / "menu/Snake.xml", files / "menu/Snake.xml")
    damage[0] = None
    do("install")
    assert same(menu / "Snake.xml", files / "menu/Snake.xml") and "TURN_DEGREES=20" in (game / "snake.conf").read_text() and saves[0].exists()

    (car / "shmem/nbt-snake.log").write_text("hello\n")
    assert "hello" in do("log") and "Menu entry: on" in do("status")
    # The store's copy has the same place in the menu: this script leaves that alone.
    store = car / "opt/nbtapp/apps/com.github.loizzus.snake"
    store.mkdir(parents=True)
    do("menu", "off")
    assert menu.exists() and "store" in do("menu", "on", ok=False) and "store" in do("install", ok=False)
    store.rmdir()
    do("menu", "off")
    assert not menu.exists() and game.exists()
    do("menu", "on")
    do("uninstall", "--yes")
    assert not menu.exists() and not game.exists() and names(car / "opt/hmi/data/ID5/Plugins") == ["Other"]
    # The stick, and what is typed on the phone.
    stick = work / "stick"
    stick.mkdir()
    assert "snake.sh install" in do("usb", str(stick))
    env["NODE"] = "hu-omap"

    def typed(*words, script=None, ok=True, answer=""):
        # The stick's script names the car's folders itself: put this test's in their place.
        script = script or game / "snake.sh"
        text = script.read_text()
        here = work / "typed" / script.parent.name
        here.mkdir(parents=True, exist_ok=True)
        (here / "snake.sh").write_text(text.replace("/var/opt", unix(car / "opt")).replace("/dev/shmem", unix(car / "shmem")), newline="\n")
        if (script.parent / "snake.bin").exists():
            shutil.copy(script.parent / "snake.bin", here / "snake.bin")
        r = subprocess.run(on_car(" ".join(["sh", unix(here / "snake.sh"), *words])), input=answer.encode(), capture_output=True)
        assert (r.returncode == 0) == ok, (words, r.stdout, r.stderr)
        return r.stdout.decode()
    assert "Now try it" in typed("install", script=stick / "snake/snake.sh")
    assert names(game) == ["data", "menu", "nbt-snake", "snake.conf", "snake.sh"], names(game)
    assert "appears under My Vehicle" in typed("menu", "on") and "Menu entry: on" in typed("status") and "Menu entry: off" in typed("menu", "off") + typed("status")
    assert "INVERT_TURN=1" in typed("set", "INVERT_TURN=1") and "Settings:" in typed("set", "INVERT_TURN=2", ok=False)
    assert typed("check").count(": ok") == 4
    good = (game / "nbt-snake").read_bytes()
    (game / "nbt-snake").write_text('#!/bin/sh\n[ "$2" != display ] || { echo broken; kill -SEGV $$; }\necho "$2: ok"\n', newline="\n")
    said = typed("check", ok=False)
    assert said.count(": ok") >= 3 and "display: FAILED" in said and "report" in said, said
    (game / "nbt-snake").write_bytes(good)
    assert "Commands:" in typed("dance", ok=False)
    typed("uninstall", answer="no\n", ok=False)
    assert game.exists() and "Removed" in typed("uninstall", answer="yes\n") and not game.exists()
    env.clear()
    # Restarting ends the connection, so only the refusal can be tried here.
    assert "volume knob" in do("restart", "--yes", ok=False)
    # The options for the head unit's old SSH must be ones this PC's ssh accepts.
    r = subprocess.run(real(SimpleNamespace(ssh="ssh", host="car", port=22), "", [])[:-2] + ["-G", "car"], capture_output=True, text=True)
    assert r.returncode == 0 and "ssh-rsa" in r.stdout, r.stderr
