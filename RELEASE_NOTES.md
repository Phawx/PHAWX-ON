Phawx ON 1.9.1

Four small fixes to 1.9.0. They were tried on simulated hardware only: **nothing in them has been confirmed on a real device yet.** Your settings stay as they are. Exit the old version from its tray icon before you copy the new files.

- **Light games with *iGPU clock control* on draw less.** The CPU now also slows down once the GPU is at its lowest clock and there are still far more frames than asked for. In our simulations that is 3 to 10 % less power on newer AMD handhelds, and other games draw the same.
- **The iGPU rests between games beside a *GPU max clock* of your own.** With *iGPU clock control* used, it stayed fixed at that clock, even where that is above the 70 % of its top at which it rests on battery.
- **A pause or alt-tab no longer makes AutoTDP repeat tries of EPP 0 that gave nothing** in the same game.
- **Plugins:** a slider that AutoTDP has, and whose range comes late, is set once AutoTDP stops and not while it runs.

*iGPU clock control* stays off until you turn it on.

Phawx ON 1.9

This version fixes what an independent review of 1.8 found, seen from a handheld: as little clock and voltage as the target needs, and sleep that does not drain the battery. It was tried on simulated hardware only: **nothing in it has been confirmed on a real device yet.** Hardware settings that you never set still start at Default. Exit the old version from its tray icon before you copy the new files.

Changes without asking, please read
- **AutoTDP's target, if you never picked one,** is no longer the full refresh rate. It is the highest whole part of it up to 60 FPS: 60 on a 120 Hz screen, 48 on 144 Hz, 45 on 90 Hz. For the full rate pick *Refresh rate* under *Target*. A target that you picked stays.
- **Your own max clocks count while AutoTDP runs.** *CPU max clock* and *GPU max clock* are the most that it may use now. If a game no longer reaches its target, set them back to *No limit*.
- **EPP under AutoTDP starts at 50, not at 0.** 0 is used only while it gives more frames. *EPP while AutoTDP runs* (advanced) has the old way.
- **No bursts above your TDP while AutoTDP holds a game,** unless you set *Boost TDP* or *Boost above the TDP* yourself.
- **Fewer or other cores.** On hybrid Intel CPUs with four or more E-cores AutoTDP may let all P-cores sleep. On CPUs with one kind of core at least half of them stay awake (it was two).
- **Your limits are held in games on battery.** Phawx ON keeps putting yours back when the maker's software changes the TDP. *Keep my limits in games* turns that off.
- **TDP presets** start at 8, 12 and 17 W in place of 8, 15 and 25. One that you set yourself stays.
- **A game's profile stays while the game runs,** also with a chat, a launcher or another small window in front. *Keep a game's profile* off brings the old way back.
- **An undervolt of an NVIDIA or Arc card also lowers its top clock** by the same step, so it cannot end as an overclock.
- *Hibernate if it wakes by itself* is *Hibernate if nobody is there* now, with a time. If it was on, it is set to 2 minutes.
- A top clock that *Test clocks* of 1.8 stored for an integrated GPU is not used any more: run the test again.

AutoTDP
- **It goes straight to the clocks that a frame needs,** instead of going down step by step. In our simulations it draws 3 to 18 % less than 1.8 at the same target on most chips, and settles in about 10 seconds instead of 40. A few cases draw a little more.
- New: targets of 30, 40 and 60 FPS, a button for the next lower target when one is out of reach, and *Keep these clocks*.
- A GPU that ignores its clock limit is noticed, and the TDP is used in its place. A Steam Deck does not tell its TDP: until you set one, it counts as 15 W.

Sleep
- New: a **Sleep page**. What the last sleep used, how deep it was, what woke the PC, and *Fix standby drain*, one switch for what stops most of it. Below it are the devices, drivers, services and programs that may wake the PC or keep it awake, each allowed or blocked.
- After Modern Standby your limits, undervolts and fan are put back in place too.

Undervolting and Test clocks
- *Find an undervolt* also tests light load, changing clocks and near idle, and offers a value only if the PC then draws less for the same work.
- New: *Cycle the clocks*, a longer check while you play. While an undervolt is in use, processor errors in Windows' log turn it off.
- Nothing raises your TDP for a test any more. *Test clocks* also shows the best GPU speed per watt.

