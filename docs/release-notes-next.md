# Draft for the release after 1.6

Not released. The version number, `RELEASE_NOTES.md` and the release itself are still open.

This version adds the clock, voltage, display and sleep controls that were still missing, and AutoTDP uses the clocks among them. Everything was tried on simulated hardware only, not on real devices yet. Each hardware setting starts at Default, so nothing changes until you set it.

New: AutoTDP
- **Test clocks** (CPU page). Measures where the clocks of your PC stop adding speed and where they stop saving energy, for the CPU, the GPU and the uncore, and keeps AutoTDP between them. It takes direct control of the hardware for about two minutes: do not use the PC until it is done.
- **The GPU on newer AMD handhelds.** Their chips take one fixed clock instead of a limit. Turn on *iGPU clock control* on the GPU page, or let Test clocks check whether yours follows it. AutoTDP then slows the GPU too. The clock lasts until the PC sleeps or restarts.
- **Smaller steps at the target**, so less clock is left over, and on Intel a lower **uncore clock** where it saves power.

New: hardware
- **Undervolting** where the hardware allows it: Intel chips with an open voltage control, AMD Ryzen APUs with Curve Optimizer, Radeon, NVIDIA and Arc cards. Many newer Intel chips lock it. If Windows goes down while an undervolt is in use, Phawx ON leaves all of them off until you turn them on again.
- Turbo limits and uncore clock limits on Intel.
- Display: how lower resolutions fill the screen, integer scaling, Virtual Super Resolution, Vari-Bright and refresh rates of your own on Radeon; scaling and retro scaling on Intel. More Radeon 3D settings.
- Sleep: when the PC hibernates, what may wake it, and hibernating again after it woke in a bag. PCI Express and SSD power saving. One thread per core.
- **Intel extras** plugin, off by default: the second power limit, power priority, race to halt. It needs drivers that any program can misuse, so read the plugin guide first.

New: at hand
- Three **TDP presets**, and ten actions that can get **hotkeys** of your own.
- The TDP and AutoTDP's clock limits as sensors in HWiNFO.

Known limits
- Memory speed is measured and shown. No driver offers a limit for it.
- A wider variable refresh rate range is not offered: it needs edits of the screen's own data in the registry.
