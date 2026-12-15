#include "sony/protocol/DeviceProfileRegistry.h"
#include <algorithm>
#include <cctype>

namespace sony::protocol {

namespace {

std::string toUpper(std::string_view input) {
    std::string result;
    result.reserve(input.size());
    for (char c : input) {
        result.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    return result;
}

const std::vector<DeviceProfile>& getStaticProfiles() {
    static const std::vector<DeviceProfile> profiles = {
        // WH-1000XM3 (V1 protocol, ANC/Ambient, Single battery)
        DeviceProfile{
            .model = SonyModel::WH1000XM3,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = false,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = false,
                .clearBass = false,
                .tenBandEqualizer = false,
                .dsee = false,
                .speakToChat = false,
                .adaptiveVolume = false,
                .autoPowerOff = false,
                .firmwareInfo = false,
                .codecInfo = false,
                .ldac = true,
                .wearSensor = false,
                .multipoint = false
            }
        },
        // WH-1000XM4 (V1 protocol, ANC/Ambient, Single battery, wear sensor, multipoint)
        // Battery, EQ + Clear Bass, firmware and codec readback verified on
        // hardware (firmware 3.0.1) over the legacy V1 opcodes. Speak-to-Chat is
        // Smart Talking Mode (F6 05), not the V2 subtype 0x0c.
        DeviceProfile{
            .model = SonyModel::WH1000XM4,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = false,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .tenBandEqualizer = false,
                .dsee = false,
                .speakToChat = true,
                .adaptiveVolume = false,
                .autoPowerOff = false,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true,
                .wearSensor = true,
                .multipoint = true
            }
        },
        // WH-1000XM5 (V2 protocol, Full capability set)
        DeviceProfile{
            .model = SonyModel::WH1000XM5,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = false,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .tenBandEqualizer = false,
                .dsee = true,
                .speakToChat = true,
                .adaptiveVolume = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true,
                .wearSensor = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // WH-1000XM6 (V2 protocol, 10-band equalizer -- no separate Clear
        // Bass control; see issue #10 and DeviceCapabilities::tenBandEqualizer)
        DeviceProfile{
            .model = SonyModel::WH1000XM6,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = false,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = false,
                .tenBandEqualizer = true,
                .noiseControlLayout = NoiseControlLayout::Wh1000Xm6,
                .dsee = true,
                .speakToChat = true,
                .adaptiveVolume = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true,
                .wearSensor = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // WF-1000XM4 (V2 protocol, TWS dual battery + case, speak to chat, wear sensor)
        DeviceProfile{
            .model = SonyModel::WF1000XM4,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .tenBandEqualizer = false,
                .noiseControlLayout = NoiseControlLayout::Wf1000Xm4,
                .dsee = true,
                .speakToChat = true,
                .adaptiveVolume = false,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true,
                .wearSensor = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // WF-1000XM5 (V2 protocol, TWS dual battery + case, adaptive volume, wear sensor)
        DeviceProfile{
            .model = SonyModel::WF1000XM5,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .tenBandEqualizer = false,
                .dsee = true,
                .speakToChat = true,
                .adaptiveVolume = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true,
                .wearSensor = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // WF-1000XM6 (V2 protocol, TWS flagship)
        DeviceProfile{
            .model = SonyModel::WF1000XM6,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .tenBandEqualizer = false,
                .dsee = true,
                .speakToChat = true,
                .adaptiveVolume = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true,
                .wearSensor = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },

        // WH-CH720N (V2 protocol, over-ear, EQ, DSEE, multipoint)
        DeviceProfile{
            .model = SonyModel::WHCH720N,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = false,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .tenBandEqualizer = false,
                .dsee = true,
                .speakToChat = false,
                .adaptiveVolume = false,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .wearSensor = false,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // ULT WEAR / WH-ULT900N (V2 protocol, over-ear, wear sensor, multipoint)
        DeviceProfile{
            .model = SonyModel::ULTWear,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = false,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .tenBandEqualizer = false,
                .dsee = true,
                .speakToChat = false,
                .adaptiveVolume = false,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true,
                .wearSensor = true,
                .multipoint = true,
                .connectionPriority = true,
                .ultMode = true
            }
        },
        // LinkBuds S / WF-LS900N (V2 protocol, TWS dual battery, speak-to-chat, wear sensor)
        DeviceProfile{
            .model = SonyModel::LinkBudsS,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .tenBandEqualizer = false,
                .dsee = true,
                .speakToChat = true,
                .adaptiveVolume = false,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true,
                .wearSensor = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // WH-XB910N (V2 protocol, EXTRA BASS, EQ + Clear Bass, DSEE, multipoint)
        DeviceProfile{
            .model = SonyModel::WHXB910N,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = false,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .tenBandEqualizer = false,
                .dsee = true,
                .speakToChat = false,
                .adaptiveVolume = false,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true,
                .wearSensor = false,
                .multipoint = true,
                .connectionPriority = true,
                .ultMode = false,
                .extraBass = true,
                .dedicatedEbb = false
            }
        },
        // WH-XB900N (V1 protocol, EXTRA BASS, ANC/Ambient, EQ + Clear Bass)
        DeviceProfile{
            .model = SonyModel::WHXB900N,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = false,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .tenBandEqualizer = false,
                .dsee = false,
                .speakToChat = false,
                .adaptiveVolume = false,
                .autoPowerOff = false,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true,
                .wearSensor = false,
                .multipoint = false,
                .ultMode = false,
                .extraBass = true,
                .dedicatedEbb = false
            }
        },
        // WH-XB700 (V1 protocol, EXTRA BASS, EQ + Clear Bass)
        DeviceProfile{
            .model = SonyModel::WHXB700,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = false,
                .noiseCancelling = false,
                .ambientSound = false,
                .focusOnVoice = false,
                .equalizer = true,
                .clearBass = true,
                .tenBandEqualizer = false,
                .dsee = false,
                .speakToChat = false,
                .adaptiveVolume = false,
                .autoPowerOff = false,
                .firmwareInfo = true,
                .codecInfo = true,
                .wearSensor = false,
                .multipoint = false,
                .ultMode = false,
                .extraBass = true,
                .dedicatedEbb = false
            }
        },
        // MDR-XB950N1 / MDR-XB950B1 (V1 protocol, dedicated EBB 0x56/0x58 type 0x02)
        DeviceProfile{
            .model = SonyModel::MDRXB950N1,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = false,
                .noiseCancelling = true,
                .ambientSound = false,
                .focusOnVoice = false,
                .equalizer = false,
                .clearBass = false,
                .tenBandEqualizer = false,
                .dsee = false,
                .speakToChat = false,
                .adaptiveVolume = false,
                .autoPowerOff = false,
                .firmwareInfo = false,
                .codecInfo = false,
                .wearSensor = false,
                .multipoint = false,
                .ultMode = false,
                .extraBass = true,
                .dedicatedEbb = true
            }
        },
        // WH-CH520 (V2 protocol, on-ear, EQ + Clear Bass, DSEE, multipoint)
        DeviceProfile{
            .model = SonyModel::WHCH520,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .equalizer = true,
                .clearBass = true,
                .dsee = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // WF-C700N (V2 protocol, TWS dual battery + case, ANC/Ambient, EQ + Clear Bass, DSEE, multipoint)
        DeviceProfile{
            .model = SonyModel::WFC700N,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .dsee = true,
                .adaptiveVolume = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // WF-C710N (V2 protocol, TWS dual battery + case, ANC/Ambient, EQ + Clear Bass, DSEE, wear sensor, multipoint)
        DeviceProfile{
            .model = SonyModel::WFC710N,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .dsee = true,
                .adaptiveVolume = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .wearSensor = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // WF-C500 (V2 protocol, TWS dual battery + case, EQ + Clear Bass, DSEE)
        DeviceProfile{
            .model = SonyModel::WFC500,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .equalizer = true,
                .clearBass = true,
                .dsee = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .connectionPriority = true
            }
        },
        // WF-C510 (V2 protocol, TWS dual battery + case, Ambient Sound, EQ + Clear Bass, DSEE, multipoint)
        DeviceProfile{
            .model = SonyModel::WFC510,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .dsee = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // LinkBuds / WF-L900 (V2 protocol, open-ring TWS dual battery + case, EQ, DSEE, Adaptive Volume, Speak-to-Chat)
        DeviceProfile{
            .model = SonyModel::LinkBuds,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .equalizer = true,
                .clearBass = true,
                .dsee = true,
                .speakToChat = true,
                .adaptiveVolume = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .wearSensor = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // LinkBuds Fit / WF-LS910N (V2 protocol, TWS ANC/Ambient, EQ, DSEE, Speak-to-Chat, wear sensor, multipoint)
        DeviceProfile{
            .model = SonyModel::LinkBudsFit,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .dsee = true,
                .speakToChat = true,
                .adaptiveVolume = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true,
                .wearSensor = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // LinkBuds Open / WF-L910 (V2 protocol, open-ring TWS, EQ, DSEE, Speak-to-Chat, Adaptive Volume, wear sensor)
        DeviceProfile{
            .model = SonyModel::LinkBudsOpen,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .equalizer = true,
                .clearBass = true,
                .dsee = true,
                .speakToChat = true,
                .adaptiveVolume = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .wearSensor = true,
                .multipoint = true,
                .connectionPriority = true
            }
        },
        // INZONE Buds / WF-G700N (V2 protocol, TWS dual battery + case, ANC/Ambient, EQ)
        DeviceProfile{
            .model = SonyModel::INZONEBuds,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .wearSensor = true
            }
        },
        // Float Run / WI-OE610 (V2 protocol, off-ear sport, EQ, DSEE)
        DeviceProfile{
            .model = SonyModel::FloatRun,
            .protocol = SonyProtocolVersion::V2,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .equalizer = true,
                .clearBass = true,
                .dsee = true,
                .autoPowerOff = true,
                .firmwareInfo = true,
                .codecInfo = true
            }
        },
        // MDR-1000X (V1 protocol, first-gen 1000X over-ear)
        DeviceProfile{
            .model = SonyModel::MDR1000X,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true
            }
        },
        // WH-1000XM2 (V1 protocol, ANC/Ambient, EQ + Clear Bass)
        DeviceProfile{
            .model = SonyModel::WH1000XM2,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true
            }
        },
        // WF-1000X (V1 protocol, first-gen TWS)
        DeviceProfile{
            .model = SonyModel::WF1000X,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .firmwareInfo = true,
                .codecInfo = true
            }
        },
        // WF-1000XM3 (V1 protocol, TWS dual battery + case, ANC/Ambient, EQ + Clear Bass, wear sensor)
        DeviceProfile{
            .model = SonyModel::WF1000XM3,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .wearSensor = true
            }
        },
        // WI-1000X (V1 protocol, neckband, ANC/Ambient, EQ)
        DeviceProfile{
            .model = SonyModel::WI1000X,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true
            }
        },
        // WI-1000XM2 (V1 protocol, neckband, ANC/Ambient, EQ + Clear Bass)
        DeviceProfile{
            .model = SonyModel::WI1000XM2,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true
            }
        },
        // WH-H900N / h.ear on 2 Wireless NC (V1 protocol, ANC/Ambient, EQ + Clear Bass)
        DeviceProfile{
            .model = SonyModel::WHH900N,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true
            }
        },
        // WH-H910N / h.ear on 3 Wireless NC (V1 protocol, ANC/Ambient, EQ + Clear Bass)
        DeviceProfile{
            .model = SonyModel::WHH910N,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true
            }
        },
        // WH-H800 / h.ear on 2 Mini (V1 protocol, EQ + Clear Bass)
        DeviceProfile{
            .model = SonyModel::WHH800,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .equalizer = true,
                .clearBass = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .ldac = true
            }
        },
        // WH-CH700N (V1 protocol, over-ear ANC/Ambient, EQ + Clear Bass)
        DeviceProfile{
            .model = SonyModel::WHCH700N,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .firmwareInfo = true,
                .codecInfo = true
            }
        },
        // WH-CH710N (V1 protocol, over-ear ANC/Ambient, battery, codec)
        DeviceProfile{
            .model = SonyModel::WHCH710N,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .firmwareInfo = true,
                .codecInfo = true
            }
        },
        // WH-CH510 (V1 protocol, on-ear, battery & codec info)
        DeviceProfile{
            .model = SonyModel::WHCH510,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .firmwareInfo = true,
                .codecInfo = true
            }
        },
        // WI-C600N (V1 protocol, neckband, ANC/Ambient, EQ + Clear Bass)
        DeviceProfile{
            .model = SonyModel::WIC600N,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .firmwareInfo = true,
                .codecInfo = true
            }
        },
        // WF-SP800N (V1 protocol, sport TWS dual battery, ANC/Ambient, EXTRA BASS, EQ + Clear Bass)
        DeviceProfile{
            .model = SonyModel::WFSP800N,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .wearSensor = true,
                .extraBass = true
            }
        },
        // WF-SP700N (V1 protocol, sport TWS dual battery, ANC/Ambient, EQ)
        DeviceProfile{
            .model = SonyModel::WFSP700N,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .noiseCancelling = true,
                .ambientSound = true,
                .focusOnVoice = true,
                .equalizer = true,
                .clearBass = true,
                .firmwareInfo = true,
                .codecInfo = true
            }
        },
        // WF-XB700 (V1 protocol, EXTRA BASS TWS dual battery)
        DeviceProfile{
            .model = SonyModel::WFXB700,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .dualBattery = true,
                .firmwareInfo = true,
                .codecInfo = true,
                .extraBass = true
            }
        },
        // MDR-XB950BT (V1 protocol, classic EXTRA BASS BT)
        DeviceProfile{
            .model = SonyModel::MDRXB950BT,
            .protocol = SonyProtocolVersion::V1,
            .capabilities = DeviceCapabilities{
                .battery = true,
                .extraBass = true
            }
        }
    };
    return profiles;
}

} // namespace

