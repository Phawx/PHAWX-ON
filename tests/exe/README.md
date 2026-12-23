# Tests of the built exe on made-up hardware

`make exetest` runs the exe from `dist/PhawxON` under Wine, unchanged, with fake drivers from this folder:

- `pawnio.c`: `PawnIOLib.dll` with Intel power limits (15 / 25 W at start), temperatures and an ACPI EC with a fan; with `tune 1` turbo
  ratios, uncore limits and the voltage mailbox too (`uv_lock 1`: it keeps its offsets)
- `powrprof.c`: `powrprof.dll` with two power plans, the power mode, battery or charger, and a list of screen modes; also the lid, the
  devices that may wake the PC, and the sleep settings. It tells the exe when the plan (`planB`), the lid (`lidshut`; `nolid 1`:
  there is none) or the screen (`dark`) changes
- `wevtapi.c`: Windows' event log out of `C:\hw\events.xml` (`nap` in `lib.sh` writes a sleep into it); `powercfg.c`: `powercfg.exe` for power requests
  (`C:\hw\req.txt`), their overrides, the sleep report and hibernation; `svc.c`: a service that is not Windows' own
- `presentmon.c`: `PresentMonAPI2.dll` with frames for whatever window is in front
- `taskschd.c`: a Task Scheduler that keeps the task's XML as it came, in `C:\hw\task.xml` (Wine's own drops half of it)
- `plug.c`: a plugin that hangs or crashes the way its file name says (copied from `C:\fakes` by the cases that want it)
- `nvml.c`: an NVIDIA card (copied into `system32` only by the cases that want one)
- `inpoutx64.c`, `winring0x64.c`: the two drivers of the Intel extras plugin (copied into its folder by its case)
- `controllib.c`: an Intel GPU with the built-in screen and, with `two 1`, one more (likewise): scaling, retro scaling, the variable refresh
  rate and added resolutions
- `atiadlxx.c`: a Radeon card that the user has tuned in Adrenalin (likewise)

The "hardware" is `C:\hw\state.txt` (`key value`, hex). Every write to it is logged in `C:\hw\log.txt`.
Files under Program Files have the owner and permissions Windows gives them there; a line `<end of a path> <SDDL>` in
`C:\hw\sd.txt` gives one other ones (`powrprof.c` answers for `GetNamedSecurityInfoW`, since Wine keeps neither).
`ctl.exe` stands in for Windows, a gamepad or a user: see the top of `ctl.c`. `powrprof.c` also passes on what the menu draws, so a case picks
a row by its name (`to_row`, `press`, `settings` and `at_y` in `lib.sh`) and does not count rows, which move with every new one.

A case is `case_<name>.sh`; the helpers are in `lib.sh`. `V=1 tests/exe/run.sh <folder> <case>` shows one in full, and the
folder can hold an older build, to see that a case fails there. This shows what Phawx ON does, not what real hardware or
real Windows does with it. The runner's CPU decides the vendor: on an AMD machine the Intel cases are skipped.
