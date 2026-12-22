# 1.5.0 critique, 3 and L35: the startup task runs on battery without a time limit, an old one is repaired once,
# and "On" means that it starts this exe
TASK="$HW/task.xml"; EXE='C:\Program Files\PhawxON\PhawxON.exe'
val() { tr -d '\r\n' <"$TASK" | grep -o "<$1>[^<]*" | sed 's/.*>//'; }
# what schtasks /create /sc onlogon /rl highest /delay 0000:05 leaves on Windows, for the exe in $1
old_task() {
    printf '%s\r\n' '<?xml version="1.0" encoding="UTF-16"?>' \
        '<Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task"><Triggers><LogonTrigger><Delay>PT5S</Delay></LogonTrigger></Triggers>' \
        '<Settings><DisallowStartIfOnBatteries>true</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>true</StopIfGoingOnBatteries></Settings>' \
        "<Actions Context=\"Author\"><Exec><Command>\"$1\"</Command><Arguments>/tray</Arguments></Exec></Actions></Task>" >"$TASK"
}
conditions() {
    is "$1: refuses battery" "$(val DisallowStartIfOnBatteries)" false; is "$1: stops on battery" "$(val StopIfGoingOnBatteries)" false
    is "$1: time limit" "$(val ExecutionTimeLimit)" PT0S; is "$1: starts" "$(val Command | tr -d '"')" "$EXE"
    is "$1: at sign-in, elevated" "$(val Delay) $(val RunLevel) $(val Arguments)" "PT5S HighestAvailable /tray"
}
press() { for k in "$@"; do ctl nav $k; sleep 0.2; done; sleep 0.6; }      # IN_*: 0 up, 1 down, 4 ok, 6 previous page
echo "a task of 1.5 or older"
old_task "$EXE"; start; conditions "repaired"; quit
n=$(logged TASK); start; is "calls to the Task Scheduler at the next start" "$(($(logged TASK) - n))" 0; quit
echo "one for a folder that was renamed since"
factory; old_task 'C:\Program Files\Old name\PhawxON.exe'; start; conditions "follows"; quit
echo "one for another copy that is there: left alone and shown as Off"
factory; old_task 'C:\games\game1.exe'; start; is "left alone" "$(val Command | tr -d '"')" 'C:\games\game1.exe'
ctl toggle; sleep 0.7; press 6 1; shot other; press 4; conditions "turned on"
press 4; ok "turned off: the task is gone" [ ! -e "$TASK" ]
press 4; press 4; ok "on and off again" [ ! -e "$TASK" ]; quit
echo "that other copy is deleted later"
factory; cp "$WINEPREFIX/drive_c/games/game1.exe" "$WINEPREFIX/drive_c/games/oldcopy.exe"; old_task 'C:\games\oldcopy.exe'; start; quit
rm "$WINEPREFIX/drive_c/games/oldcopy.exe"; start; is "the task follows" "$(val Command | tr -d '"')" "$EXE"; quit
echo "one that was disabled in the Task Scheduler stays as it is"
factory; old_task "$EXE"; set_hw task_off 1; start; is "still the old one" "$(val DisallowStartIfOnBatteries)" true; quit
