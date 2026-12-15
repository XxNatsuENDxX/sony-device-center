#include "sony/ldac/LdacEncoder.h"

extern "C" {
#include "ldacBT.h"
#include "ldacBT_abr.h"
}

#include <algorithm>
#include <cstring>

namespace sony::ldac {

namespace {
int qualityToEqmid(LdacQualityMode mode) noexcept {
    switch (mode) {
        case LdacQualityMode::HighQuality: return LDACBT_EQMID_HQ;
        case LdacQualityMode::Standard:    return LDACBT_EQMID_SQ;
        case LdacQualityMode::Mobile:      return LDACBT_EQMID_MQ;
        case LdacQualityMode::Abr:         return LDACBT_EQMID_HQ;
    }
    return LDACBT_EQMID_SQ;
}

int channelBitToLdacCm(uint8_t channelBit) noexcept {
    switch (channelBit) {
        case kLdacChannelMono:   return LDACBT_CHANNEL_MODE_MONO;
        case kLdacChannelDual:   return LDACBT_CHANNEL_MODE_DUAL_CHANNEL;
        case kLdacChannelStereo:
        default:                 return LDACBT_CHANNEL_MODE_STEREO;
    }
}

HANDLE_LDAC_BT asBt(void* h) noexcept {
    return static_cast<HANDLE_LDAC_BT>(h);
}

HANDLE_LDAC_ABR asAbr(void* h) noexcept {
    return static_cast<HANDLE_LDAC_ABR>(h);
}
} // namespace

LdacEncoder::~LdacEncoder() {
    close();
}

bool LdacEncoder::open(uint32_t sampleRateHz,
                       uint8_t channelModeBit,
                       int avdtpMtuBytes,
                       LdacQualityMode qualityMode,
                       std::string* errorOut) {
    close();

    _handle = ldacBT_get_handle();
    if (!_handle) {
        if (errorOut) {
            *errorOut = "ldacBT_get_handle returned null";
        }
        return false;
    }

    const int safeMtu = std::clamp(avdtpMtuBytes, 679, LDACBT_MAX_NBYTES);
    const int initEqmid = qualityToEqmid(qualityMode);
    const int cm = channelBitToLdacCm(channelModeBit);

    const int rc = ldacBT_init_handle_encode(
        asBt(_handle),
        safeMtu,
        initEqmid,
        cm,
        LDACBT_SMPL_FMT_F32,
        static_cast<int>(sampleRateHz));
    if (rc != 0) {
        const int errCode = ldacBT_get_error_code(asBt(_handle));
        if (errorOut) {
            *errorOut = "ldacBT_init_handle_encode failed (err=" + std::to_string(errCode) + ")";
        }
        close();
        return false;
    }

    _sampleRateHz = sampleRateHz;
    _channelModeBit = channelModeBit;
    _mtuBytes = safeMtu;
    _qualityMode = qualityMode;

    if (_qualityMode == LdacQualityMode::Abr) {
        _abrHandle = ldac_ABR_get_handle();
        if (_abrHandle) {
            ldac_ABR_Init(asAbr(_abrHandle), 500u);
            ldac_ABR_set_thresholds(asAbr(_abrHandle), 6u, 4u, 2u);
        }
    }

    return true;
}

void LdacEncoder::close() noexcept {
    if (_abrHandle) {
        ldac_ABR_free_handle(asAbr(_abrHandle));
        _abrHandle = nullptr;
    }
    if (_handle) {
        ldacBT_close_handle(asBt(_handle));
        ldacBT_free_handle(asBt(_handle));
        _handle = nullptr;
    }
}

int LdacEncoder::pcmFramesPerCall() const noexcept {
    return LDACBT_ENC_LSU;
}

int LdacEncoder::pcmFramesPerEncodedFrame() const noexcept {
    return (_sampleRateHz >= 88200u) ? 256 : 128;
}

int LdacEncoder::currentBitrateKbps() const noexcept {
    if (!_handle) {
        return 0;
    }
    const int br = ldacBT_get_bitrate(asBt(_handle));
    return br > 0 ? br : 0;
}

bool LdacEncoder::setQualityMode(LdacQualityMode mode) {
    if (!_handle) {
        _qualityMode = mode;
        return false;
    }
    if (mode == LdacQualityMode::Abr) {
        _qualityMode = mode;
        if (!_abrHandle) {
            _abrHandle = ldac_ABR_get_handle();
            if (_abrHandle) {
                ldac_ABR_Init(asAbr(_abrHandle), 500u);
                ldac_ABR_set_thresholds(asAbr(_abrHandle), 6u, 4u, 2u);
            }
        }
        return ldacBT_set_eqmid(asBt(_handle), LDACBT_EQMID_HQ) == 0;
    }

    if (_abrHandle) {
        ldac_ABR_free_handle(asAbr(_abrHandle));
        _abrHandle = nullptr;
    }
    _qualityMode = mode;
    return ldacBT_set_eqmid(asBt(_handle), qualityToEqmid(mode)) == 0;
}

void LdacEncoder::notifyQueueDepth(uint32_t queuedPackets) {
    if (_handle && _abrHandle && _qualityMode == LdacQualityMode::Abr) {
        ldac_ABR_Proc(asBt(_handle), asAbr(_abrHandle), queuedPackets, 1u);
    }
}

bool LdacEncoder::encode(std::span<const float> interleavedStereoFloat,
                         std::vector<uint8_t>& outEncodedBytes,
                         int& outFrameCount,
                         int& outPcmFramesConsumed,
                         std::string* errorOut) {
    outEncodedBytes.clear();
    outFrameCount = 0;
    outPcmFramesConsumed = 0;

    if (!_handle) {
        if (errorOut) {
            *errorOut = "LDAC encoder handle is not open";
        }
        return false;
    }

    // Prepare 128-frame (or partial flush) float buffer matching libldac's expected stride.
    float pcmBlock[LDACBT_ENC_LSU * 2]{};
    const int maxFrames = LDACBT_ENC_LSU;
    const int providedFrames = static_cast<int>(interleavedStereoFloat.size() / 2u);
    void* pcmPtr = nullptr;
    if (providedFrames > 0) {
        const int copyFrames = std::min(providedFrames, maxFrames);
        std::memcpy(pcmBlock,
                    interleavedStereoFloat.data(),
                    static_cast<size_t>(copyFrames) * 2u * sizeof(float));
        pcmPtr = pcmBlock;
    }

    unsigned char encodedBuf[LDACBT_MAX_NBYTES]{};
    int pcmUsedBytes = 0;
    int streamBytes = 0;
    int frameNum = 0;

    const int rc = ldacBT_encode(asBt(_handle),
                                 pcmPtr,
                                 &pcmUsedBytes,
                                 encodedBuf,
                                 &streamBytes,
                                 &frameNum);
    if (rc != 0) {
        const int errCode = ldacBT_get_error_code(asBt(_handle));
        if (LDACBT_FATAL(errCode)) {
            if (errorOut) {
                *errorOut = "Fatal LDAC encode error: " + std::to_string(errCode);
            }
            return false;
        }
    }

    if (pcmUsedBytes > 0) {
        outPcmFramesConsumed = pcmUsedBytes / static_cast<int>(2u * sizeof(float));
    }
    if (streamBytes > 0 && frameNum > 0) {
        outEncodedBytes.assign(encodedBuf, encodedBuf + streamBytes);
        outFrameCount = frameNum;
    }
    return true;
}

} // namespace sony::ldac
