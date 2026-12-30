#!/usr/bin/env python3
"""Puts together the package for the NBTApps store. Build the program first: python build.py

  python tools/store_package.py      writes dist/store/, the folder that NBTApps' nbtpkg.py turns into a signed package:
                                     nbtpkg.py build dist/store -o dist --key YOUR.key

package/store.json says what goes where on the car.
"""
import shutil

from nbtsnake import FILES, ROOT


def main():
    to = ROOT / "dist/store"
    shutil.rmtree(to, ignore_errors=True)
    files = {"manifest.json": (ROOT / "package/store.json").read_bytes(), "scripts/end-game.sh": (ROOT / "package/end-game.sh").read_bytes(),
             "payload/bin/nbt-snake": (FILES / "nbt-snake").read_bytes()}
    for n in ("libSnake.so", "Snake.xml", "Snake.manifest"):
        files["payload/plugin/" + n] = (FILES / "menu" / n).read_bytes()
    for n in ("LICENSE", "THIRD-PARTY.md"):
        files["payload/app/" + n] = (ROOT / n).read_bytes()
    for n, data in files.items():
        (to / n).parent.mkdir(parents=True, exist_ok=True)
        (to / n).write_bytes(data)
    print("dist/store: %d files, %d KB" % (len(files), sum(map(len, files.values())) >> 10))


if __name__ == "__main__":
    main()
