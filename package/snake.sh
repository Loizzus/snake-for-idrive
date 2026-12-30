# Snake on the head unit: installs it and looks after it. For the terminal in the NBTApps phone app, or any root shell there.
# tools/nbtsnake.py on a PC sends these same lines over SSH.
GAME=/var/opt/nbt-snake
HMI=/var/opt/hmi/data/ID5
MENU=$HMI/Plugins/Snake
STORE=/var/opt/nbtapp/apps/com.github.loizzus.snake
PATH=$PATH:/bin:/usr/bin:/proc/boot:/opt/os/bin:/opt/sys/bin:/opt/core/bin; export PATH
GRAPHICS=/lib/graphics/omap5430
LIBS=/lib:/usr/lib:/boot/lib:/opt/sys/lib:/fs/sda0/lib:$GRAPHICS:/opt/mm/lib:/opt/os/lib:/opt/core/lib:/opt/car/lib:/opt/hmi/lib
REPORT=/dev/shmem/nbt-snake.check
unset LD_PRELOAD
case "$0" in */*) HERE=${0%/*};; *) HERE=.;; esac

fail() { echo "$*"; exit 1; }
run() { LD_LIBRARY_PATH=$LIBS GRAPHICS_ROOT=$GRAPHICS "$@"; }
# One that still runs keeps the screen and the sound. It saves first.
end_game() { slay -f nbt-snake >/dev/null 2>&1 || sleep 3; }
# Both use the same place in iDrive's menu, so there can be only one.
no_store() { [ ! -d $STORE ] || fail 'Snake is installed from the NBTApps store. Remove or update it in the NBTApps app.'; }
installed() { [ -f $GAME/nbt-snake ] || fail 'Snake is not installed.'; }

set_conf() {
  found=0
  while IFS= read -r line; do
    case "$line" in $1=*) line="$1=$2"; found=1;; esac
    echo "$line"
  done < $GAME/snake.conf > $GAME/snake.conf.new || fail 'Could not change the settings.'
  [ $found = 1 ] || echo "$1=$2" >> $GAME/snake.conf.new
  mv $GAME/snake.conf.new $GAME/snake.conf || fail 'Could not change the settings.'
  echo "$1=$2"
}

# The manifest goes last and leaves first: without it iDrive has nothing to load.
menu_on() {
  no_store
  [ -d $HMI ] || fail "iDrive on this head unit takes no menu entries from $HMI."
  mkdir -p $MENU || fail 'Could not make the menu folder.'
  for f in libSnake.so Snake.xml Snake.manifest; do
    cat $GAME/menu/$f > $MENU/$f.new && chmod 755 $MENU/$f.new && mv $MENU/$f.new $MENU/$f || fail "Could not write $f."
  done
}
menu_off() {
  [ ! -d $STORE ] || return 0          # then the menu entry is the store's
  rm -f $MENU/Snake.manifest
  rm -rf $MENU
  [ ! -d $MENU ] || fail "Could not remove $MENU."
}

# Runs each part of the program $1 by itself. What is wrong goes into a report, on the stick too if this came from one.
check() {
  bad=
  { uname -a; echo "LD_LIBRARY_PATH was $LD_LIBRARY_PATH"; } > $REPORT
  for part in program display controller sound; do
    if run "$1" --check $part >> $REPORT 2>&1; then echo "  $part: ok"
    else
      echo "  $part: FAILED, code $?"
      bad="$bad $part"
      DL_DEBUG=1 run "$1" --check $part >> $REPORT 2>&1
      echo "code $?" >> $REPORT
    fi
  done
  [ -n "$bad" ] || return 0
  ls -l /lib /usr/lib /opt/sys/lib $GRAPHICS /opt/mm/lib/libasound >> $REPORT 2>&1
  tail -n 12 $REPORT 2>/dev/null | grep -v '^[-dl]' 
  if [ -f "$HERE/snake.bin" ] && cp $REPORT "$HERE/report.txt" 2>/dev/null; then echo 'There is a report on the stick: snake/report.txt'
  else echo "There is a report in $REPORT"; fi
  return 1
}

# $1: bytes to come on standard input, or nothing: then they are in snake.bin beside this script.
install() {
  size=$1
  if [ -z "$size" ]; then
    [ -f "$HERE/snake.bin" ] || fail 'There is no snake.bin beside this script.'
    size=$(ls -l "$HERE/snake.bin" | while read -r mode links owner group bytes rest; do echo "$bytes"; done)
    echo 'Copying ...'
  fi
  case "$size" in ''|*[!0-9]*) fail 'Could not read the size of snake.bin.';; esac
  no_store
  [ -d /var/opt ] || fail 'There is no /var/opt here.'
  free=$(df -kP /var/opt | while read -r disk all used free rest; do echo "$free"; done)
  free=${free##*[!0-9]}
  [ -n "$free" ] || fail 'Could not find out how much space is free.'
  # For a moment there are both the bundle and its unpacked files. The rest of the system also writes to this partition.
  need=$((size / 1024 * 2 + 8192))
  [ "$free" -ge $need ] || fail "Only $free KB are free, and this needs $need KB."
  end_game
  mkdir -p $GAME/data $GAME/menu || fail "Could not make $GAME."
  if [ -n "$1" ]; then cat > $GAME/upload; else cat "$HERE/snake.bin" > $GAME/upload; fi &&
    chmod 755 $GAME/upload && run $GAME/upload --unpack $GAME || { check $GAME/upload; rm -f $GAME/upload; fail 'Nothing was changed.'; }
  rm -f $GAME/upload
  chmod 755 $GAME/nbt-snake $GAME/snake.sh
  if [ -f $MENU/Snake.manifest ]; then
    menu_on
    echo 'The menu entry is up to date too, once iDrive restarts.'
  fi
  echo 'Trying each part:'
  check $GAME/nbt-snake || echo 'Snake is installed, but will not work fully yet.'
  echo 'Installed. Leave the head unit on for a minute, so that it is all on the disk.'
}

case "$(uname -n)" in hu-omap*) ;; *) fail 'This is not the iDrive side of an NBT Evo. If it is one, type first: on -f /net/hu-omap/ /bin/sh';; esac
case "$1 $2" in
'install '*)
  install "$2"
  [ -n "$2" ] || echo "Now try it:  sh $GAME/snake.sh play";;
'play ')
  installed
  end_game
  run $GAME/nbt-snake 2>&1 || fail 'Snake stopped with an error.';;
'check ')
  installed
  check $GAME/nbt-snake;;
'stop ') slay -f nbt-snake;;
'menu on')
  installed
  menu_on
  echo 'SNAKE appears under My Vehicle when iDrive restarts.';;
'menu off')
  menu_off
  echo 'The menu entry disappears when iDrive restarts.';;
'restart ')
  [ -x /opt/core/bin/OnOffDSICommander ] || fail 'No restart command here. Hold the volume knob for 30 seconds instead.'
  echo 'Restarting iDrive. The connection may end here.'
  [ -z "$DONE" ] || echo "$DONE"
  /opt/core/bin/OnOffDSICommander appreset;;
'set '*)
  installed
  case "$2" in
  TURN_DEGREES=[5-9]|TURN_DEGREES=[123][0-9]|TURN_DEGREES=4[0-5]|INVERT_TURN=[01]) ;;
  *) fail 'Settings: TURN_DEGREES=5..45 INVERT_TURN=0|1';;
  esac
  set_conf "${2%%=*}" "${2#*=}"
  echo 'It counts from the next start of the game.';;
'log ')
  [ -f /dev/shmem/nbt-snake.log ] || fail 'There is no log: Snake has not run from the menu since the head unit started.'
  cat /dev/shmem/nbt-snake.log
  [ ! -f /dev/shmem/nbt-snake.page ] || cat /dev/shmem/nbt-snake.page;;
'status ')
  uname -a
  df -kP /var/opt
  if [ -d $GAME ]; then ls -l $GAME; cat $GAME/snake.conf; else echo 'Snake is not installed.'; fi
  if [ -f $MENU/Snake.manifest ]; then echo 'Menu entry: on'; else echo 'Menu entry: off'; fi;;
'uninstall '|'uninstall yes')
  if [ "$2" != yes ]; then
    echo 'This removes Snake with its saved game and best score. Type yes to go on:'
    read -r answer
    [ "$answer" = yes ] || fail 'Nothing was done.'
  fi
  slay -f nbt-snake >/dev/null 2>&1
  sleep 3
  menu_off
  rm -rf $GAME
  [ ! -d $GAME ] || fail "Could not remove $GAME."
  echo 'Removed. The menu entry disappears when iDrive restarts.';;
*) fail 'Commands: install, check, play, stop, menu on, menu off, restart, set NAME=VALUE, log, status, uninstall';;
esac
