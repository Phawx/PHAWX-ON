# Phawx ON

**Everything in this file was tried on simulated hardware only. The authors have confirmed nothing on a real device yet.**

Phawx ON is a small, open-source performance tuning app for Windows handhelds and laptops. It is a native C tray app of about 700 KB (PawnIO modules included) with no runtime dependencies. It adds a Steam Deck–style quick-access overlay where you set TDP, EPP, CPU and GPU clocks, and hybrid P/E core behaviour. It also has an **AutoTDP** mode that holds a target frame rate with as little power as it can: the lowest CPU and GPU clocks, the fewest unparked cores and the laziest EPP that still reach it, checked against what the machine actually draws.

It is built to be a good citizen:

- Hardware access goes only through the **signed PawnIO driver and its signed modules**, the graphics drivers' own interfaces and, for the ROG Ally and Legion Go plugins, the maker's own driver or Windows interface. The exceptions are the optional RyzenAdj and Intel extras plugins, which are off unless you turn them on (see [Plugins](#plugins)).
- Frame data comes only from **Intel PresentMon**. It does not inject into or hook games.
- The overlay appears only when you ask for it, or when something that you turned on has a question.
- It never turns off security features: no HVCI, driver blocklist, VBS or Defender changes.
- Undervolting is off until you set it. If Windows goes down while one is in use, none is applied again until you say so, and until then none can be made deeper.
- Changes are put back when the app exits or crashes, and reapplied after sleep. If it is ended in Task Manager, the next start puts them back, the screen mode too. Exceptions: what a plugin changed stays after that, GPU hardware scheduling, Disable Modern Standby, One thread per core, the PC's clock in UTC and on the Sleep page hibernation, the two rows for Wi-Fi and the network by force, and what you cleaned up after a script, stay until Default, screen modes you added stay until you remove them, and on some AMD chips the power limits and a fixed iGPU clock stay until Windows restarts.

See [docs/FEATURES.md](docs/FEATURES.md) in the repository for the full feature matrix, including what is not supported and why.

> Every hardware control starts at **Default**, which means Phawx ON leaves that setting alone until you change it.

## Least power on a handheld

These few settings matter most, in this order. *Get started* on the Quick page leads through all but the last.

| | Setting | What it costs |
|---|---|---|
| 1 | **A low target.** Quick → *Target*. Best is a whole part of your screen's refresh rate: 60 Hz: 30 or 60. 90 Hz: 45. 120 Hz: 40 or 60. 144 Hz: 48 (45 and 48 under *Custom*). With a variable refresh rate any value within its range is fine. | Motion is less smooth. |
| 2 | **Screen follows the FPS target**, also on the Quick page. | The screen goes black for a moment when it switches, the desktop runs at the lower rate too while AutoTDP is on, and a late frame waits longer. |
| 3 | **Highest TDP on battery**, on the CPU page. Try 12 to 15 W, or less if your games allow it. | A heavy game no longer reaches its target. AutoTDP then says so. |
| 4 | **AutoTDP**, on the Quick page. It needs PresentMon. On newer AMD handhelds it can do more once *iGPU clock control* (GPU page) is on. | Short dips when a scene gets heavier. With *iGPU clock control* the GPU stays at a fixed clock after AutoTDP stops, until the PC sleeps or restarts: see [AutoTDP](#autotdp). |
| 5 | **Find an undervolt**, on the CPU page, where the chip takes one. | About ten minutes. The PC may freeze or restart meanwhile, so save your work first. |
| 6 | **Fix standby drain**, on the Sleep page. | Nothing downloads while the PC sleeps, and after an hour on battery it hibernates, so waking up takes longer. |

*Boost TDP* at Default is part of this: no bursts above the TDP. A frame limiter in the driver or the game is not needed: AutoTDP holds the frame rate with the clocks.

## Features

- **Overlay.** Slides in from the right edge, and gamepad, touch and mouse all work in it. The header reads **Phawx ON** (green) while AutoTDP runs and **Phawx OFF** otherwise; the words beside it say whether AutoTDP is on. Below it: whose settings you are changing (all games or one, plugged in or battery), and live FPS and clocks; while AutoTDP runs: FPS / target, power and its clock limits. Two lines at the bottom say, for most rows, which way saves power and what that costs, and what the buttons do. Pages: Quick, CPU, GPU, Display, System, Sleep, Plugins, Settings. System has the sections Power, Fan control, Lighting, Windows and Hardware info.
- **Pins.** Most settings and actions have a pin. The Quick page's own rows, plugin switches, hotkeys, saved profiles, *More modes*, fan curves and the lists on the Sleep page have none. Pinned ones appear on the Quick page, below its own rows.
- **Hold to reset.** Hold X or R on a setting for half a second (or touch and hold it for 2 seconds) to put it back to Default.
- **Fan control.** Auto, Manual, Full speed or **Curve** for the built-in GPD Win Mini fan and for plugin fans. In Curve mode you draw the fan speed against the CPU temperature on a graph. The GPD Win Mini fan shows only with *Show advanced options* on. Its first use runs the fan up for a few seconds to check that it follows.
- **Lighting.** RGB lights from plugins: off, solid colour or the plugin's effects, colour and brightness.
- **Get started.** While something is missing, the first row of the Quick page names the next step (PawnIO and PresentMon, AutoTDP, a target, a screen that follows it, the highest TDP on battery, the GPU's clock, Test clocks, an undervolt) and A goes there. Hold it to hide it.
- **Hardware info.** A table of everything Phawx ON can read: system, BIOS and Windows version, CPU, load, parked cores, power and temperature, memory and its speed, GPU clocks, load, power and temperature, display mode, fan speeds, battery, its discharge rate and health, and the state of PawnIO and PresentMon.
- **Plugins.** DLLs in a `plugins` folder add controls, clock domains, fans and RGB lights. The Plugins page also shows whether PawnIO and PresentMon are installed and running. RyzenAdj, Intel extras and device plugins are included, all off. The plugin guide is [docs/PLUGINS.md](docs/PLUGINS.md) in the repository and `sdk\PLUGINS.md` in the release zip.
- **TDP.**
  - Intel: PL1/PL2 and their time windows, through MSR 0x610 with the real power units.
  - AMD Ryzen APUs (Raven through Strix Halo): sustained, boost, slow and APU slow limits, time constants and temperature limit, through the SMU.
  - Intel: a temperature limit where the chip takes one, and what slows it down (heat, power or current).
  - The TDP is a cap: while **Boost TDP** is at Default it is the same, so an 8 W preset means 8 W. For the short bursts the firmware allows, set Boost TDP higher, or *Boost above the TDP*, which follows the TDP. *Highest TDP on battery* caps every game, preset and key; the message of a key then names the watts that count. The TDP at Default gives the firmware's own limits back.
  - When the maker's software or the firmware sets other limits, Phawx ON puts yours back, also with the menu closed: within about 5 seconds in a game or on the charger, within half a minute on battery without a game. If something insists, it says so after three tries, rests ten minutes and tries again. *Keep my limits in games* does not rest while a game runs, as long as the other value is the higher one: *On battery* (the default), *Always* or *Off*.
  - Three presets on the CPU page, 8, 12 and 17 W until you change them, picked on the Quick page or with a hotkey. Picking one sets the TDP once, like moving its slider; the row shows the preset that the TDP matches now, or *Other*.
- **Undervolting**, where the hardware allows it: Intel chips with an open voltage control, AMD Ryzen APUs with Curve Optimizer, Radeon, NVIDIA and Arc cards. Many newer Intel chips lock it, and Phawx ON then shows no such row. Windows' virtualization-based security can close it too: the CPU page says so where that may be the reason, and Phawx ON leaves it on. It goes down one small step at a time, and each has to be kept within ten seconds. *Find an undervolt* looks for one by itself, *Test my undervolts* checks the ones in use, and *Cycle the clocks* tries them while you play or idle.
- **EPP.** Windows energy performance preference, set separately for P-cores and E-cores on hybrid CPUs. There a P-core or E-core value counts for its cores, whatever the general one says. EPP, core and Windows clock settings also go into Windows' power mode, whose own values would win otherwise, and they move along when something switches the power plan. Windows' Game Mode may still bring its own on some PCs.
- **Cores.** On the Quick page, how many cores Windows may keep unparked: **P-cores** and **E-cores** on a hybrid CPU, **Cores** on one with a single kind, as a count ("4 of 6"). The CPU page has the minimum unparked, per-class clock caps and the thread scheduling policy (prefer P or E cores).
- **CPU clocks.**
  - AMD: per-core CPPC max clock and the Core Performance Boost toggle.
  - Intel: turbo limits (advanced: by the number of busy cores), and the uncore clock (ring and memory controller).
  - Raven, Picasso and Dali (advanced): the highest memory clock.
  - Both vendors: the Windows maximum-frequency cap (*CPU max clock (Windows)*). With *CPU max clock* on the Quick page the lower one counts. Both are ceilings for AutoTDP too.
- **GPU clocks.**
  - AMD dGPU: ADLX / ADL.
  - AMD iGPU: a maximum clock on Raven, Picasso, Dali and Lucienne (Ryzen 2000 to 5000U). Newer chips, the ones in handhelds among them, take only one fixed clock: turn on *iGPU clock control*, or let *Test clocks* check whether yours follows it. That clock lasts until the PC sleeps or restarts, on some chips until the graphics driver restarts.
  - NVIDIA: NVML locked clocks and power limit, and on cards from Ampere on the highest memory clock.
  - Intel iGPU / Arc: IGCL frequency and power limits.
  - Radeon Chill, frame rate target, Anti-Lag, Boost, RSR and sharpening, and (advanced) V-Sync, tessellation and texture filtering.
- **AutoTDP.**
  - Watches the foreground game's FPS through PresentMon, and detects whether the CPU or the GPU is the bottleneck.
  - Reads from each frame how long the CPU and the GPU worked on it, and sets both clocks to just what the target needs.
  - Looks for the fewest cores Windows needs to keep unparked (P-cores first on hybrid CPUs), and for the highest EPP that still holds the frame rate.
  - Measures the power draw: the battery's discharge rate (the whole machine) on battery without a charger, the CPU package and a discrete GPU otherwise. Fewer cores or a higher EPP is kept only when the machine then draws less.
  - Target can be 30, 40 or 60 FPS, the refresh rate, half of it, or a custom value.
  - Holds the target with the clocks themselves. It uses no frame limiter.
- **Test clocks.** Finds the highest clocks that still add speed, and the lowest that still save energy, for the CPU, the GPU and the uncore of your PC, so that AutoTDP stays between them.
- **Per-game profiles** (off by default). Save the current settings for the game in front, including whether AutoTDP is on. They load automatically when that game comes to the front, and stay while it runs, also behind a small window.
- **Plugged in and on battery.** A setting can have its own value on battery. The switch at the top of the Quick page picks which set you are editing, and Phawx ON swaps them when you plug in or unplug.
- **Hotkeys.** Ctrl+Alt+Up/Down step the TDP and Ctrl+Alt+Shift+Up/Down the GPU max clock, with a toast showing the new value. Every action, these too, can get keys of your own or a gamepad combination in Settings. Two of them start a program or batch file of yours. See [Hotkeys](#hotkeys).
- **Session log** for testers (off by default): one CSV line per second while AutoTDP runs a game.
- **Display.** Resolution (the refresh rate is on the Quick page, and *Screen follows the FPS target* there picks the lowest one that shows every frame equally long), how lower resolutions fill the screen (Radeon and Intel), integer scaling, Virtual Super Resolution, the Vari-Bright level, the color depth (Radeon, advanced), and the range of the variable refresh rate (Intel). *More modes* adds resolutions that the screen does not list (Radeon and Intel) and refresh rates (Radeon only: Intel's driver has no call for them). A slower screen and a smaller picture save power before any clock goes down.
- **Sleep.** A page of its own, made for Modern Standby. What the last sleep used, how deep it was and what ended it. *Fix standby drain* sets in one go what stops most of it: no network, hibernate after an hour on battery (Windows' own timer, which works in a bag), no timers or devices that wake the PC. The power button, the lid, the charger and a fingerprint reader still do. *What may wake it* and *What keeps it awake* list the devices, drivers, services and programs one by one, each allowed or blocked. Blocking a request lets the PC fall asleep, it does not stop something from waking it. *Hibernate if nobody is there* is for a button pressed in the case. One press only starts the wait anew; using the PC for half a minute or signing in ends it. While a film or a game holds the screen on it waits at least five minutes. It sees Xbox and PlayStation controllers, keys, touch and mouse; with another controller, touch the screen when it asks. The plan's values can differ on battery and are the same in every game. If you used sleep scripts for handhelds (.bat files): their sleep file runs again with each TDP change and sets the power plan back to its own values, so use one or the other. The page finds what they left (their list of ignored programs, their task Sleep_Lid_Fix, their value that forces the network off) and offers to undo it.
- **System.** The power plan, where Windows has more than one, *Calm CPU* (clocks go up late and come down early), Game Mode, whether the Guide button opens Game Bar, Windows' own controller input (which can double button presses), Game Bar capture, GPU hardware scheduling, touch keyboard, and fan control on the GPD Win Mini and (advanced) Pocket 4, Win 5, Duo and Micro PC 2. With advanced options also the PC's clock in UTC, for a handheld that starts SteamOS or another Linux too. Game Mode, Game Bar and the touch keyboard go back when Phawx ON exits. The clock, GPU hardware scheduling and Disable Modern Standby need a Windows restart, so they stay; Default puts the old value back, also later.

## Requirements

- Windows 10 21H2 or later, or Windows 11, x64. The app asks for administrator rights when it starts.
- **PawnIO**, needed for TDP, CPU clock, AMD iGPU clock and fan control:
  Install it from <https://pawnio.eu>. That installs the driver and `PawnIOLib.dll`, and nothing else is needed. PawnIO's installer ships no modules, so Phawx ON brings the signed ones it uses, from [PawnIO.Modules](https://github.com/namazso/PawnIO.Modules) 0.2.12 (LGPL-2.1), in `plugins\PawnIO\modules\` next to `PhawxON.exe`:
  - Intel: `IntelMSR.bin`, `IntelMCHBAR.bin`
  - AMD: `AMDFamily17.bin`, `RyzenSMU.bin`
  - Fan: `LpcACPIEC.bin`

  To update them, copy newer files from the [PawnIO.Modules releases](https://github.com/namazso/PawnIO.Modules/releases) into that folder; the `README.md` there explains how. Phawx ON loads each module from that folder first. If one is missing there, it uses the copy built into `PhawxON.exe`, and after that PawnIO's own folder (`C:\Program Files\PawnIO\` or its `modules\`).

  The driver only runs code signed by the PawnIO project. Phawx ON can therefore only do what those modules allow. On Intel this means the power limit (0x610) and turbo limits are available, but HWP MSRs are not. Without PawnIO, the Windows power, GPU vendor API and display controls still work. The **Plugins** page shows whether PawnIO is running, with its version, and links to the download.
- **Intel PresentMon** (only needed for AutoTDP and the FPS readout): install PresentMon 2.x from <https://game.intel.com/story/intel-presentmon/> or [GitHub](https://github.com/GameTechDev/PresentMon/releases). Phawx ON uses the PresentMon service and its `PresentMonAPI2.dll`. It only loads that DLL from under Program Files, and starts the service if it is stopped.
- GPU clock control uses each vendor's own driver component: `amdadlx64.dll` / `atiadlxx.dll` (AMD Adrenalin), `nvml.dll` (NVIDIA driver) or `ControlLib.dll` (Intel graphics driver). Controls for a GPU without its driver component are hidden.

## Install

1. Download the latest `PhawxON-<version>.zip` from [Releases](https://github.com/Phawx/PHAWX-ON/releases).
2. Extract it to **`C:\Program Files\`**. The zip contains a `PhawxON` folder, so the app ends up in `C:\Program Files\PhawxON\PhawxON.exe`. "Start with Windows" and plugins only work there, and only if nobody but administrators can change the folder, because Phawx ON runs as administrator. A folder that was *moved* there from Downloads still belongs to your user account: Phawx ON then says *Unsafe folder*, and **Settings → Make this folder safe** fixes that.

   To check the download, compare `Get-FileHash PhawxON-<version>.zip` in PowerShell with `SHA256SUMS.txt` in the release. The files are not code-signed.
3. Install PawnIO, and PresentMon if you want AutoTDP (see above).
4. Run `PhawxON.exe`. Because it is not code-signed, Windows may stop the first start with a blue window, *Windows protected your PC* (SmartScreen). *More info* there shows the file name, *Unknown publisher* and the button *Run anyway*. Check the download as in step 2 before you press it. After that Windows asks for administrator rights, also with *Unknown publisher*. Where Smart App Control is on, Windows 11 may block the program without such a button. Then Phawx ON cannot run on that PC.
5. Optional: turn on **Settings → Start with Windows**. This creates a logon task that starts Phawx ON hidden in the tray (`/tray`), on battery too.

If you install PawnIO while Phawx ON runs, open the Plugins page: it notices and offers the restart.

Settings are stored in `phawx.ini` next to the exe, or in `%APPDATA%\PhawxON\` if that folder cannot be written. Resolution and refresh rate are saved per monitor. Every change is written as a whole new file, so a freeze does not leave half a one, and `phawx.ini.bak` is a copy from the last good start. Should the file be damaged all the same, Phawx ON uses the copy, says so, and keeps the damaged one as `phawx.ini.damaged`. To start anew, close Phawx ON and delete `phawx.ini`. To get a debug log (`phawx.log` in the same folder), set the environment variable `PHAWX_LOG=1`.

To uninstall:
1. On Windows 10, if you used *Power mode* both plugged in and on battery: exit Phawx ON once on each first. Windows 10 lets a program set only the mode of the source in use.
2. Choose *Uninstall Phawx ON*, the last row under Settings (or press Win+R and run `"C:\Program Files\PhawxON\PhawxON.exe" /uninstall`). It closes Phawx ON, puts back what it had changed (GPU hardware scheduling and Modern Standby too), and removes the startup task and its registry keys. A dock or mouse that is not plugged in then cannot get back its right to wake the PC; the last message names it. AMD limits that cannot be read (see FEATURES) last until Windows restarts. If you had changed GPU hardware scheduling or Modern Standby, restart Windows afterwards.
3. Delete the folder. If `%APPDATA%\PhawxON` or `%LOCALAPPDATA%\PhawxON` exists, delete it too.
4. Only if you turned on the RyzenAdj plugin's *Read power table*, or put `inpoutx64.dll` into the Intel extras plugin's folder: remove the InpOut driver it installed (`sc delete inpoutx64` as administrator, restart, then delete `C:\Windows\System32\drivers\inpoutx64.sys`).

## Using it

### Opening and closing the overlay

| Input | Action |
|---|---|
| Gamepad | Press **Guide** (Xbox button, or PS on a DualSense or DualShock 4). **Back + Start** works too. On a ROG Ally the Armoury Crate and Command Center keys work too. To use your own combo, go to Settings → *Open menu combo*, then hold the buttons you want. Hold X on that row to go back to the default. |
| Touch | Swipe left from the top-right edge of the screen. Settings → *Swipe opens the menu* has the left and the top edge too. Windows 11 has swipes of its own on the right (notifications) and left edge (widgets): use the top edge, or turn them off under Windows' Settings → Bluetooth & devices → Touch. |
| Tray icon | Click to toggle. Right-click for AutoTDP, Start with Windows and Exit. |
| Keyboard | **Ctrl + Alt + P** (and Ctrl + Alt + arrows to step TDP and GPU clock without opening it). If another program already uses Ctrl+Alt+P, Settings → *Open menu combo* says so; pick other keys at *Open the menu* under Hotkeys. Turn off Settings → *TDP and GPU hotkeys* if you need Ctrl+Alt+Up/Down elsewhere, for example in VS Code. |

The overlay never takes focus from the game. **The game still sees the controller while the overlay is open**, so pause it first. Over a game in exclusive full screen Windows shows nothing else, so the overlay stays shut: Phawx ON plays a sound, and says why once the desktop is back. Use borderless or windowed full screen.

### Inside the overlay

| Gamepad | Touch / mouse | Action |
|---|---|---|
| D-pad / left stick up/down | Tap, or swipe up and down anywhere to scroll | Select a row |
| D-pad left/right (held: it repeats, on a long slider in bigger and bigger steps) | Drag the slider sideways, or tap its line | Change the value |
| A | Tap | Toggle or run the selected item |
| LB / RB | Tap a tab | Switch page |
| Hold X (the left face button) or R on the keyboard, about half a second | Touch and hold for 2 seconds (mouse: half a second) | Reset the setting to **Default** (Phawx ON stops managing it). A bar under the row shows the progress. On *Open menu combo* it restores the default combo. |
| Y (the top face button) | Tap the pin at the left of the row (on a slider, on its label line) | Pin the setting to the Quick page, or unpin it |
| On a fan curve: left/right picks a point, A starts editing it, up/down change it by 5 %, A or B ends | Drag a point up or down; hold the graph to reset it | Edit the fan curve |
| B | × at the top | Close the menu |

Holding only resets saved settings. On a setting that is already at Default it just says *Already at Default*, and on a row locked by AutoTDP *Managed by AutoTDP*. On actions, links, the plugin switches and rows that only show what holds now (*TDP preset*, *Start with Windows*) a long press is an ordinary tap. A touch or click that moves more than about 10 pixels is not a tap or a hold: moving up or down scrolls, also when it starts on a slider or beside a curve's points; moving sideways on a slider's line moves the slider, elsewhere it cancels. Windows' own press-and-hold ring, pen feedback and flicks are turned off in the overlay.

Sliders take effect about half a second after you stop, screen modes after a second, switches and other lists at once. A resolution or refresh rate that this monitor has not shown before asks *Keep this mode?* and goes back after 15 seconds without an answer. Once kept, it is not asked about again. How lower resolutions are fitted and the variable refresh rate are asked about each time. Settings marked in red ask first, and a TDP or temperature limit well above the one your device started with asks once. Advanced options are hidden until you turn on **Settings → Show advanced options**. **Settings → UI scale** makes the overlay smaller or larger (75–200 % of the monitor's own scaling).

The overlay never takes keyboard focus from the game, so while it is open Phawx ON watches the R key without taking it: the game sees R too. AutoTDP is turned on and off with the **AutoTDP** switch at the top of the Quick page, or from the tray icon.

### System page

- **Power:** the power plan (where Windows has more than one; it can differ per game and on battery, and the one from before comes back on exit), Windows' minimum and maximum processor state and *Calm CPU*, one switch for the settings that make Windows slow to raise the clocks and quick to lower them; a setting with a row of its own that you set stays yours. Plus (advanced) autonomous mode, duty cycling, boost policy and latency hints. This used to be the Power tab.
- **Fan control:** every fan Phawx ON or a plugin can drive. **Fan mode** is Default (the firmware decides), Auto, Manual (the **Manual fan speed** slider, shown only then), Full speed or **Curve**.
  - In **Curve** a graph appears with 7 points, the fan speed at 30, 40 ... 90 °C. Drag a point, or use the gamepad as in the table above. Moving a point drags its neighbours along so the curve always rises. The current temperature and speed are marked on the graph.
  - About once a second Phawx ON sets the fan from the CPU temperature (Intel package temperature, AMD Tctl, read through PawnIO). Between points it interpolates; at 95 °C or more the fan always runs at 100 %. A manual speed also gives way to 100 % at 95 °C, until the CPU is below 88 °C. It speeds up at once and slows down by at most 5 % a second, so it does not hunt.
  - Without a temperature for 5 seconds the fan goes back to the firmware until readings return. At exit, and after a crash, the firmware gets the fan back as with the other modes.
  - Hold X on the graph to go back to the default curve. The curve is saved in `phawx.ini` and is the same for every game.
- **Lighting:** RGB lights from plugins. Shown only when a plugin adds some.
- **Windows:** Game Mode, Game Bar capture and the other Windows options.
- **Hardware info:** a read-only table, refreshed about once a second while the overlay is open. It lists what the CPU, GPU, display and plugin backends read, plus system, memory, battery and software information. Sensors that are not available on your machine are left out.

### Pins

Pinned settings are listed on the Quick page under **Pinned**, in the order you pinned them, with the page and section they come from. They are saved in `phawx.ini` (`[pins]`), up to 64. A pin on a setting that is currently unavailable, such as one from a plugin that is off, is kept and comes back with the setting.

### AutoTDP

1. On the **Quick** page, turn on **AutoTDP**. It needs PresentMon.
2. Choose a target: 30, 40 or 60 FPS, the refresh rate, half of it, or a custom FPS (20 to 240, in steps of one). Until you do, it is the highest whole part of the refresh rate up to 60: 60 on a 120 Hz screen, 48 on 144 Hz, 45 on 90 Hz. A target that is no whole part, such as 40 FPS on 60 or 144 Hz, judders without a variable refresh rate.
   Your own *CPU max clock* and *GPU max clock*, on the Quick, CPU or GPU page, are the most that AutoTDP may use.
3. Start a game.

The status line shows current and target FPS and the CPU and GPU clock limits AutoTDP has set, not the clocks they run at. When the target cannot be reached it says so ("90 FPS, 120 is out of reach"), with a button for the next lower target, or names the clock ceiling that is in the way. **Keep these clocks** makes the clocks it uses now the most that it may use (your *CPU max clock* and *GPU max clock*): it still goes lower in a lighter scene. The same row takes that back, and max clocks of your own return. Those are ceilings for AutoTDP too, also the ones on the CPU and GPU pages. **Power use** below it shows what is drawn (by the whole machine on battery, by the CPU and GPU otherwise), how many cores are unparked, the EPP, and what AutoTDP is trying at the moment, or else whether the CPU or the GPU is the limit. While AutoTDP runs, the clock, EPP and core controls it manages are locked, and their sliders follow it live: they show the value AutoTDP has set right now ("AutoTDP · 2400 MHz", "AutoTDP · 4 of 6") and the knob glides as it changes. The one it is trying at the moment turns amber and reads "Trying …". Controls AutoTDP is not managing stay yours: the cores when **Find the fewest cores** is off, EPP when it is left to Windows.

**What counts as a game.** A program that covers the whole screen (black bars on two sides are fine if its window has no frame), or one with a saved profile. For a game in a window, save a profile for it once.

**Newer AMD handhelds** (ROG Ally, Legion Go and similar). Their GPU takes only a fixed clock. Until you allow it (GPU page, *iGPU clock control*, or run *Test clocks*), AutoTDP lowers the TDP in its place, never above the one you set, and the Quick page says so. The Steam Deck does not tell its TDP: until you set one, it counts as 15 W. Other chips that do not tell theirs need a TDP of yours first. The TDP follows more slowly than a clock: a few seconds, not at once. Once the fixed clock was used, the iGPU keeps a fixed clock between games until the PC sleeps or restarts: its top clock on the charger, 70 % of it on battery. *Restart GPU driver* ends it on some chips.

**Test clocks** (CPU page). AutoTDP does not know where the clocks of your PC stop doing anything. This measures it once, in about three minutes, at the TDP in force (yours, or *Highest TDP on battery* where that is lower): it takes direct control of the clocks, loads one part after the other and shows a full-screen window meanwhile. Save your work, close all other programs and leave the PC alone until it is done; *Stop* ends it at any time and changes no setting. The results become AutoTDP's floors and ceilings, in every game. The CPU page shows them with the day and the TDP they were found at, and *Forget the results* takes them back. A part that another program disturbed is measured again; if it still does not agree with itself, nothing is stored for it, and the test says so. Where the TDP ends an iGPU, that is not taken for the end of the chip, and no top clock is stored. A CPU's that was found under a low TDP is not used once the TDP is clearly higher. Your own temperature limit stays in force: where the chip runs into it, no top clock is stored. What the test of 1.7.0 had stored is dropped at the first start, because that test could be wrong, and so is a top clock that 1.8.0 stored for an iGPU. Run it again after that, after a BIOS update, with another TDP, or on a much hotter day. Memory speed is only shown. The test also shows between which clocks the GPU does the most per watt, and offers the upper end of that as *GPU max clock*, for play without AutoTDP (*Best GPU speed per watt* on the CPU page does the same later). AutoTDP may go past that one; a max clock that you set yourself binds it.

**Finding an undervolt** (CPU page, where the hardware takes one). *Find an undervolt* lowers the voltage in small steps. At each step it runs a full load at six clocks from 800 MHz up, short bursts on each core alone, jumping clocks and next to nothing, and compares every result with the one from without an undervolt. The last value that held then goes through a longer test: clocks 200 MHz apart from the lowest up, as far as your TDP lets the chip go, and a minute of near idle. The result says which clocks were really reached. An error of the processor in Windows' log counts as a failure. It offers a value that keeps a distance from the last good one, and only if the watts for the same work went down: some chips take the command and ignore it. It takes about ten minutes, longer if something fails, at your own TDP, and on battery from half a charge on. Stopped early, it offers what had held so far. **The PC may well freeze or restart meanwhile, and work that is not saved is lost.** What it tries is written down first, so after a freeze, or if Phawx ON itself ends in the middle, the next start knows what failed, and the next search stays clear of it; it never sets a value by itself. If your own undervolt is deeper than what held, it is turned off and the page says so. A newer AMD iGPU is tested at one clock only unless *iGPU clock control* is on, and the result says that. A pass is a good sign and no proof: a game can ask for more than a test.

*Cycle the clocks* moves the top clocks of CPU, GPU and uncore from the lowest to the highest and round again, 15 seconds each, until you stop it on the Quick page. Play or leave the PC alone meanwhile; profiles and saving go on. Sleep, which comes by itself on battery, and the charger end it. While an undervolt is in use, Phawx ON also looks into Windows' log now and then: a corrected processor error or a restarted graphics driver turns it off, since a freeze may be next.

How it works:

- **Clocks first.** Each frame tells how long the CPU and the GPU worked on it, and from that follows how much slower each may be. The GPU makes the frame rate as long as it has clock to give, since a step of it saves the most; the CPU gets just enough to stay ahead of it. Both go straight there and then follow the scene every second or so. When FPS falls short they go up by what is missing, not to the top. The CPU goes past two thirds of its top clock, where its voltage climbs, only when it is the limit. With V-Sync or a frame limiter the slower frames count, so that few of them miss the screen's refresh.
- **Then cores, EPP and the uncore clock**, while the frame rate is steady: all of them at once, then one at a time. A trial parks cores (**CPMAXCORES**; on a hybrid CPU the P-cores first, all of them where there are four or more E-cores), raises EPP by 15 (from 50 up to 80) or lowers the uncore clock. Cores of one kind are parked only while the CPU runs at its floor. The clocks go on holding the frame rate meanwhile. AutoTDP keeps the change only if the machine then draws clearly less and the 1% lows held, and otherwise puts back the setting and the clocks. A trial that saved nothing is tried again later, less and less often; a value that cost frames is left alone for 10 minutes.
- **Inputs.** Windows sends all cores to full speed for a moment on an input or when an app starts. With a game under AutoTDP it does not, unless you set the latency hints yourself.
- **When frames fall short** with cores parked or EPP raised and the CPU is the limit, all cores and an EPP of 50 come back before its clock goes past two thirds. EPP 0 is tried when even that is not enough, and used only while it gives more frames. What was proven to save power comes back with a lighter scene.
- **Stutters and loading.** One slow frame changes nothing. When they come more often than every ten seconds they count as frames that miss the screen's refresh. In a loading screen (up to about 30 s) the CPU gets two thirds of its top clock, and its low frame rate is not taken for a missed target.
- **Floors.** A clock goes no lower than its floor, the point where less clock saves nothing, except while the game still runs clearly above the target there. At least half of the cores stay unparked, and on a hybrid CPU at least one E-core (and one P-core where there are fewer than four E-cores). It never allows more cores than your own **P-cores** / **E-cores** / **Cores** settings (or the power plan) already do, also when a profile changes them while AutoTDP runs. Phawx ON reads which cores Windows has really parked, so it skips limits that change nothing and adjusts to how Windows rounds the percentage.
- **Timing.** A package reading settles in a second. A battery that only updates every few seconds makes each trial wait for a few updates. Without any power reading AutoTDP only parks cores where the GPU is clearly the limit and the CPU mostly idles, and leaves EPP at 50.
- **Power limits.** While AutoTDP holds a game, the short bursts that the firmware allows above the TDP are off, as they cost the most for a frame that need not come sooner. A boost that you set yourself stays.
- **Out of reach.** If the target cannot be reached, AutoTDP holds what the machine does reach. The part that limits it stays at full speed and only the other one is slowed, which under a TDP limit can even raise the frame rate. Where it cannot tell which part that is, it checks now and then for 2 seconds whether a little more clock gives more. A game that limits itself (30 fps, a frame limiter) is held there without such checks.
- **The next launch.** Where a game settled is remembered with its target, for the last 32 games. The next launch starts a little above that and not at full speed. *Revert everything* forgets it.
- **No game.** The clock caps come off, and core parking and a tuned EPP go back to your or Windows' settings. If the game is back within a minute (a pause, alt-tab), clocks, cores and EPP go straight back to where the search was. Everything is restored when AutoTDP stops, when Phawx ON exits, and after a crash.

Under **CPU → AutoTDP tuning** (advanced):

- **Find the lowest uncore clock** (Intel): On by default. Tried like cores and EPP, and kept only where it saves power.
- **Find the fewest cores**: On by default (CPUs with three cores or more).
- **EPP while AutoTDP runs**: *Tune for power* (the default) starts at 50 and looks for a higher EPP; 0 is used only while it gives more frames. *0 (costs power)* keeps EPP at 0 while AutoTDP runs, as 1.2 did. *Windows* leaves EPP alone.
- Floors, ceilings, *FPS tolerance*, *How fast clocks rise* and *fall* and *Wait before going lower* are there too. With more than one GPU each has its own floor and ceiling.

AutoTDP holds the frame rate with the clocks. It lowers the TDP only where there is no GPU clock to move, or where the GPU ignores its limit. In every game it sets the chip's other power limits to the TDP, so that there are no bursts above it. Set a TDP on the Quick page if you also want a lower cap: the chip then draws no more than that, unless you allow it with *Boost TDP*.

`make sim` runs AutoTDP and the frame rate code against a simulated handheld (`tests/autotdp_sim.c`, under wine off Windows), frame by frame: GPU-bound and CPU-bound games, stutters, loading, a power limit, no GPU clock, the TDP in its place, other programs in front, frame limiters and more. It does not show how a real chip shares its power limit, heat, or how generated frames are really timed. What it says about watts and frame rates is simulated. It checks that the frame rate holds, that the power ends close to the best any setting could reach, and that every setting is restored.

### Per-game profiles

Per-game profiles are off until you turn on **Settings → Per-game profiles**, or save your first profile:

1. With the game in front, open the overlay.
2. Set it up as you like.
3. Go to **Settings → Save profile for current game**. This also turns per-game profiles on. What you set up with the game in front then belongs to its profile, also when you looked at another program or restarted the game in between. What you change on the desktop or in other programs stays global. This is remembered until Phawx ON closes, so save the profile in the same session.

A profile also remembers whether AutoTDP is on, and its target. Settings with an on-battery value keep it per profile too.

**Without the game in front:** Settings → *Profiles of other programs* → *New profile for* lists the last programs that were in front since Phawx ON started, and *Pick a file* takes any other. *Save the settings now as its profile* saves what is in force. *Saved profiles* lists all of them, *Delete this profile* deletes the one shown, and *Copy this profile* gives the same settings to the program under *New profile for*.

**Two games with the same file name.** A profile notes the file it was saved for. A second `Game.exe` in another folder does not use it, and gets a profile of its own, `Game.exe (folder)`, when you save one. A profile from 1.8.0 or older, or one whose game was moved, still counts for every program of that name.

A profile holds every setting as it was when you saved it. A setting that came with a later version follows the global one until you change it in that game.

Phawx ON switches to a profile when its game comes to the front and back to your global settings when the game has closed or another program takes the whole screen. An overlay, a chat, a small window, the desktop or File Explorer do not end it while the game runs. With *Keep a game's profile* off, any other program in front does. *Delete current game profile* shows whose it is and asks first. *Revert everything to defaults* keeps saved profiles but turns per-game profiles off. Profiles work without PresentMon. If you saved profiles with Phawx ON 1.0, profiles stay on after the update.

### Plugins

The **Plugins** page starts with the status of the two components Phawx ON relies on:
- PawnIO, for hardware access;
- PresentMon, for FPS.

Each shows *… is loaded and running* in green, or a red ✗ with what is wrong (*PawnIO driver is not running*, *PawnIO modules are missing*, *PresentMon service is not running*, *… is not installed*) and a **Download** link to the official site. *Checking PresentMon…* shows for a moment after Phawx ON starts.

Below that is every plugin found in the `plugins` folder next to `PhawxON.exe`, with an on/off switch and a status line: *Running*, *Not running*, or *Not running · …* with the reason. Plugins are off until you turn them on; turning one on asks first, because plugins run with administrator rights and full hardware access. Changes apply at the next start: use **Restart Phawx ON to apply**. Plugins only run when Phawx ON is under Program Files; anywhere else they show *extract the zip into Program Files*, and in a folder that others can change *unsafe folder, see Settings*. A plugin that crashes or hangs Phawx ON is turned off automatically at the next start, and Phawx ON still restores the hardware. To write one, see the plugin guide: [docs/PLUGINS.md](docs/PLUGINS.md) in the repository, `sdk\PLUGINS.md` in the zip, next to the SDK header and an example plugin.

The zip includes the **RyzenAdj** plugin (`plugins\ryzenadj\`), off by default. It sets AMD APU power limits through RyzenAdj's `libryzenadj.dll` on machines where Phawx ON's own SMU control through PawnIO does not work, and stands down where it does. It needs RyzenAdj's Windows release files copied next to it. Be aware of what it brings:
- It uses the WinRing0 driver instead of PawnIO. While the plugin runs, **any program on this PC can use that driver to take full control of it.** Windows may block the driver.
- Its optional *Read power table* setting also installs the InpOut driver, which has the same problem, **stays installed after Phawx ON exits** and loads at every boot until you remove it.
- Without *Read power table* (or on CPUs whose table cannot be read), the limits it sets are not read back or restored when Phawx ON exits.

See the RyzenAdj section of the plugin guide for setup, the risks and how to remove InpOut.

The **Intel extras** plugin (`plugins\intelextra\`), off by default, adds what PawnIO's signed modules do not allow on Intel: raising the second power limit that some firmware holds below the TDP, whether the CPU or the GPU gets the power first, race to halt and the energy efficient turbo. It needs `inpoutx64.dll` or `WinRing0x64.dll` with its `.sys` copied next to it, and brings the same risks as above.

The zip also has two device plugins, both off by default:
- **ROG Ally**, Ally X and ROG Xbox Ally (`plugins\rogally\`): the operating mode (Silent, Performance, Turbo) and the fan speeds, through ASUS's own driver that Armoury Crate installs.
- **Legion Go** (`plugins\legiongo\`): the performance mode (Quiet, Balanced, Performance) and fan full speed, through Lenovo's WMI interface.

Each one checks the maker and model and does nothing on any other machine.

### Hotkeys

Settings → **Hotkeys** lists every action: open the menu, TDP and GPU max clock (the one on the Quick page) up and down, AutoTDP, next FPS target, TDP presets, refresh rate, power mode, fan mode, per-game profiles, and *Start program 1* and *2*. Select one and press the new keys: Ctrl, Alt or Win with another key, or F13 to F24 alone. The device's own keys (volume, media, Insert, Pause, Scroll Lock) work alone too, after a warning: such a key then does nothing else. Keys that another program or another action already has are refused, with the reason. Hold X on a row to put it back.

- **Gamepad combinations.** Select an action and hold **Back, Start or Guide with one or more other buttons** instead, such as Back + D-pad up. None is set at first. They work with the menu closed, and only when no other button is down (a trigger may be). The game sees the buttons too, so Guide is the safest: games never get it, though Windows' Game Bar (System → *Guide button opens Game Bar* turns that off) and Steam may react to it. When a combination contains the one that opens the menu, the menu opens as you let go instead of as you press.
- **On battery** a hotkey changes the battery's value, as the menu does. While the menu shows the other set of values, that one is changed.
- **Your own programs.** Pick a program, batch file or shortcut at *Program 1* or *2* (for a PowerShell script a .bat or a shortcut that starts it). It starts with your normal rights, not as administrator, the way a double click in Explorer would start it. Explorer has to be running for that.
- **Sound for hotkeys** (off by default) plays Windows' own sounds when a hotkey worked or did not: over a game in exclusive full screen no message can be seen.
- **Refresh rate.** The key switches at once between modes this monitor has shown before. A new one opens the menu and asks.

### Screen follows the FPS target

On the Quick page, off by default. While AutoTDP runs with a target in FPS (30, 40, 60, custom, or the one it starts with), it sets the lowest refresh rate your screen offers that is a whole multiple of the target: 40, 80 or 120 Hz for 40 FPS. With *Refresh rate* or *Half refresh* as the target it waits, since those come from the rate. Each frame then stays on screen equally long, and a low refresh rate needs less power. Your own refresh rate comes back when AutoTDP stops or when you turn this off. If no rate fits, nothing changes. It is always Windows' main screen that follows, also when the game is on another one. A rate this monitor has not shown before asks *Keep this mode?* once, which is why it is not on by itself: turn it on in the menu and the question comes there, not over a game. *Get started* proposes it where the screen could run slower for your target.

## Build

You need `x86_64-w64-mingw32-gcc` and `windres` from mingw-w64 (Debian/Ubuntu: `apt install mingw-w64`, or MSYS2 on Windows) and GNU make.

```sh
make -j8        # build/PhawxON.exe and the plugins in build/plugins/
make dist       # dist/PhawxON-<version>.zip: PhawxON\ with plugins\ryzenadj and sdk\
make clean
```

`make test` checks the logic and `make sim` AutoTDP; off Windows they need wine. `make exetest` runs the finished exe on made-up hardware ([tests/exe](tests/exe/README.md)), on Linux only, with wine, Xvfb and openbox.

The build uses `-Wall -Wextra` and should produce no warnings. The version is set in `src/version.h`; `res/phawx.manifest` repeats it, and `make dist` fails if the two differ. `.github/workflows/release.yml` builds the zip and publishes the GitHub release `v<version>`, the zip and its `SHA256SUMS.txt`, with `RELEASE_NOTES.md`, when you run it manually on `main`. It runs the tests first and refuses a version that is already out.

## Adding a hardware backend

Hardware support can be added as a [plugin](docs/PLUGINS.md), a separate DLL built and shipped on its own, or as a built-in backend. A backend is one C file that controls some hardware. The UI draws its controls automatically, profiles save them, and AutoTDP can drive its clocks. Adding one takes three steps:

1. Create `src/<area>/<name>.c`. The Makefile picks it up automatically.
2. Add `extern ph_backend bk_<name>;` and `&bk_<name>,` to the table in `src/registry.c`.
3. Run `make`.

```c
#include "phawx.h"

static int orig_mhz = -1, wrote;

static int get_clk(ph_ctl *c, int32_t *out) { /* read hardware */ *out = 1200; return 0; }
static int set_clk(ph_ctl *c, int32_t mhz)  { /* write hardware */ wrote = 1; return 0; }
static void rel_clk(ph_ctl *c)              { if (wrote) set_clk(c, orig_mhz); }     /* back at Default */

static ph_ctl ctls[] = {
    { .key = "mygpu.maxclk", .label = L"GPU max clock", .type = CT_SLIDER, .page = PG_GPU,
      .flags = CF_OPTIONAL | CF_REAPPLY | CF_PROFILE | CF_AUTOTDP,
      .min = 300, .max = 2000, .step = 50, .unit = L"MHz",
      .get = get_clk, .set = set_clk, .release = rel_clk, .fmt = fmt_mhz, .order = 10 },
};

static int clk_max(ph_clk *d, int mhz) { return set_clk(NULL, mhz); }
static int clk_reset(ph_clk *d)        { return set_clk(NULL, orig_mhz); }

static ph_clk clk = { .name = L"My GPU", .min_mhz = 300, .max_mhz = 2000, .step_mhz = 50,
                      .set_max = clk_max, .reset = clk_reset, .prio = 20 };

static int  probe(void) { return 1; /* does this machine have the hardware? */ }
static int  init(void)  { get_clk(NULL, &orig_mhz); ph_register_ctls(ctls, PH_ARRAY(ctls));
                          ph_register_gpu_clk(&clk); return 0; }
static void shutdown(void) { if (wrote) set_clk(NULL, orig_mhz); }

ph_backend bk_mygpu = { "mygpu", L"My GPU", BK_GPU, probe, init, shutdown, NULL, NULL, 0 };
```

**Rules for backends**
- **`probe`**: return 0 when the hardware isn't present.
- **`init`**:
  - Read the current values so that `def` reflects the hardware.
  - Set `CF_HIDDEN` on anything you can't read.
  - Register your controls and clock domains.
- **`shutdown`**: undo every change you made. It runs on exit, on logoff and from the crash handler.
- **Default**: give every `CF_OPTIONAL` row a `.release` that writes the old value back, and set `CF_KEPT` if it cannot. Note originals with `jr_put` before the first write, and use `ph_lock` for a lock that `shutdown` needs.
- **`resume`** (optional): runs after sleep. Every control away from Default is then applied again automatically (also on AC/DC changes and profile switches), so `set` must be idempotent.
- **`tick`** (optional): runs about once a second while the menu is open, and after every such re-apply. Keep it cheap.
- **Hardware access**: go only through `drv_*` (PawnIO) or an official vendor API. Load vendor DLLs with `LOAD_LIBRARY_SEARCH_SYSTEM32`, or from Program Files only.
- **Clock domains**: `ph_clk` domains with higher `prio` win. AutoTDP uses the best CPU domain and the selected GPU domain. `util` (busy %) improves bottleneck detection.

## License

MIT. See [LICENSE](LICENSE). The PawnIO modules are by namazso, LGPL-2.1; LICENSE has the details.
