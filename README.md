# Persona 5 Royal for Android - Optimized Fork

A native ARM64 Android port (NCE + NVN-to-Vulkan) that runs **your own copy** of Persona 5 Royal (Nintendo Switch, version `1.0.0`) directly on `arm64-v8a` phones and tablets.

This repository (`Chakeyy/p5r-android`) is an optimization and usability fork of [Brandon04Gonzalez/p5r-android](https://github.com/Brandon04Gonzalez/p5r-android) (`v0.5.13`), tuned for **ARM Mali**, **Adreno / Turnip**, **Xclipse**, and **PowerVR** GPUs and benchmarked on Helio G99 / Mali-G57 MC2 hardware.

`Target: Persona 5 Royal 1.0.0` | `Arch: arm64-v8a` | `OS: Android 10+ (API 29+)` | `API: Vulkan 1.1+` | `License: GPL-3.0`

> [!IMPORTANT]
> **No game files, assets, shaders, firmware, or console keys are included in this repository or its APKs.**
> The APK contains only the runtime engine and reads from your own legally dumped **Persona 5 Royal `1.0.0`** base game (`.nsp` or `.xci`) and your own `prod.keys`. Dumping guides, games, and keys are not provided here - please do not ask for them.

Persona 5 Royal is (C) ATLUS / (C) SEGA. This is an unofficial fan project, not affiliated with or endorsed by ATLUS, SEGA, or Nintendo.

---

## Improvements Over Upstream `v0.5.13`

### Graphics and Performance
- **Wider GPU compatibility**: Hardware-specific fixes improve stability on **ARM Mali**, **Adreno / Turnip**, **Xclipse**, and **PowerVR** GPUs.
- **Faster graphics on Mali GPUs**: The renderer converts compressed textures to native `ASTC` format. This cuts texture memory use and memory traffic by up to 4x. It also uses fast `FP16` math on 761 audited shaders, batches parallel compute skinning, and skips unused render passes.
- **Lower CPU overhead**: The Vulkan backend uses push descriptors and faster memory caches. An optional second CPU thread replays graphics commands in parallel with the game.
- **Native Crowd Density scaling**: Choose `OFF`, `25%`, `50%`, or `100%` background pedestrians in busy cities like Shibuya directly in the launcher with no external mod required.
- **One compact shader file**: An internal shader optimizer shrinks compiled shaders by about 30%. The app packs all ~29,500 shader files into one `shaders.pak` file to speed up area loads.
- **Flexible resolution and scaling**: You can scale 3D graphics from `360p` to `1080p` while the HUD stays sharp at `720p` or `1080p`. Optional adaptive scaling lowers 3D resolution in heavy scenes to keep a steady frame rate. You can also turn on `CAS` sharpening, `FSR`, `FXAA`, and color profiles.
- **True Hor+ ultrawide support**: The renderer widens the 3D camera view for wide screens. It keeps menus in a `16:9` frame and stretches screen fades to fill the display.
- **Visual bug fixes**: This fork fixes Pause and Stats menu layering, backstreet flickering, scrambled text glyphs, and `1080p` HUD clipping.

### Memory, Heat, Loading, and Audio
- **Lower memory use**: The app sets a memory limit from your device RAM and clears unused textures automatically. This helps 6 GB and 8 GB phones avoid crashes.
- **Cooler device operation**: The app compiles background shaders on efficiency CPU cores. Thermal checks run in the background so the phone stays cooler and throttles less.
- **Faster loading and resilient audio**: A block cache and hardware `SHA` checks speed up game reads. A lock-free AAudio path stops crackles during heavy loads and automatically recovers audio when plugging or unplugging wired, USB-C, or Bluetooth headsets.

### Launcher, Achievements, and Controls
- **Redesigned Android launcher**: The landscape launcher has five tabs (`PLAY`, `DISPLAY`, `PERFORMANCE`, `CONTROLS`, `FILES`). It supports full gamepad navigation and custom wallpapers.
- **Built-in Achievements & Thieves Den**: Tracks all 53 trophies and 44 Thieves Den awards natively from your game dump and saves, with in-game slanted unlock popups, 48 kHz unlock chimes, a spoiler shield, search/sorting, and full controller navigation.
- **Improved touch controls**: The touch overlay supports multi-touch, a floating right camera stick, smooth stick filtering, and optional vibration. A visual editor lets you move, resize, and snap buttons.
- **Built-in tools**: You can back up or restore saves, pack loose shaders into `shaders.pak`, and clear the shader cache. You can also show a performance overlay and export crash logs in one tap.

---

## Requirements

| Requirement | Minimum | Recommended |
|---|---|---|
| **OS / ABI** | Android 10 (API 29), `arm64-v8a` | Android 12+, `arm64-v8a` |
| **GPU / API** | Vulkan 1.1 | Vulkan 1.3 (Mali Valhall+, Adreno 6xx/7xx + Turnip, Xclipse) |
| **RAM** | 6 GB | 8 GB+ |
| **Storage** | ~15 GB game dump + ~1 GB shaders/saves | 18+ GB free |
| **Game Dump** | **Persona 5 Royal `1.0.0` base game only** (`.nsp` or `.xci`, not `1.0.2` update) + your `prod.keys` | Supported Title IDs: US `01005CA01580E000`, EU `01004B10157F2000`, JP `0100B880154FC000`, Asia `01006BB00C6F0000` |

> **Side-by-side install note:** This fork uses package ID `io.github.p5rrecomp.opt`, so you can install it alongside upstream while sharing the same `Internal storage/Persona 5 Royal/` saves and mods. However, this fork packs shaders into `spirv/shaders.pak` and removes loose `.spv` files. If you switch back to upstream or another fork that only reads loose `.spv` files, re-run **Prepare the game** once in that app (your saves stay untouched).

---

## Quick Start (No PC Needed)

1. Copy your **Persona 5 Royal `1.0.0`** `.nsp` (or `.xci`) and `prod.keys` to your device (for example, `Download`).
2. Download and install **`p5r-vX.Y.Z.apk`** from [Releases](../../releases) (includes all performance, graphics, stability, and memory upgrades).
   - If you ever need an older compatibility fallback, the archived **`p5r-v0.6.0-legacy.apk`** (`P5R Legacy`, installs side by side and shares saves, mods, and `shaders.pak`) remains available under Release `v0.6.0`.
3. Open **Persona 5 Royal** and allow **All files access** (used for `Internal storage/Persona 5 Royal/`).
4. On the **PLAY** tab:
   - Pick your `.nsp` / `.xci` under **Game File**.
   - Pick your `prod.keys` (and `title.keys` if your dump needs it) under **Keys**. Keys stay in private app storage and never leave the device.
5. Tap **Prepare Game** and keep the app open while it checks the dump and translates shaders (one-time, about 2 minutes).
6. Tap **Play**.

Keep your `.nsp`/`.xci` file where it is - the game reads directly from it on every launch.

### Upgrading From an Earlier Build
- Existing saves (`Internal storage/Persona 5 Royal/user/save`) and mods (`Internal storage/Persona 5 Royal/mods/<ModName>/romfs/...`, see [docs/MODS.md](docs/MODS.md)) carry over automatically.
- If you still have loose `.spv` files from an older build, open **`FILES -> DATA -> Shader Bundle (shaders.pak)`** and tap **PACK** once to optimize and combine them into `shaders.pak`.

> [!WARNING]
> **Shader folder compatibility (`spirv/`):** Running **Prepare Game** or tapping **PACK** converts `Internal storage/Persona 5 Royal/spirv/` into a single `shaders.pak` file and deletes the loose `.spv` files and `results.tsv`. Once packed, the `spirv/` folder is **not usable** by upstream `v0.5.13` or other forks that only read loose `.spv` files. If you want to keep using upstream or another fork side by side, do not tap **PACK**; if you switch back later, re-run **Prepare the game** once in that app (your saves and mods stay untouched).

---

## Tested Baseline

| Hardware Class | Typical Performance (`v1.0.0`) |
|---|---|
| MediaTek Helio G99 / ARM Mali-G57 MC2 (Vulkan 1.3, 8 GB RAM) | Locked 30 FPS in menus, Leblanc, Yongen-Jaya, Shujin, Station Square, and battles; 26-30 FPS at native `720p` in heaviest Shibuya crowd corridors (locked 30 FPS with `25%`/`50%` Crowd Density, `540p`, or Adaptive DRS) |

Faster Mali, Adreno (especially with Turnip), and Xclipse devices have more headroom for native `720p`/`1080p`, shadows, and `60 FPS`.

---

## Reporting Issues

Use the built-in log exporter - no PC or `adb` required:

1. In the launcher, go to **`FILES -> LOGS`** and enable **Debug Logging**.
2. Reproduce the crash or visual bug (with mods disabled).
3. Reopen the launcher and tap **`FILES -> LOGS -> EXPORT LOGS`** to create `Download/p5r-log.txt`.
4. Open a [Bug Report](../../issues/new/choose) and attach `Download/p5r-log.txt` (along with screenshots for visual issues).

Issues opened without `p5r-log.txt` or complete device info will be closed. For setup help, questions, or device tuning chat, use [GitHub Discussions](https://github.com/Chakeyy/p5r-android/discussions). Never attach game files or keys.

---

## Building From Source

<details>
<summary>Expand build prerequisites and commands</summary>

### Prerequisites
- Android SDK (`platforms;android-35`, `build-tools;35.0.0`, `ndk;28.2.13676358`)
- JDK 17+, `cmake`, `ninja`, `zip`, `unzip`
- Vulkan Headers (`v1.4.357` or newer, exported as `VULKAN_SDK`)
- `libspirvharness.so` (built from Ryubing's shader translator via .NET 10 NativeAOT using `games/p5r/tools/build_harness_android.sh`, placed at `private/build/spirv_harness_android/libspirvharness.so`)

### Linux Build (NCE `arm64-v8a`)
```bash
bash android/build_apk.sh --game p5r --nce --release
# Output: private/p5r/apk_nce/p5r.apk
```

### Windows Build (NCE `arm64-v8a`)
```powershell
games\p5r\tools\build_android.cmd -Nce
# Output: private\p5r\apk_nce\p5r.apk (add -Install for adb install)
```

</details>

---

## Credits & License

- **Optimized Fork (`Chakeyy/p5r-android`)**: Copyright (C) 2026 Chakeyy — licensed under **GNU GPLv3** (`GPL-3.0-only`) from `v0.6.1+` onward. See [LICENSE](LICENSE).
- **Upstream P5R Android Port**: [Brandon04Gonzalez/p5r-android](https://github.com/Brandon04Gonzalez/p5r-android) (MIT)
- **Switch Runtime Base**: [SwitchGamesRecomp / Super Mario Bros. Wonder Recomp](https://github.com/BelmanteGu/SuperMarioWonderRecomp) by BelmanteGu (Projeto Belmante) (MIT)
- **Shader Translator**: [Ryujinx / Ryubing](https://github.com/Ryubing/Ryujinx) shader translator (MIT, compiled via .NET NativeAOT)
- **Custom Adreno Driver Loader**: [libadrenotools](https://github.com/bylaws/libadrenotools) by Billy Laws (BSD 2-Clause)
- **Development Transparency**: Like upstream, AI-assisted tooling was used to help draft and refactor code; all device testing, profiling, log analysis, and direction are performed by a human on real Android hardware.

Licensed under the **GNU General Public License v3.0** (`GPL-3.0-only`) - see [LICENSE](LICENSE). Upstream MIT and third-party notices (and MIT terms for releases up through `v0.6.0`) are preserved in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