Power, fans and screens
- New: *Highest TDP on battery*, one cap for every game, preset and key. *Boost above the TDP*. On Intel a temperature limit, and what slows the chip down.
- A manual fan goes back to the firmware before sleep, without a temperature, and after Windows restarted. Four more GPD models have fan rows (advanced).
- The ROG Ally plugin also runs on the ROG Xbox Ally.

Menu and settings
- *Get started* leads through what is missing, and most rows say which way saves power and what that costs. The README has a short list of what saves the most.
- Some names changed: the GPU page's *GPU max clock* has *(driver)* or *(chip)* behind it now, so that it is not taken for the one on Quick.
- A freeze no longer damages `phawx.ini`, and a setting that the chip does not offer for one start keeps its value.
- New: a profile each for two games with the same file name, copies of profiles, the device's own keys as hotkeys, the menu's swipe from another edge, *Restart into the BIOS*, *Uninstall Phawx ON*.

Known limits
- On newer AMD handhelds the GPU takes only a fixed clock. Once used (*iGPU clock control*), it stays until the PC sleeps or restarts, at 70 % of its top clock on battery while no game runs.
- Back to 1.8.0: it reads this version's `phawx.ini`, but takes a target of 30, 40 or 60 FPS for *Custom* with the number last set there.

If 1.8 or 1.7 was ended in Task Manager, the first start of this version puts back what it had left behind.

Phawx ON 1.8

This version fixes what an independent review of 1.7 found, and adds what was still missing next to it. AutoTDP draws less at the same target. It was tried on simulated hardware only: **nothing in it has been confirmed on a real device yet.** Each hardware setting starts at Default, so nothing changes until you set it.

Changed, please read
- **The TDP is now a real cap.** *Boost TDP* at Default is the same as the TDP. If you set only the TDP before, short bursts above it are gone until you set *Boost TDP*.
- **Undervolts are the same in every game now.** If you had different ones per game or on battery, the smallest is used everywhere. If it was not set everywhere, it is off: 1.7 also wrote Default into game profiles by itself. The row then says what it was.
- **Floors and ceilings for AutoTDP are the same in every game**, and clocks that *Test clocks* stored in 1.7 could be wrong, so they are dropped at the first start. Run it again.

AutoTDP
- **Closer to the target.** It settles about 2 % above the target instead of 4 to 5 %, and takes 2 to 7 % less power in most simulated games. A light game with a low target takes about a fifth less.
- **Newer AMD handhelds.** While their GPU clock is not in use, AutoTDP lowers the TDP in its place. A game far above its target then takes about 40 % less power in the simulation; 1.7 saved nothing there.
- With V-Sync fewer frames come late. A single stutter no longer pushes the clocks up.
- The status says when a target is out of reach, which target would save power, and which ceiling or limit is in the way.
- Where a game settled is remembered for its next launch.
- The target goes in steps of one, and *Screen follows the FPS target* picks the lowest refresh rate that shows every frame equally long.

Undervolting and Test clocks
- New: *Find an undervolt* and *Test my undervolts*. The PC may freeze or restart meanwhile; the next start knows what failed and never sets a value by itself.
- An undervolt goes down one small step at a time and has to be kept within 10 seconds. After a crash or a failed test it can only be made smaller until you allow it again.
- *Test clocks* no longer takes a power limit, heat, another program or your own limits for the chip's end.
- New: a limit for the memory clock on NVIDIA cards from Ampere on, and on Raven, Picasso and Dali; the turbo limit by number of busy cores; Curve Optimizer for single cores (advanced).
- Fixed in Intel extras: *Race to halt* and *Energy efficient turbo* were swapped.

Power and sleep
- A TDP or temperature limit that other software changes is put back within seconds, also with the menu closed.
- EPP, core and clock settings also count when Windows' power mode is not Balanced, and stay when another program switches the power plan.
- New: *Calm CPU*, the power plan, battery health, Windows' controller input, more SSD settings. Sleep settings can differ on battery.
- Hibernating after a wake-up in the bag also works on handhelds without a lid.

Presets, hotkeys and profiles
- A TDP preset no longer comes back over your battery TDP, a game's TDP or a TDP you chose since.
- Every hotkey can be changed, every action can get a gamepad combination, and two can start your own programs, with your normal rights.
- Profiles can be seen, deleted and made for programs that are not in front.

