<img src="docs/app-icon.png" width="88" align="right" alt="Sony Device Center icon">

# Sony Device Center

An open-source desktop suite and C++20 SDK for Sony headphones and earbuds: Material You UI, native Windows LDAC/AAC/SBC streaming over WinUSB, Noise Control, Equalizer, ULT / EXTRA BASS, DSEE, TWS battery telemetry, and system tray quick controls, without needing a phone.

[![RC1 Release](https://img.shields.io/badge/release-v0.2.0--rc1-informational)](https://github.com/XxNatsuENDxX/sony-device-center/releases/tag/v0.2.0-rc1)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

---

## Overview

Sony keeps most headphone settings and telemetry inside their mobile apps (*Sony Headphones Connect* / *Sound Connect*), and Windows does not ship native LDAC transmission without third-party virtual audio drivers.

**Sony Device Center** talks directly to Sony headphones over Bluetooth RFCOMM using Sony's reverse-engineered binary protocol, and on Windows optionally runs an in-process BTstack + WinUSB + `libldac` host for native LDAC, AAC, and SBC audio streaming. It includes:

- **`sony-device-center`**: A **Qt 6 / QML** desktop app with a Material You palette (synced with the Windows accent color or automatically matched to your headphones' physical finish), WinUI Mica backdrop on Windows 11, an extended titlebar, and a System Tray quick-control popup.
- **`sonyctl`**: A CLI tool for quick terminal control and scripting.
- **`sonyd`**: A lightweight background daemon that manages the Bluetooth link and exposes a local Unix IPC socket on Linux/macOS.
- **`sony-protocol` / `sony-transport` / `sony-core` / `sony-ldac-engine`**: Modular **C++20 libraries** for protocol framing, capability discovery, transport handling, and Windows native LDAC/AAC/SBC streaming.

---

## Screenshots

![Overview](docs/screenshots/overview.png)

| Noise Control | Equalizer | Audio Features |
| :---: | :---: | :---: |
| ![Noise Control](docs/screenshots/noise-control.png) | ![Equalizer](docs/screenshots/equalizer.png) | ![Audio Features](docs/screenshots/audio-features.png) |

| Audio Engine & Codecs | Settings & Material You |
| :---: | :---: |
| ![Audio Engine & Codecs](docs/screenshots/audio-engine.png) | ![Settings & Material You](docs/screenshots/settings.png) |

<sub>Captured live on Windows 11 (`v0.2.0-rc1`).</sub>

---

## Features

- **Capability-Driven Modular UI**: Navigation tabs, status chips, noise mode buttons, equalizer panels, audio feature cards, tray controls, and codec options (`LDAC` vs `AAC/SBC`) automatically appear or hide based on the connected model's hardware profile.
- **Native Windows LDAC / AAC / SBC Audio Engine (Experimental)**: Built-in `BTstack` + AOSP `libldac` + `WASAPI` loopback host over `WinUSB`, switched with a reversible **Enable LDAC** toggle (with bundled offline WinUSB driver staging). Supports `HQ 990`, `SQ 660`, `MQ 330`, `ABR`, sample rates up to `96 kHz`, saved pairing keys, AVRCP touch playback/seek controls, and two-way Windows volume sync. See [Windows Native LDAC Engine](docs/windows-native-ldac-engine.md).
- **Material You & WinUI Mica Backdrop**: Follows the Windows accent color or extracts a matching palette from the headset's firmware-reported finish (`0x04 0x03`). Matches bundled product renders or downloads and cuts out transparent artwork for other models automatically.
- **Noise Control**: Active Noise Cancelling (`ANC`), Ambient Sound (`1-20`), `Focus on Voice` (on supported models), and `Off`, plus a right-click Ambient drawer in the system tray popup.
- **Equalizer, ULT POWER SOUND & EXTRA BASS**: Presets and 5-band custom EQ with Clear Bass, 10-band EQ (`0-12`) on `WH-1000XM6`, circular `ULT 1` / `ULT 2` buttons on `ULT WEAR`, and `EXTRA BASS` (`-10..+10`) quick controls in Overview and the System Tray.
- **TWS Earbud & Charging Case Battery**: Separate Left/Right earbud readings plus charging Case percentage while detected/open, with an Overview toggle between **While open** and **Remember last**.
- **DSEE, Speak-to-Chat, Multipoint & Wear Detection**: Displays active `DSEE` / `DSEE Extreme` / `DSEE HX` badges next to the current codec, Multipoint and Connection Priority switches (with automatic Sony confirmation alerts), Auto Power-Off timers, and Wear Sensor auto-pause for Windows media.
- **Multilingual UI**: Includes translations for English, Spanish, Portuguese (Brazil), German, French, and Japanese.

---

## Download & Install

Grab the latest pre-release from [GitHub Releases](https://github.com/XxNatsuENDxX/sony-device-center/releases/tag/v0.2.0-rc1):

- **Windows Installer (`sony-device-center-0.2.0-rc1-win64.msi`)**: Self-contained 64-bit WiX MSI installer bundling `sony-device-center.exe`, `sonyd.exe`, `sonyctl.exe`, Qt `6.10.3` QML/TLS runtime (`qschannelbackend.dll`), MSVC C++ runtime, and offline WinUSB driver files in `drivers\winusb`.
- **Windows Portable (`sony-device-center-0.2.0-rc1-win64.zip`)**: Extract anywhere and run `bin\sony-device-center.exe`.

> [!NOTE]
> The experimental native LDAC engine only binds to a USB Bluetooth adapter when **Enable LDAC (WinUSB)** is turned on (Windows shows a UAC admin prompt when switching the USB driver between `WinUSB` and standard Windows Bluetooth). Normal Bluetooth controls (`ANC`, `EQ`, `Battery`, etc.) work with the stock Windows driver.

---

## Supported Devices (41 Registered Profiles)

Status below reflects what has been verified on **real hardware** versus what is mapped by protocol profile and tested against mock fixtures in CTest.

### Hardware-Verified & Community-Reported Models

| Device | Protocol | Status | Verified Capabilities & Notes |
| :--- | :---: | :--- | :--- |
| **ULT WEAR (`WH-ULT900N`)** | V2 | Verified (Windows) | Verified on Windows 11 (BTstack WinUSB + native RFCOMM): LDAC (`HQ 990` / `AAC` / `SBC`), ANC/Ambient/Off, 5-band EQ + Clear Bass, ULT 1 / ULT 2, DSEE badge, Connection Priority, AVRCP touch controls, two-way volume sync, automatic model & color detection. |
| **WH-1000XM5** | V2 | Verified | Upstream maintainer's primary device (ANC/Ambient, EQ, DSEE, Multipoint, Speak-to-Chat, Wear Sensor). |
| **WH-1000XM4** | V1 | Verified | Community hardware verified (fw 3.0.1, Windows): battery, NC readback, 5-band EQ + Clear Bass, firmware, codec, Speak-to-Chat toggle (`0x05`). |
| **WH-1000XM3** | V1 | Verified | Upstream maintainer's legacy device. |
| **WF-1000XM6** | V2 | Verified | Community report. |
| **WH-1000XM6** | V2 | Partially working | 10-band EQ (`0-12`) verified on fw 3.1.5 ([#44](https://github.com/marconvcm/sony-device-center/pull/44)); NC readback and intermittent battery still need confirmation ([#11](https://github.com/marconvcm/sony-device-center/issues/11)). |
| **MDR-1000X** | V1 | Known broken | Connects as disconnected and controls do not work ([#12](https://github.com/marconvcm/sony-device-center/issues/12)). |

### Profiled Sony Models (Pending Real-Hardware Verification)

| Generation & Series | Registered Profiles | Profiled Features |
| :--- | :--- | :--- |
| **1000X Series (V2 TWS / Modern)** | `WF-1000XM5`, `WF-1000XM4` | TWS L/R + Case battery, ANC/Ambient, EQ + Clear Bass, LDAC, DSEE, Speak-to-Chat, Wear Sensor, Multipoint |
| **LinkBuds Series (V2 TWS)** | `LinkBuds S`, `LinkBuds Fit`, `LinkBuds`, `LinkBuds Open` | TWS L/R + Case battery, EQ + Clear Bass, DSEE, Speak-to-Chat, Wear Sensor (`S`/`Fit` include ANC/Ambient & LDAC) |
| **CH / C / Sport / Gaming Series (V2)** | `WH-CH720N`, `WH-CH520`, `WF-C700N`, `WF-C710N`, `WF-C500`, `WF-C510`, `INZONE Buds`, `Float Run` | Per-model subsets of Battery / TWS Battery, Ambient (`WF-C510`), ANC+Ambient (`720N`/`C700N`/`C710N`/`INZONE`), EQ, DSEE |
| **EXTRA BASS Series (V2 & V1)** | `WH-XB910N` (V2, LDAC), `WH-XB900N` (V1, LDAC), `WH-XB700` (V1), `WF-XB700` (V1 TWS), `MDR-XB950N1` (V1, `EBB`), `MDR-XB950BT` (V1) | EXTRA BASS level/toggle (`XB` quick controls) plus model-appropriate ANC/Ambient/EQ |
| **Classic 1000X / h.ear / CH / SP (V1)** | `WH-1000XM2`, `WF-1000X`, `WF-1000XM3`, `WI-1000X`, `WI-1000XM2`, `WH-H900N`, `WH-H910N`, `WH-H800`, `WH-CH700N`, `WH-CH710N`, `WH-CH510`, `WI-C600N`, `WF-SP800N`, `WF-SP700N` | Model-appropriate Battery/TWS, ANC/Ambient, EQ, LDAC, and Wear Sensor (`V1` fallback applies to unknown names without probing `0x22`) |

Running another model? Open an issue with your model name, firmware version (`sonyctl -v info`), and which controls work on your hardware.

---

## Building from Source

### Prerequisites

- **Compiler**: C++20 compiler (`MSVC 2022/2026`, `gcc 11+`, or `clang 14+`)
- **Build System**: CMake `3.16+` (`Ninja` or MSBuild / Make)
- **GUI Framework**: Qt `6.10+` (`Core`, `Gui`, `Widgets`, `Network`, `Qml`, `Quick`, `QuickControls2`, plus `Test` when `BUILD_TESTING=ON`)
- **Bluetooth & Audio**:
  - **Windows**: Windows SDK (`ws2_32`, `bthprops`, `dwmapi`, `winusb`, WASAPI), plus `third_party/btstack` & `third_party/libldac` submodules (or pass `-DSONY_ENABLE_NATIVE_LDAC_ENGINE=OFF` for a pure MIT build without BTstack).
  - **Linux**: BlueZ & D-Bus (`libbluetooth-dev`, `libdbus-1-dev`)
  - **macOS**: `IOBluetooth` & `Foundation` frameworks

### Windows (MSVC + Qt 6 + WiX Installer)

```powershell
git submodule update --init --recursive

cmake -S . -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="C:\Qt\6.10.3\msvc2022_64" `
  -DBUILD_TESTING=ON -DSONY_REQUIRE_QT=ON

cmake --build build --parallel 2
cmake --install build --prefix build/install

# Run automated CTest suite (170 active tests on Windows; Unix IPC test is skipped)
$env:PATH = "C:\Qt\6.10.3\msvc2022_64\bin;$env:PATH"
$env:QT_QPA_PLATFORM = "offscreen"
ctest --test-dir build --parallel 4 --output-on-failure --no-tests=error

# Optional: build Windows MSI + portable ZIP (requires WiX Toolset 3.14 on PATH)
cd build
cpack -C Release -G "WIX;ZIP"
```

### Linux (Ubuntu, Debian, Fedora, Arch)

```bash
# Ubuntu / Debian dependencies:
sudo apt update && sudo apt install -y \
  build-essential cmake ninja-build git \
  libbluetooth-dev libdbus-1-dev libglfw3-dev \
  qt6-base-dev qt6-declarative-dev qml6-module-qtquick-controls

git submodule update --init --recursive
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DSONY_REQUIRE_QT=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure --no-tests=error
```

See [packaging/README.md](packaging/README.md) and [tests/container/README.md](tests/container/README.md) for Docker/Podman test containers, macOS DMG builds (`dmgbuild`), AppImage, DEB/RPM, and Flatpak instructions.

---

## CLI & Daemon Usage

### `sonyctl`

```bash
sonyctl status                  # Connection status and model
sonyctl info                    # Device specs, firmware, codec, and capabilities
sonyctl battery                 # Main or L/R/Case TWS battery telemetry
sonyctl devices                 # Discovered paired Sony devices
sonyctl anc on                  # Enable ANC
sonyctl ambient 10              # Set Ambient Sound level (1-20)
sonyctl eq custom 5 0 1 2 1 0   # 5-band custom EQ (+Clear Bass)
sonyctl dsee on                 # Enable DSEE
sonyctl apo 3                   # Auto Power-Off (0=Off, 1=5m, 2=15m, 3=30m, 4=1h, 5=3h)
```

---

## Credits, Acknowledgements & Third-Party Licenses

Full credit goes to all upstream authors, reverse-engineering researchers, and open-source libraries used in this project:

### Upstream & Protocol Reverse-Engineering
- **[marconvcm/sony-device-center](https://github.com/marconvcm/sony-device-center)** (Marcos Vinicius Marcon & contributors, **MIT License**): Cross-platform C++20 / Qt 6 architecture, `sony-core` / `sony-protocol` / `sony-transport`, `sonyd`, `sonyctl`, packaging pipelines, and hardware test suite.
- **[Plutoberth/SonyHeadphonesClient](https://github.com/Plutoberth/SonyHeadphonesClient)** (Nir Harel, Mor Gal, Sem Visscher, jimzrt, guilhermealbm & contributors, **MIT License**): Original open-source reverse-engineering of Sony's V1 Bluetooth RFCOMM protocol, Windows/macOS Bluetooth connectors, and copyright holders listed in [`LICENSE`](LICENSE).
- **[Gadgetbridge](https://codeberg.org/Freeyourgadget/Gadgetbridge)** (Freeyourgadget contributors, **AGPL-3.0**): Protocol documentation and V2 packet specifications referenced for modern Sony audio devices.
- **[SonyBridge](https://github.com/AmitRajput-Dev/SonyBridge)** (Amit Rajput): Early exploration into Sony V2 command layouts.

### Native Windows Audio Engine & System APIs
- **[Android Open Source Project: `libldac`](https://android.googlesource.com/platform/external/libldac)** (Sony Corporation / AOSP, **Apache-2.0 License**, [`third_party/libldac`](third_party/libldac)): Software LDAC audio encoder and Adaptive Bit Rate (`libldacBT_enc` / `libldacBT_abr`). See [`third_party/libldac/NOTICE`](third_party/libldac/NOTICE) regarding LDAC certification (`https://www.sony.net/Products/LDAC/aosp/`) for commercial products.
- **[BlueKitchen `BTstack`](https://github.com/bluekitchen/btstack)** (BlueKitchen GmbH, **Personal / Non-Commercial Open-Source License**, [`third_party/btstack/LICENSE`](third_party/btstack/LICENSE)): Classic Bluetooth host stack (`HCI WinUSB`, `L2CAP`, `SDP`, `AVDTP / A2DP`, `AVRCP`, `RFCOMM`). Commercial redistribution requires a separate commercial license from BlueKitchen GmbH; pass `-DSONY_ENABLE_NATIVE_LDAC_ENGINE=OFF` to build without BTstack.
- **Microsoft Windows APIs**: `WinUSB` inbox USB driver (`winusb.inf` staged offline for reversible non-commercial LDAC binding), **WASAPI** loopback audio capture, **Windows Media Foundation** AAC encoder, **WinRT (`Windows.Media.Control` / `Radio`)**, **SetupAPI / CfgMgr32 / PnPUtil**, and **DWM (`dwmapi`)** for Windows 11 Mica backdrops and immersive dark mode.

### Libraries, Frameworks & Test Tooling
- **[Qt 6](https://www.qt.io/)** (Qt Group, **LGPLv3 / GPLv3 / Commercial**): `Qt6Core`, `Qt6Gui`, `Qt6Widgets`, `Qt6Network`, `Qt6Qml`, `Qt6Quick`, `Qt6QuickControls2`, `Qt6QuickEffects`, `Qt6QuickShapes`, and `Qt6Test`.
- **[nlohmann/json](https://github.com/nlohmann/json)** v3.12.0 (Niels Lohmann, **MIT License**, [`third_party/nlohmann`](third_party/nlohmann)): Header-only JSON serializer backing the IPC protocol.
- **[Dear ImGui](https://github.com/ocornut/imgui)** (Omar Cornut, **MIT License**, [`Client/imgui`](Client/imgui)): UI toolkit for the legacy desktop client.
- **[Catch2](https://github.com/catchorg/Catch2)** v3.8.1 (**BSL-1.0 License**): C++20 unit, protocol, transport, and safety test framework.
- **Platform Bluetooth Stacks**: **BlueZ** & **D-Bus** (Linux) and Apple **IOBluetooth** / **Foundation** frameworks (macOS).

### Build, Packaging & CI Tooling
- **[CMake / CPack / CTest](https://cmake.org/)** (**BSD-3-Clause**), **Ninja** (**Apache-2.0**), **WiX Toolset v3.14.1** (**MS-RL**, Windows `.msi` packaging), **[dmgbuild](https://dmgbuild.readthedocs.io/)** (**MIT**, macOS `.dmg` packaging), **[install-qt-action](https://github.com/jurplel/install-qt-action)** & **`aqtinstall`** (**MIT**).

### Design, Artwork & Trademarks
- **UI & Typography**: Inspired by **Google Material You (Material Design 3)** and **Microsoft Fluent / WinUI 3** surfaces, with custom geometric vector icons and circular badges rendered via Qt Quick Shapes.
- **Device Artwork**: Bundled product PNG renders come from upstream `marconvcm/sony-device-center` (`Client/resources/devices/`) alongside open-access thumbnail retrieval via Bing Image search for models without local assets, processed locally for background removal and dynamic accent extraction.

---

## Disclaimer & License

Sony Device Center is an **independent, unofficial open-source project**, free for personal study and use. It is **not affiliated with, endorsed by, sponsored by, or connected to Sony Corporation**. "Sony", "WH-1000XM", "WF-1000XM", "ULT WEAR", "LinkBuds", "EXTRA BASS", "DSEE", and "LDAC" are registered trademarks of Sony Group Corporation or their respective owners.

Original application, protocol, core, and UI code is distributed under the [MIT License](LICENSE). Bundled third-party submodules carry their respective licenses (`BTstack` personal/non-commercial license, `libldac` Apache-2.0).
