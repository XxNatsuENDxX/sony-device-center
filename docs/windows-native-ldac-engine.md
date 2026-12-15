# Built-in C/C++20 Windows Audio Engine (LDAC / AAC / SBC, Experimental)

`Sony Device Center` includes an in-process **pure C/C++20 A2DP audio source and Sony RFCOMM host** (`libs/sony-ldac-engine`) built directly into the application on Windows, alongside standard native Windows Bluetooth compatibility.

## Architecture Overview

1. **Audio Encoders (`third_party/libldac` + Windows Media Foundation)**
   - **LDAC (`LdacEncoder`)**: Compiles AOSP `libldac` (`ldacBT_enc` + `ldacBT_abr`) directly into `ldacBT_static`. Encodes float32 stereo audio (`LDACBT_SMPL_FMT_F32`) at 44.1 / 48 / 88.2 / 96 kHz with HQ (990/909 kbps), SQ (660/606 kbps), MQ (330/303 kbps), or ABR quality control.
   - **AAC (`AacEncoder` / `AacA2dpSpec`)**: Encodes real-time MPEG-2/4 AAC LATM/LOAS frames via Windows Media Foundation for AAC-only headsets or manual codec selection.
   - **SBC**: Built-in BTstack A2DP fallback codec.
   - Live codec switching renegotiates A2DP without leaving the main GUI disconnected; non-LDAC models (based on the `ldac` profile capability) automatically hide LDAC-only options (`HQ/SQ/MQ/ABR` and `88.2/96 kHz`) and offer `Auto (AAC -> SBC)` / `AAC` / `SBC`.
2. **Audio Capture & Resampling (`WasapiLoopbackCapture`, `AudioRingBuffer`, `AudioResampler`)**
   - `WasapiLoopbackCapture` records the selected Windows render endpoint loopback audio on a dedicated MTA Pro Audio thread (`AUDCLNT_STREAMFLAGS_LOOPBACK`) into a lock-free SPSC `AudioRingBuffer`.
   - `AudioResampler` converts Windows' shared-mode sample rate to the negotiated stream rate using 4-tap Hermite interpolation.
3. **Bluetooth Host (`third_party/btstack`, WinUSB + AVRCP + Persistent TLV + Simultaneous RFCOMM)**
   - Compiles Classic-only BTstack (`btstack_classic_winusb`) using `hci_transport_h2_winusb.c` and explicit AVDTP codec configuration (`ENABLE_A2DP_EXPLICIT_CONFIG`, Sony Vendor ID `0x0000012D`, Codec ID `0x00AA` for LDAC plus MPEG-2,4 AAC and SBC SEPs).
   - `PersistentBtstackTlv` stores Bluetooth link keys in `%LOCALAPPDATA%\SonyBridge\SonyDeviceCenter\btstack_tlv.dat` so headsets stay paired across app restarts and reboots.
   - `AvrcpMediaBridge` translates headset capacitive touch controls (Play/Pause/Next/Prev/Fast-Forward/Rewind) into Windows media actions and maintains two-way volume synchronization between the headset and Windows audio endpoint.
   - Registers as an in-process `sony::transport::INativeRfcommProvider` (`NativeRfcommBridge`) so `HybridWindowsDiscovery` and `HybridWindowsTransport` run Sony RFCOMM telemetry and controls alongside A2DP streaming.
4. **Integrated WinUSB Driver Management (`WinUsbAdapterProbe`, `WinUsbDriverInstaller`)**
   - `packaging/windows/stage-winusb-driver.ps1` stages the inbox WinUSB `.inf` package into `drivers\winusb` alongside the installed executable and Windows installer.
   - The sidebar **Enable LDAC** switch triggers an elevated, reversible toggle between `WinUSB` and the stock Windows Bluetooth driver (`pnputil`), with a modal dialog explaining how it works.

## Requirements & Setup on Windows

- **WinUSB Driver**: BTstack talks directly to the Bluetooth USB controller over WinUSB because the stock Windows stack (`bthusb.sys` / `ibtusb.sys`) does not expose raw HCI or non-standard LDAC encoding. Standard Bluetooth control (without the native audio engine) works with no driver switch.
- **Intel 7260 / Warm-Switch Notes (e.g. `VID_8087&PID_07DC`)**: Intel adapters load runtime firmware into RAM. Switching warm from Windows' stock driver preserves operational firmware; after a cold power loss, toggle the stock Windows Bluetooth driver once if needed before switching back to WinUSB.
- **Single-Instance Hardware**: Only one USB host driver can own a Bluetooth USB controller at a time.

## Licensing Notice

While AOSP `libldac` is Apache-2.0 and `Sony Device Center`'s original code is MIT, the upstream [`bluekitchen/btstack`](https://github.com/bluekitchen/btstack) submodule is licensed for **personal, non-commercial use** only (`third_party/btstack/LICENSE`; commercial redistribution requires a license from BlueKitchen GmbH). Pass `-DSONY_ENABLE_NATIVE_LDAC_ENGINE=OFF` at CMake configure time to build without BTstack.