Screens
- New: *More modes* adds resolutions (Radeon and Intel) and refresh rates (Radeon). Intel: the range of the variable refresh rate, within what the screen reports.
- Scaling settings reach a screen that you plug in later and are not written again when nothing changed. They ask *Keep this mode?*.

If 1.7 was ended in Task Manager, the first start of this version puts back what it had left behind.

Phawx ON 1.7

This version adds Test clocks, undervolting, and the clock, display and sleep controls that were still missing, and AutoTDP uses the new clocks. It was tried on simulated hardware only: **nothing in it has been confirmed on a real device yet.** Each hardware setting starts at Default, so nothing changes until you set it. Exit the old version from its tray icon before you copy the new files.

New: AutoTDP
- **Test clocks** (CPU page). Measures where the clocks of your PC stop adding speed and where they stop saving energy, for the CPU, the GPU and the uncore, and keeps AutoTDP between them. It takes direct control of the hardware for about two minutes. Save your work first, and do not use the PC until it is done.
- **The GPU on newer AMD handhelds.** Their chips take one fixed clock instead of a limit. Turn on *iGPU clock control* on the GPU page, or let Test clocks check whether yours follows it. AutoTDP then slows the GPU too. A fixed clock lasts until the PC sleeps or restarts, also after Phawx ON exits; at exit it is set to the highest clock AMD rates the chip for.
- **Smaller steps at the target**, and on Intel a lower **uncore clock** where it saves power. AutoTDP still holds the target with the clocks alone, without a frame limiter. In the simulated games it draws about as much as 1.6 did.

New: hardware
- **Undervolting** where the hardware allows it. Too much of it can freeze or restart the PC, and work that is not saved is lost: go down in small steps. If Windows goes down while an undervolt is in use, Phawx ON leaves all of them off until you turn them on again.
  - Intel: only chips whose voltage control is open. Many newer ones lock it, and then no such row is shown.
  - AMD Ryzen APUs: Curve Optimizer. Not on Mendocino, and on Strix and Krackan for the CPU only. Default is AMD's own curve, not one that was set in the BIOS.
  - Radeon cards: a lower voltage. NVIDIA and Arc cards: a higher clock at the same voltage, which saves power together with a max GPU clock.
- Turbo limits and uncore clock limits on Intel.
- Display: how lower resolutions fill the screen, integer scaling, Virtual Super Resolution, Vari-Bright and extra refresh rates on Radeon; scaling and retro scaling on Intel. More Radeon 3D settings, as advanced options.
- Sleep: when the PC hibernates, what may wake it, and hibernating again after it woke with the lid closed. PCI Express and SSD power saving. One thread per core.

New: **Intel extras** plugin, off by default
- Raises the second power limit that some firmware holds below the TDP, and sets whether the CPU or the GPU gets power first, race to halt and the energy efficient turbo.
- **It needs drivers that are not included and are not safe.** You copy InpOut or WinRing0 into its folder yourself. While such a driver is loaded, any program on the PC can use it to take full control of the PC, and InpOut stays installed after Phawx ON exits. Windows may block them; Phawx ON never turns off a Windows protection. Read the plugin guide first.

New: at hand
- Three **TDP presets**, and ten actions that can get **hotkeys** of your own.
- The TDP and AutoTDP's clock limits as sensors in HWiNFO.

Not included
- A limit for the memory clock. Its speed is measured and shown.
- A wider variable refresh rate range and custom resolutions.

Phawx ON 1.6

This version fixes what an independent review of 1.5 found. The fixes were tried on simulated hardware only, not on real devices yet. Each hardware setting still starts at Default, so nothing changes until you set it.

Fixed: settings go back
- **Default really means Default.** Setting the TDP, boost TDP and other limits back to Default restores the value from before Phawx ON changed it, at once. Before, the last value stayed. If the firmware has changed it since (plugging in), Default restores that newer value. On some AMD chips the limit stays until Windows restarts, and the row says so.
- **The CPU clock limit goes away** when AutoTDP stops or no game is in front.
- **After a crash or a kill.** If Phawx ON is ended in Task Manager, the next start puts the hardware, the Windows power settings and the screen mode back. A power mode, power plan value or Radeon tuning you changed yourself in between stays. A crash inside a graphics driver no longer keeps the rest from being restored.
- Radeon settings, Game Mode, Game Bar capture and the touch keyboard go back on exit. GPU hardware scheduling and Disable Modern Standby need a Windows restart, so they stay until you set them to Default, and the app says so.
- *Power mode* is put back for plugged in and battery separately.
- Phawx ON notices when something else changes the TDP and sets it again, and says so if it does not hold.

