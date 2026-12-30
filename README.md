# Snake for iDrive

![The game on the car's display](docs/game.png)

A snake game in the style of Slither.io for the display of a BMW with an NBT Evo head unit, played with the iDrive knob. 

> It runs in the one BMW it was tried in (NBT Evo). Other cars are untested. You install it at your own risk.

Eat the lights to grow. Whoever runs into another snake's body is out and turns into lights, so make the twelve others run into you.
They are played by the computer, and become cleverer and larger as you grow. The red edge of the arena is deadly too.

## Controls

| Game | Car |
|---|---|
| Steer | Turn the knob. One click is 15 degrees |
| Go faster, which costs length | Hold the knob down |
| Play, play again, carry on | Push the knob |
| Pause | MENU or OPTION |
| On the title: sound on or off | Tilt the knob up |
| On the title: a new game instead of the saved one | Tilt the knob down |
| Save and leave | BACK |

Food gives 10 points or more, a rival that crashes into you 250. The best score and the greatest length are kept.

**Sound** is off at first, because the car silences the radio while a game has the speakers.

## Build

On a PC with Python, in this folder:

    pip install ziglang pyelftools
    python build.py
    python tools/nbtsnake.py usb E:

1. `pip install` gets the compiler. Once is enough.
2. `build.py` compiles the code into `dist/Snake/`: the game (`nbt-snake`), its page in iDrive (`menu/libSnake.so`), the settings and the script.
3. `nbtsnake.py usb E:` packs all of that into one file on the USB stick, where `E:` stands for the stick's drive.

The stick then has a folder `snake` with two files:

| File | What it is |
|---|---|
| `snake.bin` | the compiled game, with everything that belongs to it |
| `snake.sh` | the script that installs it on the car. Nothing is compiled into it |

**After every change to the code, do steps 2 and 3 again**, then run `snake.sh install` in the car again. Without step 3 the stick still
has the old version. The settings, the saved game and the best score on the car are kept.

`No module named ziglang` means that step 1 is missing for the Python you are using.

## Install with your phone

You need the NBTApps agent on the car and its app on an Android phone, a USB stick (FAT32), and a PC to prepare the stick.

1. On the PC, build the game and put it on the stick, as described under [Build](#build).

2. In the NBTApps app, install the **SSH** package on the car. Then open **SSH** in the app's menu, switch on SSH access and open the terminal.

3. Put the stick in the car, ignition on, and type in the terminal:

       sh /fs/usb0/snake/snake.sh install

   If it finds no such file: `sh /mnt/umass*/snake/snake.sh install`

   At the end it tries each part of the program. If one fails, there is a report on the stick, in `snake/report.txt`.

4. Try it, before iDrive knows about it. Keep the app open: closing the terminal ends the game.

       sh /var/opt/nbt-snake/snake.sh play

5. If that works, add it to iDrive. **SNAKE** then appears under My Vehicle:

       sh /var/opt/nbt-snake/snake.sh menu on
       sh /var/opt/nbt-snake/snake.sh restart

   If iDrive does not come up properly, open the terminal again, use `menu off` in place of `menu on`, and restart.

`sh /var/opt/nbt-snake/snake.sh help` lists the other commands. It can be on the car together with Doom.

## Install with a laptop

With an ENET cable and SSH open, as for DOOM for iDrive:

    python build.py
    python tools/nbtsnake.py install
    python tools/nbtsnake.py play
    python tools/nbtsnake.py menu on
    python tools/nbtsnake.py restart

## Settings

In the NBTApps app or, installed by hand, with `sh /var/opt/nbt-snake/snake.sh set NAME=VALUE`:

| Name | Meaning | At first |
|---|---|---|
| TURN_DEGREES | degrees per click of the knob, 5 to 45 | 15 |
| INVERT_TURN | 1 steers the other way | 0 |

## What is on the car

By hand: everything is in `/var/opt/nbt-snake`. From a store package: `/var/opt/nbtapp/apps/com.github.loizzus.snake` and
`/var/opt/nbtapp/data/com.github.loizzus.snake`. The menu entry is in `/var/opt/hmi/data/ID5/Plugins/Snake`. Nothing of BMW's is changed,
and `uninstall` deletes all of it.

## Tests

    pip install unicorn
    python build.py --test

This needs Linux or WSL, and takes about a minute.

## The store's package

    python build.py
    python tools/store_package.py
    python nbtpkg.py build dist/store -o dist --key YOUR.key

## Licence

GPL-2.0, see [LICENSE](LICENSE). Credits are in [THIRD-PARTY.md](THIRD-PARTY.md). BMW and iDrive are trademarks of BMW AG, and Slither.io
belongs to its owner. This project is connected with neither, and contains nothing of theirs.
