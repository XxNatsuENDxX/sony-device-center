# Sony Audio Device Compatibility & Hardware Validation Matrix

This document tracks hardware-level verification and protocol capability support across Sony headphones and earbuds for the Sony Device Center SDK and desktop applications.

> **Validation Policy**: Devices must never be marked as *Verified* based solely on protocol similarity. Real-world testing with physical hardware and specific firmware versions is required.

## Support Status Legend

- **Verified**: Tested and confirmed working with physical hardware on the noted firmware version.
- **Partially Verified**: Core controls confirmed working; specific secondary features pending verification.
- **Expected**: Mapped in `DeviceProfileRegistry` according to reverse-engineered protocol generation, awaiting physical device validation.
- **Known Broken**: Reported failing on hardware in tracked issues.

---

## Hardware Validation Matrix

| Device | Protocol | Connection | Battery | ANC / Ambient | EQ | DSEE | Extra Features Verified | Tested Firmware | Tester |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :--- | :---: | :--- |
| **WH-1000XM3** | V1 | RFCOMM | Verified | Verified | N/A (V1) | N/A (V1) | Codec (`SBC`/`AAC`/`LDAC`/`aptX`) | 4.5.2 | Community |
| **WH-1000XM4** | V1 | RFCOMM | Verified | Verified | Verified (5-band + Clear Bass) | Not implemented (V1) | Firmware, codec (`AAC`), Speak-to-Chat (`0x05`, ~30s timeout) | 3.0.1 | Community (Windows) |
| **WH-1000XM5** | V2 | RFCOMM | Verified | Verified | Verified (5-band + Clear Bass) | Verified | Firmware, codec (`SBC`/`AAC`/`LDAC`), Speak-to-Chat, Auto Power-Off | 2.3.1 | Core Dev |
| **WH-1000XM6** | V2 | RFCOMM | Intermittent | Readback unresolved | Verified (10-band `0-12`, no Clear Bass) | Expected | Issue [#11](../../issues/11), PR [#44](../../pull/44) | 3.1.5 | Community |
| **WF-1000XM6** | V2 | RFCOMM | Verified | Verified | Verified | Verified | Reported by community | Community | Community |
| **ULT WEAR (`WH-ULT900N`)** | V2 | RFCOMM + WinUSB BTstack | Verified | Verified | Verified (5-band + Clear Bass) | Verified | `ULT 1 / ULT 2 / Off` (`0x56`/`0x58` type `0x03`), `LDAC` (`HQ 990`) / `AAC` / `SBC`, Connection Priority, AVRCP touch controls, two-way volume sync, model/color detection | Tested (Windows 11) | Fork validation (`v0.2.0-rc1`) |
| **MDR-1000X** | V1 | RFCOMM | Broken | Broken | N/A | N/A | Shows disconnected on hardware ([#12](../../issues/12)) | - | Community |

---

## Profiled Devices (41 Registered Profiles Total)

All 41 models in `libs/sony-protocol/src/DeviceProfileRegistry.cpp` below are mapped to modular `DeviceCapabilities` flags (`anc`, `ambient`, `focusOnVoice`, `equalizer`, `clearBass`, `tenBandEqualizer`, `ultMode`, `extraBass`, `dedicatedEbb`, `dsee`, `battery`, `dualBattery`, `codecInfo`, `firmwareInfo`, `ldac`, `speakToChat`, `adaptiveVolume`, `autoPowerOff`, `wearSensor`, `multipoint`, `connectionPriority`) and covered by automated unit/controller tests. Physical hardware reports remain welcome.

### Protocol V2 Models (Expected, Awaiting Physical Hardware Reports)

| Device | Form Factor | LDAC | ANC / Ambient | EQ / Bass | Additional Capabilities |
| :--- | :--- | :---: | :---: | :--- | :--- |
| **WF-1000XM5** | TWS (`dualBattery`) | Yes | ANC + Ambient + Voice | 5-band + Clear Bass | DSEE, Speak-to-Chat, Adaptive Vol, Auto Power-Off, Wear Sensor, Multipoint, Connection Priority |
| **WF-1000XM4** | TWS (`dualBattery`) | Yes | ANC (`0x15`) + Ambient + Voice | 5-band + Clear Bass | DSEE, Speak-to-Chat, Auto Power-Off, Wear Sensor, Multipoint, Connection Priority |
| **LinkBuds S (`WF-LS900N`)** | TWS (`dualBattery`) | Yes | ANC + Ambient + Voice | 5-band + Clear Bass | DSEE, Speak-to-Chat, Auto Power-Off, Wear Sensor, Multipoint, Connection Priority |
| **LinkBuds Fit (`WF-LS910N`)** | TWS (`dualBattery`) | Yes | ANC + Ambient + Voice | 5-band + Clear Bass | DSEE, Speak-to-Chat, Adaptive Vol, Auto Power-Off, Wear Sensor, Multipoint, Connection Priority |
| **LinkBuds (`WF-L900`)** | TWS (`dualBattery`) | No | None | 5-band + Clear Bass | DSEE, Speak-to-Chat, Adaptive Vol, Auto Power-Off, Wear Sensor, Multipoint, Connection Priority |
| **LinkBuds Open (`WF-L910`)** | TWS (`dualBattery`) | No | None | 5-band + Clear Bass | DSEE, Speak-to-Chat, Adaptive Vol, Auto Power-Off, Wear Sensor, Multipoint, Connection Priority |
| **WH-CH720N** | Over-ear | No | ANC + Ambient + Voice | 5-band + Clear Bass | DSEE, Auto Power-Off, Multipoint, Connection Priority |
| **WH-CH520** | On-ear | No | None | 5-band + Clear Bass | DSEE, Auto Power-Off, Multipoint, Connection Priority |
| **WH-XB910N** | Over-ear | Yes | ANC + Ambient + Voice | 5-band + Clear Bass + EXTRA BASS | DSEE, Auto Power-Off, Multipoint, Connection Priority |
| **WF-C700N** | TWS (`dualBattery`) | No | ANC + Ambient + Voice | 5-band + Clear Bass | DSEE, Adaptive Vol, Auto Power-Off, Multipoint, Connection Priority |
| **WF-C710N** | TWS (`dualBattery`) | No | ANC + Ambient + Voice | 5-band + Clear Bass | DSEE, Adaptive Vol, Auto Power-Off, Wear Sensor, Multipoint, Connection Priority |
| **WF-C500** | TWS (`dualBattery`) | No | None | 5-band + Clear Bass | DSEE, Auto Power-Off, Connection Priority |
| **WF-C510** | TWS (`dualBattery`) | No | Ambient + Voice (No ANC) | 5-band + Clear Bass | DSEE, Auto Power-Off, Multipoint, Connection Priority |
| **INZONE Buds (`WF-G700N`)** | TWS (`dualBattery`) | No | ANC + Ambient + Voice | 5-band + Clear Bass | Auto Power-Off, Wear Sensor |
| **Float Run (`WI-OE610`)** | Sport open-ear | No | None | 5-band + Clear Bass | DSEE, Auto Power-Off |

### Protocol V1 Models (Expected, Awaiting Physical Hardware Reports)

| Device | Form Factor | LDAC | ANC / Ambient | EQ / Bass | Notes |
| :--- | :--- | :---: | :---: | :--- | :--- |
| **WH-1000XM2** | Over-ear | Yes | ANC + Ambient + Voice | 5-band + Clear Bass | V1 legacy opcodes |
| **WF-1000X** | TWS (`dualBattery`) | No | ANC + Ambient + Voice | None | Battery, codec, firmware |
| **WF-1000XM3** | TWS (`dualBattery`) | No | ANC + Ambient + Voice | 5-band + Clear Bass | Wear Sensor, battery, codec, firmware |
| **WI-1000X / WI-1000XM2** | Neckband | Yes | ANC + Ambient + Voice | 5-band + Clear Bass | Battery, codec, firmware |
| **WH-H900N / WH-H910N** | Over-ear | Yes | ANC + Ambient + Voice | 5-band + Clear Bass | Battery, codec, firmware |
| **WH-H800** | On-ear | Yes | None | 5-band + Clear Bass | Battery, codec, firmware |
| **WH-CH700N** | Over-ear | No | ANC + Ambient + Voice | 5-band + Clear Bass | Battery, codec, firmware |
| **WH-CH710N** | Over-ear | No | ANC + Ambient + Voice | None | Battery, codec, firmware |
| **WH-CH510** | On-ear | No | None | None | Battery, codec, firmware |
| **WI-C600N** | Neckband | No | ANC + Ambient + Voice | 5-band + Clear Bass | Battery, codec, firmware |
| **WF-SP800N / WF-SP700N** | Sport TWS (`dualBattery`) | No | ANC + Ambient + Voice | 5-band + Clear Bass | `WF-SP800N` adds EXTRA BASS + Wear Sensor |
| **WH-XB900N** | Over-ear | Yes | ANC + Ambient + Voice | 5-band + Clear Bass + EXTRA BASS | Battery, codec, firmware |
| **WH-XB700 / WF-XB700** | On-ear / TWS | No | None | `WH-XB700`: 5-band EQ; both: EXTRA BASS | Battery, codec, firmware |
| **MDR-XB950N1 / MDR-XB950B1** | Over-ear | No | ANC only (No Ambient) | Dedicated `EBB` (`0x56`/`0x58` type `0x02`) | Battery only (no preset EQ) |
| **MDR-XB950BT** | Over-ear | No | None | EXTRA BASS | Battery |

---

## Protocol Differences Summary

### Protocol V1 (Legacy Models)
- Fixed command lengths without variable payloads.
- Battery query `0x10 <type>` (`0x11` reply): `0x00` single, `0x01` dual L/R, `0x02` case. Values `> 100` (such as `0xFF`) are treated as unavailable (`null`).
- Noise control / ambient via `0x66` / `0x67` / `0x68` with inquired type `0x02`.
- 5-band equalizer with Clear Bass via `0x56` / `0x57` / `0x58` with inquired type `0x01`; dedicated Extra Bass Boost (`MDR-XB950N1`) uses type `0x02`.
- Model name `0x04 0x01`, firmware `0x04 0x02`, device series & physical color `0x04 0x03`, codec `0x18 0x00`.
- **Opcode `0x22` is POWER OFF**: must never be sent to a V1 or unknown device.
- Speak-to-Chat (WH-1000XM4) is Smart Talking Mode: GET `0xf6 0x05`, SET enable `0xf8 0x05 0x01 <0|1>`, preceded by config SET `0xfc 0x05 0x00 <sensitivity> <focus> <timeout>`.

### Protocol V2 (Modern Models)
- Variable-length payload frames over alternating-bit Stop-and-Wait ARQ.
- **Opcode `0x22` is BATTERY QUERY** (`0x23` reply): `0x00` single, `0x09` dual L/R, `0x0a` case. All V2 `dualBattery` models query L/R and Case; values `> 100` (`0xFF` when case lid closes) clear to `null`.
- Dynamic ANC and 20-step Ambient sound level control (`0x66` / `0x67` / `0x68`, layouts `0x17` Standard, `0x15` WF-1000XM4 with wind byte, `0x19` WH-1000XM6 GET).
- Equalizer layouts (`0x56` / `0x57` / `0x58`): `0x00` 5-band + Clear Bass, `0x03` ULT WEAR (`preset + ultMode + optional bands`), `0x04` WH-1000XM6 10-band (`0-12`, no Clear Bass).
- DSEE (`0xe6` / `0xe8` type `0x01`, active effect `0x12`/`0x13` type `0x03`), Connection Priority (`0xe6` / `0xe8` type `0x00` / `0x02` / `0x05`), Multipoint (`0xd0` / `0xd6` / `0xd8` with fixed-message alert confirmation `0x99` / `0x98`), Speak-to-Chat (`0xf6` / `0xf8`), Auto Power-Off (`0x26` / `0x28`), Wear Sensor (`DataMdrNo2` `0xf3`/`0xf5` + `0xf6`/`0xf8`).
- Model name `0x04 0x01` and hardware series/color `0x04 0x03` (`DeviceModelInfo`).

---

## Hardware Validation Instructions with `sonyctl`

```bash
sonyctl -v devices     # List discovered paired Sony devices
sonyctl -v info        # Profile, firmware, codec, capabilities
sonyctl -v battery     # Main or L/R/Case telemetry
sonyctl anc on         # Noise Cancelling
sonyctl ambient 10     # Ambient level 1-20
sonyctl anc off        # Off
sonyctl eq get         # Current preset and bands
sonyctl dsee on        # Enable DSEE
```