Fixed: AutoTDP
- **Stutters and loading screens** no longer throw the clocks to full speed for minutes.
- **A TDP limit that keeps the target out of reach**: AutoTDP now leaves the part that limits the game at full speed, instead of ending up slower than without it.
- **Browsers and other windows are no longer tuned as games.** A game is a program that covers the whole screen (black bars on two sides are fine if its window has no frame), or one with a saved profile. For a game in a window, save a profile once.
- On newer AMD handhelds, which take no GPU clock command, the Quick page says that only the CPU is slowed and what to do instead.
- Radeon and Arc graphics cards count in the power reading. A frame limit in the game, a new power plan and your own core limits are respected while it runs.
- Changing the target in a game no longer restarts the search. A clock limit that the driver refuses to lift at that moment is lifted later, also after AutoTDP is turned off.

Fixed: profiles and settings
- Changes you make with a game in front no longer end up in your global settings when you save its profile, also after a look at another program or a restart of the game.
- The profile stays while you look at the desktop, and goes when the game has closed. Profiles work without PresentMon.
- *Revert everything to defaults* now does so for every setting, battery values and custom combo included.
- Resolution and refresh rate are saved by value for each monitor. A new mode asks *Keep this mode?* and goes back after 15 seconds without an answer. If you use an external screen, set them once more.
- Game names in any script work. `phawx.ini` is converted to UTF-16 at the first start; older versions read it too.

Fixed: overlay
- Scrolling over a slider or fan curve no longer changes it.
- A TDP or temperature limit well above what your device started with asks once.
- The Quick page says when TDP needs PawnIO, a value the hardware refused is marked, and the header shows whose settings you are changing. The switch is called **AutoTDP**.
- The first time you open the menu with a gamepad, it tells you that the game still sees the controller.

Fixed: starting and installing
- **Start with Windows** also works on battery, and repairs its task if Phawx ON was moved.
- **Unsafe folder.** Phawx ON runs as administrator, so plugins and *Start with Windows* need a folder that only administrators can change. A folder that was moved to Program Files instead of extracted there is not; **Settings → Make this folder safe** fixes that.
- `PhawxON.exe /uninstall` puts back what Phawx ON changed (exceptions: see the README) and removes the startup task and registry keys.
- The release is the zip only, with a SHA-256 checksum. The files are not code-signed.
- The GPD Win Mini fan rows need *Show advanced options*. The first use, also of a saved fan mode, runs the fan at full speed for a few seconds to check that it follows, and hides the rows if it does not.

If you read session logs with a script: the two clock columns are now called `cpu_max_mhz` and `gpu_max_mhz`.

Phawx ON 1.5

Everything new here is untested on real hardware so far. Each hardware setting still starts at Default, so nothing changes until you set it.

New
- **Plugged in and on battery.** Any setting can have its own value on battery. A *Settings for: Plugged in / On battery* switch at the top of the Quick page picks which set you are editing, and starts on the one you are using. Rows with a battery value show a small battery mark; hold reset on the battery set to make a row the same as plugged in again. Phawx ON swaps the sets when you plug in or unplug, and after sleep. Game profiles keep their own battery values. Note that on battery, a setting you change becomes its battery value, and the plugged-in value comes back when you plug in.
- **AutoTDP per game.** Game profiles now remember whether AutoTDP is on. It starts or stops when the game comes to the front, and goes back to your usual setting when it leaves.
- **TDP and GPU hotkeys.** Ctrl+Alt+Up/Down raise and lower the TDP, Ctrl+Alt+Shift+Up/Down the GPU max clock, one step per press, with a toast showing the new value. While AutoTDP holds the GPU clock the toast says so instead. Settings → *TDP and GPU hotkeys* turns them off and says when another app already uses the keys.
- **PlayStation pads and ROG Ally keys.** DualSense, DualSense Edge and DualShock 4 (USB and Bluetooth) open and drive the overlay; PS is the Guide button. The ROG Ally's Armoury Crate and Command Center keys open it too. Nothing is read when no such pad is connected.
- **Device plugins**, off by default: **ROG Ally** (operating mode and fan speeds) and **Legion Go** (performance mode and fan full speed). Each checks the maker and model and does nothing elsewhere.
- **Deep core sleep (CC6)** and **Firmware power profile** (Power saving / Max performance) on AMD, as advanced CPU settings.
- **AMD Fluid Motion Frames** and the **Intel Graphics power plan** (Max battery / Balanced / Max performance) on the GPU page, where the driver offers them.
- **Hardware info** shows clocks and temperatures for each core.
- **Session log** for testers: Settings → *Save a session log* (off by default) writes one CSV line per second while AutoTDP runs a game (FPS, 1% low, target, clocks, cores, EPP, power, TDP and what AutoTDP is trying), one file per game session in a `logs` folder. *Open logs folder* opens it.

