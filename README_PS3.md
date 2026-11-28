# 2Ship2Harkinian - PlayStation 3 Port (`SH2HPS300`)

**Ported to PlayStation 3 by [theheroGAC](https://github.com/theheroGAC)**  
Basato su **2Ship2Harkinian v5.1.0 ("Beatrice Alfa")** di **HarbourMasters** — porting nativo decompilato di *The Legend of Zelda: Majora's Mask*.

---

## Caratteristiche del Port PS3

- **Rendering 3D Nativo su GPU RSX (`librsx` / `gcm_sys`)**:
  - Implementazione nativa completa di `Fast::GfxRenderingAPIRSX` e `Fast::GfxWindowBackendPS3`.
  - Vertex e Fragment Shader RSX precompilati (`cgcomp -a` + `bin2s`) per il combiner Fast3D N64 a 1 ciclo (`f3d1.fp`), 2 cicli (`f3d2.fp`), trasformazione vertici (`f3d.vp`) e pipeline UI/ImGui (`ui.vp`, `ui.fp`).
  - Double-buffering in memoria RSX con sincronizzazione hardware via fence label (`rsxSetWriteBackendLabel`), supporto risoluzioni HD (`720p` / `1080p`), correzione Overscan TV regolabile (`85%` – `100%`), filtri texture 3D selezionabili (*Three-Point N64*, *Lineare HD*, *Nearest Pixel*), framebuffer offscreen ed effetti profondità.
  - Renderer nativo RSX per **Dear ImGui** che permette l'apertura e la navigazione tramite gamepad anche del menu avanzato di potenziamenti **BenMenu** di 2Ship2Harkinian.
- **Audio Cell 48 kHz a Bassa Latenza**:
  - Sottosistema audio dedicato su thread PPU ad alta priorità (`2ship_audio`) tramite `cellAudio` (`audioPortOpen`, 8 blocchi stereo float).
  - Resampler lineare con controllo dinamico del drift dal mixer N64 (`32000 Hz` S16 stereo) a `48000 Hz` float stereo e decodifica Big-Endian per tracce Ogg Vorbis / WAV / MP3 / FLAC / ADPCM.
- **Controlli DualShock 3 / SIXAXIS (`ioPad`) & Vibrazione**:
  - Supporto fino a 4 controller PS3 con stick analogici calibrati, levette invertibili, scorciatoie C-Buttons su levetta destra (`R-Stick`) e pulsanti frontali/dorsali, più emulazione **N64 Rumble Pak** sui motori `small_motor` / `large_motor` del DualShock 3.
- **Salvataggi Automatici e Manuali su HDD PS3**:
  - Tutte le partite (New Cycle Save, Owl Save e Backup), la configurazione di 2Ship (`2ship2harkinian.json`) e le impostazioni rapide PS3 (`ps3_settings.cfg`) vengono salvate e sincronizzate su `/dev_hdd0/2ship2harkinian/saves/`.
- **Importazione Guidata dei Dati da USB / HDD**:
  - Se l'archivio `mm.o2r` non è ancora presente su `/dev_hdd0/2ship2harkinian/mm.o2r`, all'avvio compare un'interfaccia grafica RSX dedicata che scansiona automaticamente `/dev_usb000..007`, `/dev_hdd0/2ship2harkinian`, `/dev_hdd0/ROMS`, `/dev_hdd0/packages` e copia `mm.o2r` su HDD con barra di avanzamento.

---

## Installazione su PlayStation 3 (CFW / HEN)

1. Installa il pacchetto **`2Ship2Harkinian-PS3.gnpdrm.pkg`** (o `2Ship2Harkinian-PS3.pkg`) dal menu **Package Manager -> Install Package Files** della XMB.
   - L'archivio engine **`2ship.o2r`** è già incluso dentro il `.pkg` (`USRDIR/2ship.o2r`) e viene copiato automaticamente in `/dev_hdd0/2ship2harkinian/2ship.o2r` al primo avvio.
2. Genera il file **`mm.o2r`** sul PC a partire dalla tua copia legale della ROM **The Legend of Zelda: Majora's Mask (USA v1.0, NTSC-U, CRC1 `0x5354631C` / SHA-1 `d6133ace5afaa0882cf214cf88daba39e266c078`)** usando l'estrattore ufficiale di 2Ship2Harkinian.
3. Fornisci `mm.o2r` alla PS3 in uno dei due modi seguenti:
   - **Metodo USB Automatico (Consigliato)**: copia `mm.o2r` nella root di una chiavetta USB FAT32 (`/dev_usb000/mm.o2r` o `/dev_usb000/2ship2harkinian/mm.o2r`), inseriscila nella PS3, avvia **2Ship2Harkinian PS3** e premi **QUADRATO** nella schermata di configurazione iniziale per importarlo su `/dev_hdd0/2ship2harkinian/mm.o2r`.
   - **Metodo FTP / File Manager**: copia direttamente `mm.o2r` in `/dev_hdd0/2ship2harkinian/mm.o2r` (via FTP, multiMAN o IrisMAN).

---

## Mappatura Controlli DualShock 3

| Pulsante PS3 | Azione N64 / 2Ship2Harkinian |
| :--- | :--- |
| **Croce (X)** | Pulsante **A** |
| **Quadrato** | Pulsante **B** |
| **L2** | Grilletto **Z** (Z-Targeting / Scudo) |
| **R1** | Dorsale **R** (Scudo) |
| **L1** | Dorsale **L** (Mappa / Levitazione) |
| **Start** | **Start** (Menu Pausa / Inventario) |
| **Triangolo / Cerchio / R2 / L3** | **C-Left** / **C-Right** / **C-Down** / **C-Up** |
| **Levetta Analogica Destra** | **C-Up / C-Down / C-Left / C-Right** + Camera Libera |
| **Levetta Analogica Sinistra** | Analog Stick N64 (Movimento) |
| **D-Pad** | D-Pad (Oggetti rapidi / Ocarina / Navigazione Menu) |
| **SELECT** oppure **L3 + R3** | Apre il **Menu Rapido PS3** in-game |

---

## Menu Rapido PS3 (`SELECT` o `L3 + R3`)

Premendo **SELECT** (o **L3 + R3**) in qualsiasi momento durante il gioco si apre l'overlay nativo RSX con:
- **Riprendi Partita**
- **Volume Audio Master** (`0%` – `150%`)
- **Adattamento Schermo TV (Overscan)** (`85%` – `100%`)
- **Filtro Texture 3D RSX** (*Three-Point N64*, *Lineare HD*, *Nearest Pixel*)
- **Frame Rate (Interpolazione)** (`20 FPS` originale N64, `30 FPS`, `60 FPS` fluido)
- **Sincronia Verticale (VSync)** (`ON` / `OFF`)
- **Scambia Levette Analogiche** (`NO` / `SI`)
- **Apri Menu Potenziamenti 2S2H (BenMenu)** (navigabile con D-Pad, Croce, Cerchio, L1/R1)
- **Salva Partita e Impostazioni su HDD Ora** (esegue il salvataggio immediato su `/dev_hdd0/2ship2harkinian/saves/` con feedback di vibrazione)

---

## Compilazione e Creazione dei Pacchetti PKG

Prerequisiti: toolchain **ps3dev / PSL1GHT** in `/mnt/d/ps3dev-sdk` (compilatore `ppu-gcc` / `ppu-g++`, `cgcomp`, `sprxlinker`, `make_self_npdrm`, `sfo`, `pkg`, `package_finalize`).

```bash
./build.sh
./package.sh
```

Output generati:
- `build/2ship.elf` — eseguibile PPU 64-bit Big-Endian
- `pkgbuild/PS3_GAME/USRDIR/EBOOT.BIN` — binario NPDRM firmato
- `dist/2Ship2Harkinian-PS3.pkg` — pacchetto standard PS3
- `dist/2Ship2Harkinian-PS3.gnpdrm.pkg` — pacchetto finalizzato per PS3 CFW / HEN
