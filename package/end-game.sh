# Before Snake is replaced or removed by the NBTApps agent: ends a game that still runs. It saves first and gives the radio back.
PATH=$PATH:/bin:/usr/bin:/proc/boot; export PATH
slay -f nbt-snake >/dev/null 2>&1 || sleep 3     # slay's result is the number of programs it ended
exit 0