Changed
- The AutoTDP simulation and the new logic tests run on every push, and a release is not published if they fail.

Phawx ON 1.4

New
- **Core sliders on the Quick page.** How many cores Windows may keep unparked, as a count: **P-cores** and **E-cores** on hybrid CPUs, **Cores** on CPUs with one kind of core ("4 of 6"). They replace the *max unparked* percentages on the CPU page; a saved global value is carried over. AutoTDP never goes above what you set here.
- **Watch AutoTDP work.** While it runs, the sliders it manages (CPU and GPU max clock, EPP, cores) show the value it has set right now and glide as it changes them. The one it is trying turns amber and reads *Trying …*. Settings it is not managing stay adjustable: the cores when *Find the fewest cores* is off, EPP when it is left to Windows.
- **UI scale** in Settings: make the overlay smaller or larger, 75–200 %.

Phawx ON 1.3

New
- **AutoTDP holds the frame rate with the least power.** It still lowers the CPU and GPU clocks while the frame rate holds. It now also looks for the fewest cores Windows needs to keep unparked (per core type on hybrid CPUs) and for the highest EPP that still holds the frame rate. Each change is checked against the power draw: on battery without a charger, the battery's discharge rate for the whole machine; otherwise the CPU package (Intel RAPL, AMD power table) plus an NVIDIA GPU. It tries one thing at a time. A clock step near the limit is kept unless the draw goes up. Fewer cores or a higher EPP is kept only when the machine then draws clearly less at the same frame rate and 1% lows, and the clocks may rise a little to make up for it. When frames fall short it goes back toward all cores and EPP 0 at once. At least two cores stay unparked, and on hybrid CPUs two P-cores and an E-core. It never allows more cores than your own *Max unparked cores* settings do. After a pause or alt-tab of under a minute it picks up where it was.
- **Power use** on the Quick page, under the AutoTDP status: the draw, the unparked cores, the EPP and what AutoTDP is trying. The header strip shows the draw too.
- **Battery draw** in Hardware info: what the machine takes from the battery.
- `make sim` runs AutoTDP against a simulated handheld and checks the frame rate, the power against the best any setting could reach, the core floors, and that everything is restored.

Changed
- **Find the fewest cores** (formerly *Dynamic core parking*, CPU → AutoTDP tuning) is on by default and works on all CPUs with three cores or more, not only hybrid ones. It parks cores step by step instead of half of a core type at once.
- **EPP while active** (formerly *Force EPP 0 while active*) has three settings. *Tune for power* is the new default. *0 (fastest)* is the old behaviour. *Windows* leaves EPP alone. A saved On or Off keeps its meaning (0 or Windows).
- Without a game, AutoTDP now puts core parking and a tuned EPP back to Windows' settings, instead of leaving them as they were.
- When the target cannot be reached, AutoTDP holds the frame rate it does reach, a little under it, and lowers what is not the limit (such as the CPU clock in a GPU-bound game). Before, it kept everything at full speed.

Phawx ON 1.2

New
- **System page sections.** The Power tab is now the Power section of the System page, followed by Fan control, Lighting, Windows, a section for each plugin, and Hardware info.
- **Fan curves.** Fan mode has a new **Curve** setting for the GPD Win Mini fan and for plugin fans. Draw the fan speed against the CPU temperature on a graph (7 points, 30–90 °C) by dragging the points, or pick a point with left/right and press A to change it with up/down. Phawx ON follows the curve about once a second, always runs the fan at 100 % from 95 °C, and hands the fan back to the firmware if it cannot read the temperature.
- **Lighting section.** RGB lights from plugins are grouped in their own section.
- **Hardware info.** A table at the end of the System page lists everything Phawx ON can read: system, BIOS and Windows, CPU name, cores, load, clock, power and temperature, memory, GPU readings, display mode, fan speeds, power source and battery, and the state of PawnIO and PresentMon.

