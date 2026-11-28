# 2Ship2Harkinian - PlayStation 3 Port (`SH2HPS300`)

**Ported to PlayStation 3 by [theheroGAC](https://github.com/theheroGAC)**  
Based on **2Ship2Harkinian v5.1.0 ("Beatrice Alfa")** by **HarbourMasters** — a native decompilation port of *The Legend of Zelda: Majora's Mask*.

---

## PS3 Port Features

- **Native 3D Rendering on the RSX GPU (`librsx` / `gcm_sys`)**:
  - Complete native implementation of `Fast::GfxRenderingAPIRSX` and `Fast::GfxWindowBackendPS3`.
  - Precompiled RSX Vertex and Fragment Shaders (`cgcomp -a` + `bin2s`) for the N64 Fast3D combiner in 1-cycle (`f3d1.fp`), 2-cycle (`f3d2.fp`), vertex transformation (`f3d.vp`) and the UI/ImGui pipeline (`ui.vp`, `ui.fp`).
  - Double buffering in RSX memory with hardware synchronization via fence label (`rsxSetWriteBackendLabel`), HD resolution support (`720p` / `1080p`), adjustable TV Overscan correction (`85%` – `100%`), selectable 3D texture filtering (*Three-Point N64*, *Linear HD*, *Nearest Pixel*), offscreen framebuffer and depth effects.
  - Native RSX renderer for **Dear ImGui**, which allows the advanced **BenMenu** enhancement menu of 2Ship2Harkinian to be opened and navigated with a gamepad.
- **Low-Latency 48 kHz Cell Audio**:
  - Dedicated audio subsystem on a high-priority PPU thread (`2ship_audio`) through `cellAudio` (`audioPortOpen`, 8 stereo float blocks).
  - Linear resampler with dynamic drift control from the N64 mixer (`32000 Hz` S16 stereo) to `48000 Hz` float stereo, plus Big-Endian decoding for Ogg Vorbis / WAV / MP3 / FLAC / ADPCM tracks.
- **DualShock 3 / SIXAXIS Controls (`ioPad`) & Rumble**:
  - Support for up to 4 PS3 controllers with calibrated analog sticks, invertible sticks, C-Button shortcuts on the right stick (`R-Stick`) and face/shoulder buttons, plus **N64 Rumble Pak** emulation on the DualShock 3 `small_motor` / `large_motor` motors.
- **Automatic and Manual Saves on the PS3 HDD**:
  - All save files (New Cycle Save, Owl Save and Backup), the 2Ship configuration (`2ship2harkinian.json`) and the PS3 quick settings (`ps3_settings.cfg`) are written and synchronized to `/dev_hdd0/2ship2harkinian/saves/`.
- **Guided Data Import from USB / HDD**:
  - If the `mm.o2r` archive is not yet present at `/dev_hdd0/2ship2harkinian/mm.o2r`, a dedicated RSX graphical interface appears at startup that automatically scans `/dev_usb000..007`, `/dev_hdd0/2ship2harkinian`, `/dev_hdd0/ROMS`, `/dev_hdd0/packages` and copies `mm.o2r` to the HDD with a progress bar.

---

## Installing on PlayStation 3 (CFW / HEN)

1. Install the **`2Ship2Harkinian-PS3.gnpdrm.pkg`** package (or `2Ship2Harkinian-PS3.pkg`) from the XMB **Package Manager -> Install Package Files** menu.
   - The engine archive **`2ship.o2r`** is already bundled inside the `.pkg` (`USRDIR/2ship.o2r`) and is copied automatically to `/dev_hdd0/2ship2harkinian/2ship.o2r` on first launch.
2. Generate the **`mm.o2r`** file on your PC from your own legal copy of the **The Legend of Zelda: Majora's Mask (USA v1.0, NTSC-U, CRC1 `0x5354631C` / SHA-1 `d6133ace5afaa0882cf214cf88daba39e266c078`)** ROM using the official 2Ship2Harkinian extractor.
3. Provide `mm.o2r` to the PS3 in one of the following two ways:
   - **Automatic USB Method (Recommended)**: copy `mm.o2r` to the root of a FAT32 USB drive (`/dev_usb000/mm.o2r` or `/dev_usb000/2ship2harkinian/mm.o2r`), plug it into the PS3, launch **2Ship2Harkinian PS3** and press **SQUARE** on the initial setup screen to import it to `/dev_hdd0/2ship2harkinian/mm.o2r`.
   - **FTP / File Manager Method**: copy `mm.o2r` directly to `/dev_hdd0/2ship2harkinian/mm.o2r` (via FTP, multiMAN or IrisMAN).

---

## DualShock 3 Control Mapping

| PS3 Button | N64 / 2Ship2Harkinian Action |
| :--- | :--- |
| **Cross (X)** | **A** Button |
| **Square** | **B** Button |
| **L2** | **Z** Trigger (Z-Targeting / Shield) |
| **R1** | **R** Shoulder (Shield) |
| **L1** | **L** Shoulder (Map / Levitation) |
| **Start** | **Start** (Pause Menu / Inventory) |
| **Triangle / Circle / R2 / L3** | **C-Left** / **C-Right** / **C-Down** / **C-Up** |
| **Right Analog Stick** | **C-Up / C-Down / C-Left / C-Right** + Free Camera |
| **Left Analog Stick** | N64 Analog Stick (Movement) |
| **D-Pad** | D-Pad (Quick items / Ocarina / Menu Navigation) |
| **SELECT** or **L3 + R3** | Opens the in-game **PS3 Quick Menu** |

---

## PS3 Quick Menu (`SELECT` or `L3 + R3`)

Pressing **SELECT** (or **L3 + R3**) at any time during gameplay opens the native RSX overlay with:
- **Resume Game**
- **Master Audio Volume** (`0%` – `150%`)
- **TV Screen Adjustment (Overscan)** (`85%` – `100%`)
- **RSX 3D Texture Filter** (*Three-Point N64*, *Linear HD*, *Nearest Pixel*)
- **Frame Rate (Interpolation)** (`20 FPS` original N64, `30 FPS`, smooth `60 FPS`)
- **Vertical Sync (VSync)** (`ON` / `OFF`)
- **Swap Analog Sticks** (`NO` / `YES`)
- **Open 2S2H Enhancement Menu (BenMenu)** (navigable with D-Pad, Cross, Circle, L1/R1)
- **Save Game and Settings to HDD Now** (performs an immediate save to `/dev_hdd0/2ship2harkinian/saves/` with vibration feedback)

---

## Building and Creating the PKG Packages

Prerequisites: **ps3dev / PSL1GHT** toolchain in `/mnt/d/ps3dev-sdk` (`ppu-gcc` / `ppu-g++` compiler, `cgcomp`, `sprxlinker`, `make_self_npdrm`, `sfo`, `pkg`, `package_finalize`).

```bash
./build.sh
./package.sh
```

Generated outputs:
- `build/2ship.elf` — 64-bit Big-Endian PPU executable
- `pkgbuild/PS3_GAME/USRDIR/EBOOT.BIN` — signed NPDRM binary
- `dist/2Ship2Harkinian-PS3.pkg` — standard PS3 package
- `dist/2Ship2Harkinian-PS3.gnpdrm.pkg` — finalized package for PS3 CFW / HEN