SonyModel DeviceProfileRegistry::identifyModel(std::string_view deviceName) noexcept {
    if (deviceName.empty()) {
        return SonyModel::Unknown;
    }

    std::string upper = toUpper(deviceName);

    // 1000X & INZONE / Float Run specific tokens checked before generic substrings
    if (upper.find("WF-1000XM6") != std::string::npos || upper.find("WF1000XM6") != std::string::npos) {
        return SonyModel::WF1000XM6;
    }
    if (upper.find("WF-1000XM5") != std::string::npos || upper.find("WF1000XM5") != std::string::npos) {
        return SonyModel::WF1000XM5;
    }
    if (upper.find("WF-1000XM4") != std::string::npos || upper.find("WF1000XM4") != std::string::npos) {
        return SonyModel::WF1000XM4;
    }
    if (upper.find("WF-1000XM3") != std::string::npos || upper.find("WF1000XM3") != std::string::npos) {
        return SonyModel::WF1000XM3;
    }
    if (upper.find("WF-1000X") != std::string::npos || upper.find("WF1000X") != std::string::npos) {
        return SonyModel::WF1000X;
    }
    if (upper.find("WI-1000XM2") != std::string::npos || upper.find("WI1000XM2") != std::string::npos) {
        return SonyModel::WI1000XM2;
    }
    if (upper.find("WI-1000X") != std::string::npos || upper.find("WI1000X") != std::string::npos) {
        return SonyModel::WI1000X;
    }
    if (upper.find("WH-1000XM6") != std::string::npos || upper.find("WH1000XM6") != std::string::npos) {
        return SonyModel::WH1000XM6;
    }
    if (upper.find("WH-1000XM5") != std::string::npos || upper.find("WH1000XM5") != std::string::npos) {
        return SonyModel::WH1000XM5;
    }
    if (upper.find("WH-1000XM4") != std::string::npos || upper.find("WH1000XM4") != std::string::npos) {
        return SonyModel::WH1000XM4;
    }
    if (upper.find("WH-1000XM3") != std::string::npos || upper.find("WH1000XM3") != std::string::npos) {
        return SonyModel::WH1000XM3;
    }
    if (upper.find("WH-1000XM2") != std::string::npos || upper.find("WH1000XM2") != std::string::npos) {
        return SonyModel::WH1000XM2;
    }
    if (upper.find("MDR-1000X") != std::string::npos || upper.find("MDR1000X") != std::string::npos) {
        return SonyModel::MDR1000X;
    }

    // LinkBuds family (check specific Fit/Open/S suffixes before base LinkBuds)
    if (upper.find("LINKBUDS FIT") != std::string::npos || upper.find("WF-LS910N") != std::string::npos || upper.find("LS910N") != std::string::npos) {
        return SonyModel::LinkBudsFit;
    }
    if (upper.find("LINKBUDS S") != std::string::npos || upper.find("WF-LS900N") != std::string::npos || upper.find("LS900N") != std::string::npos) {
        return SonyModel::LinkBudsS;
    }
    if (upper.find("LINKBUDS OPEN") != std::string::npos || upper.find("WF-L910") != std::string::npos || upper.find("L910") != std::string::npos) {
        return SonyModel::LinkBudsOpen;
    }
    if (upper.find("LINKBUDS") != std::string::npos || upper.find("WF-L900") != std::string::npos || upper.find("L900") != std::string::npos) {
        return SonyModel::LinkBuds;
    }

    // ULT WEAR / Gaming / Sport
    if (upper.find("ULT WEAR") != std::string::npos || upper.find("WH-ULT900N") != std::string::npos || upper.find("ULT900N") != std::string::npos) {
        return SonyModel::ULTWear;
    }
    if (upper.find("INZONE BUDS") != std::string::npos || upper.find("WF-G700N") != std::string::npos || upper.find("G700N") != std::string::npos) {
        return SonyModel::INZONEBuds;
    }
    if (upper.find("FLOAT RUN") != std::string::npos || upper.find("WI-OE610") != std::string::npos || upper.find("OE610") != std::string::npos) {
        return SonyModel::FloatRun;
    }

    // WH-CH / WF-C / WI-C series
    if (upper.find("WH-CH720N") != std::string::npos || upper.find("CH720N") != std::string::npos) {
        return SonyModel::WHCH720N;
    }
    if (upper.find("WH-CH710N") != std::string::npos || upper.find("CH710N") != std::string::npos) {
        return SonyModel::WHCH710N;
    }
    if (upper.find("WH-CH700N") != std::string::npos || upper.find("CH700N") != std::string::npos) {
        return SonyModel::WHCH700N;
    }
    if (upper.find("WH-CH520") != std::string::npos || upper.find("CH520") != std::string::npos) {
        return SonyModel::WHCH520;
    }
    if (upper.find("WH-CH510") != std::string::npos || upper.find("CH510") != std::string::npos) {
        return SonyModel::WHCH510;
    }
    if (upper.find("WF-C710N") != std::string::npos || upper.find("C710N") != std::string::npos) {
        return SonyModel::WFC710N;
    }
    if (upper.find("WF-C700N") != std::string::npos || upper.find("C700N") != std::string::npos) {
        return SonyModel::WFC700N;
    }
    if (upper.find("WF-C510") != std::string::npos || upper.find("C510") != std::string::npos) {
        return SonyModel::WFC510;
    }
    if (upper.find("WF-C500") != std::string::npos || upper.find("C500") != std::string::npos) {
        return SonyModel::WFC500;
    }
    if (upper.find("WI-C600N") != std::string::npos || upper.find("C600N") != std::string::npos) {
        return SonyModel::WIC600N;
    }

    // h.ear on series
    if (upper.find("WH-H910N") != std::string::npos || upper.find("H910N") != std::string::npos || upper.find("H.EAR ON 3") != std::string::npos) {
        return SonyModel::WHH910N;
    }
    if (upper.find("WH-H900N") != std::string::npos || upper.find("H900N") != std::string::npos || upper.find("H.EAR ON 2") != std::string::npos) {
        return SonyModel::WHH900N;
    }
    if (upper.find("WH-H810") != std::string::npos || upper.find("WH-H800") != std::string::npos || upper.find("H800") != std::string::npos) {
        return SonyModel::WHH800;
    }

    // EXTRA BASS / SP series
    if (upper.find("WF-SP800N") != std::string::npos || upper.find("SP800N") != std::string::npos) {
        return SonyModel::WFSP800N;
    }
    if (upper.find("WF-SP700N") != std::string::npos || upper.find("SP700N") != std::string::npos) {
        return SonyModel::WFSP700N;
    }
    if (upper.find("WF-XB700") != std::string::npos) {
        return SonyModel::WFXB700;
    }
    if (upper.find("WH-XB910N") != std::string::npos || upper.find("XB910N") != std::string::npos) {
        return SonyModel::WHXB910N;
    }
    if (upper.find("WH-XB900N") != std::string::npos || upper.find("XB900N") != std::string::npos) {
        return SonyModel::WHXB900N;
    }
    if (upper.find("WH-XB700") != std::string::npos || upper.find("XB700") != std::string::npos) {
        return SonyModel::WHXB700;
    }
    if (upper.find("MDR-XB950N1") != std::string::npos || upper.find("MDR-XB950B1") != std::string::npos ||
        upper.find("XB950N1") != std::string::npos || upper.find("XB950B1") != std::string::npos) {
        return SonyModel::MDRXB950N1;
    }
    if (upper.find("MDR-XB950BT") != std::string::npos || upper.find("XB950BT") != std::string::npos) {
        return SonyModel::MDRXB950BT;
    }

    return SonyModel::Unknown;
}

std::optional<DeviceProfile> DeviceProfileRegistry::getProfile(SonyModel model) noexcept {
    if (model == SonyModel::Unknown) {
        return std::nullopt;
    }

    const auto& profiles = getStaticProfiles();
    for (const auto& profile : profiles) {
        if (profile.model == model) {
            return profile;
        }
    }
    return std::nullopt;
}

DeviceProfile DeviceProfileRegistry::getProfileForDevice(std::string_view deviceName) noexcept {
    SonyModel model = identifyModel(deviceName);
    auto known = getProfile(model);
    if (known.has_value()) {
        return *known;
    }

    // Fallback profile for unknown devices (probed dynamically)
    return DeviceProfile{
        .model = SonyModel::Unknown,
        .protocol = SonyProtocolVersion::V1,
        .capabilities = DeviceCapabilities{}
    };
}

bool DeviceProfileRegistry::isKnownDevice(SonyModel model) noexcept {
    return model != SonyModel::Unknown;
}

const std::vector<DeviceProfile>& DeviceProfileRegistry::allProfiles() noexcept {
    return getStaticProfiles();
}

} // namespace sony::protocol