Changed
- AMD APUs without a power table (Van Gogh, Mendocino and others) now show their temperature, read from the SMN thermal register, on the CPU page and for fan curves.
- Plugins: rows on `PHX_PAGE_POWER` are shown on the System page. On System each plugin gets a section of its own.

Phawx ON 1.1.1

Fixed in 1.1.1
- **PawnIO showed "modules are missing" after installing PawnIO.** PawnIO's installer only installs the driver; programs are meant to bring the modules they use. Phawx ON now ships the signed modules it needs (IntelMSR, IntelMCHBAR, AMDFamily17, RyzenSMU, LpcACPIEC from PawnIO.Modules 0.2.11) in `plugins\PawnIO\modules\`, with a copy built into the exe, so installing PawnIO from pawnio.eu is all that is needed. To update the modules later, copy newer ones from the PawnIO.Modules releases into that folder; its README explains how.
- **AMD: TDP above the firmware's boost limit had no effect** on APUs without a readable power table (Van Gogh, Mendocino, Dragon Range, Fire Range). Boost at Default now follows TDP there.

Phawx ON 1.1

New
- **Pins.** Settings have a pin. Tap it, or press Y on the gamepad, to add that setting to the Quick page. Pinned settings appear below the built-in Quick controls and are saved in `phawx.ini`.
- **Hold to reset.** Hold X on the gamepad or R on the keyboard for half a second to set the selected setting back to Default. On a touch screen, press and hold the row for 2 seconds (half a second with a mouse). A bar along the row fills while you hold. This only works on saved settings; on actions and links a long press is a normal tap, and moving your finger cancels it.
- **Plugins page.** The top shows whether PawnIO and PresentMon are installed and running, with their versions, or what is wrong. Each missing one gets a Download link to its official site. Below that, every plugin in the `plugins` folder is listed with an on/off switch and its status.
- **Plugins.** DLLs dropped into `plugins\` next to `PhawxON.exe` can add settings, AutoTDP clock domains, fans and RGB lights. They are off until you turn them on (Phawx ON asks first), changes apply after a restart, and they load only when Phawx ON is installed under Program Files. A plugin that crashes or hangs Phawx ON is turned off on the next start, and the hardware is still restored. The guide is `sdk\PLUGINS.md` in the zip, with the SDK header and an example plugin.
- **RyzenAdj plugin** (included, off by default). Place `libryzenadj.dll` and WinRing0 from RyzenAdj's Windows release in `plugins\ryzenadj\` to control AMD APUs that the built-in backend does not cover. It stays off on APUs Phawx ON already handles itself. **Know the risk before you turn it on:** while it runs, any program on this PC can use the WinRing0 driver to take full control of it. Its opt-in *Read power table* setting also installs the InpOut driver, which has the same problem and stays installed after Phawx ON exits until you remove it (`sc delete inpoutx64`, restart, delete `C:\Windows\System32\drivers\inpoutx64.sys`). Without that setting the limits it sets are not restored on exit. Details in `sdk\PLUGINS.md`.

Changed
- Per-game profiles are now off by default. "Save profile for current game" (Settings) turns them on. If your 1.0 config already has game profiles, they stay on.
- Y on the gamepad now pins and unpins settings. AutoTDP is still on the Quick page switch and in the tray menu.
- Links open in your normal (non-administrator) browser. If that is not possible, the link is copied to the clipboard.
- Security: Phawx ON no longer loads DLLs from `PATH` or the current directory, and no longer trusts `%ProgramFiles%` (which a user can redirect) when it looks for PawnIO, PresentMon or NVIDIA's libraries.
- PhawxON.exe no longer stores about 100 KB of zero-filled data. With the PawnIO modules built in (1.1.1) it is about 310 KB.

Fixed
- The crash handler now runs. In 1.0 it never did, so a crash could leave TDP and clock limits in place until reboot. After a crash they are now restored, also when the crash is in a plugin.

Install: extract the zip to `C:\Program Files\`, so the app is in `C:\Program Files\PhawxON\`. Requirements: [PawnIO](https://pawnio.eu) for hardware control (its modules come with Phawx ON), and [Intel PresentMon](https://game.intel.com/story/intel-presentmon/) for AutoTDP. See the README for details.

Not yet tested on real hardware. Please report issues.
