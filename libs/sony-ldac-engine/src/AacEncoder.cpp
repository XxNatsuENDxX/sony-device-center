#include "sony/ldac/AacEncoder.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <combaseapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

namespace sony::ldac {

namespace {

std::string formatHresult(const char* prefix, HRESULT hr) {
    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "%s (HRESULT=0x%08lX)", prefix, static_cast<unsigned long>(hr));
    return std::string(buf);
}

} // namespace

AacEncoder::~AacEncoder() {
    close();
}

bool AacEncoder::open(uint32_t sampleRateHz, uint32_t targetBitrateBps, std::string* errorOut) {
    close();

    if (sampleRateHz != 44100u && sampleRateHz != 48000u) {
        if (errorOut) {
            *errorOut = "AAC encoder only supports 44100 Hz or 48000 Hz stereo PCM";
        }
        return false;
    }

    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (comHr == S_OK || comHr == S_FALSE) {
        _comInitialized = true;
    } else if (comHr == RPC_E_CHANGED_MODE) {
        _comInitialized = false;
    } else {
        if (errorOut) {
            *errorOut = formatHresult("CoInitializeEx failed for AAC encoder", comHr);
        }
        return false;
    }

    const HRESULT mfHr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(mfHr)) {
        if (errorOut) {
            *errorOut = formatHresult("MFStartup failed for AAC encoder", mfHr);
        }
        close();
        return false;
    }
    _mfStarted = true;

    MFT_REGISTER_TYPE_INFO inReg{MFMediaType_Audio, MFAudioFormat_PCM};
    MFT_REGISTER_TYPE_INFO outReg{MFMediaType_Audio, MFAudioFormat_AAC};
    IMFActivate** activates = nullptr;
    UINT32 count = 0;

    HRESULT hr = MFTEnumEx(
        MFT_CATEGORY_AUDIO_ENCODER,
        MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER,
        &inReg,
        &outReg,
        &activates,
        &count);
    if (FAILED(hr) || count == 0 || !activates) {
        if (activates) {
            CoTaskMemFree(activates);
        }
        if (errorOut) {
            *errorOut = FAILED(hr)
                ? formatHresult("MFTEnumEx failed for Windows AAC encoder", hr)
                : "No Windows Media Foundation AAC encoder available";
        }
        close();
        return false;
    }

    IMFTransform* mft = nullptr;
    for (UINT32 i = 0; i < count; ++i) {
        if (!mft && activates[i]) {
            hr = activates[i]->ActivateObject(IID_PPV_ARGS(&mft));
        }
        if (activates[i]) {
            activates[i]->Release();
        }
    }
    CoTaskMemFree(activates);

    if (FAILED(hr) || !mft) {
        if (errorOut) {
            *errorOut = formatHresult("Failed to activate Windows AAC encoder MFT", hr);
        }
        close();
        return false;
    }
    _mft = mft;

    IMFMediaType* inType = nullptr;
    hr = MFCreateMediaType(&inType);
    if (SUCCEEDED(hr)) {
        hr = inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    }
    if (SUCCEEDED(hr)) {
        hr = inType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    }
    if (SUCCEEDED(hr)) {
        hr = inType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16u);
    }
    if (SUCCEEDED(hr)) {
        hr = inType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sampleRateHz);
    }
    if (SUCCEEDED(hr)) {
        hr = inType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2u);
    }
    if (SUCCEEDED(hr)) {
        hr = inType->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4u);
    }
    if (SUCCEEDED(hr)) {
        hr = inType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, sampleRateHz * 4u);
    }
    if (SUCCEEDED(hr)) {
        hr = _mft->SetInputType(0, inType, 0);
    }
    if (inType) {
        inType->Release();
    }
    if (FAILED(hr)) {
        if (errorOut) {
            *errorOut = formatHresult("Failed to configure PCM input type on AAC MFT", hr);
        }
        close();
        return false;
    }

    constexpr std::array<uint32_t, 4> kCandidateBitrates = {192000u, 160000u, 128000u, 96000u};
    uint32_t chosenBitrate = 0u;
    HRESULT lastOutHr = E_FAIL;

    for (uint32_t candidate : kCandidateBitrates) {
        if (candidate > targetBitrateBps && candidate != 96000u) {
            continue;
        }
        IMFMediaType* outType = nullptr;
        hr = MFCreateMediaType(&outType);
        if (SUCCEEDED(hr)) {
            hr = outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        }
        if (SUCCEEDED(hr)) {
            hr = outType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
        }
        if (SUCCEEDED(hr)) {
            hr = outType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16u);
        }
        if (SUCCEEDED(hr)) {
            hr = outType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sampleRateHz);
        }
        if (SUCCEEDED(hr)) {
            hr = outType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2u);
        }
        if (SUCCEEDED(hr)) {
            hr = outType->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0u);
        }
        if (SUCCEEDED(hr)) {
            hr = outType->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29u);
        }
        if (SUCCEEDED(hr)) {
            hr = outType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, candidate / 8u);
        }
        if (SUCCEEDED(hr)) {
            hr = _mft->SetOutputType(0, outType, 0);
        }
        if (outType) {
            outType->Release();
        }
        lastOutHr = hr;
        if (SUCCEEDED(hr)) {
            chosenBitrate = candidate;
            break;
        }
    }

    if (chosenBitrate == 0u) {
        if (errorOut) {
            *errorOut = formatHresult("Failed to configure raw AAC output type on MF encoder", lastOutHr);
        }
        close();
        return false;
    }

    _mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    _mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);

    _sampleRateHz = sampleRateHz;
    _activeBitrateBps = chosenBitrate;
    _sampleTimeHns = 0;
    return true;
}

void AacEncoder::close() noexcept {
    if (_mft) {
        _mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        _mft->Release();
        _mft = nullptr;
    }
    if (_mfStarted) {
        MFShutdown();
        _mfStarted = false;
    }
    if (_comInitialized) {
        CoUninitialize();
        _comInitialized = false;
    }
    _activeBitrateBps = 0u;
    _sampleTimeHns = 0;
}

bool AacEncoder::encode(
    std::span<const float> interleavedStereoPcm,
    std::vector<std::vector<uint8_t>>& outRawAacFrames,
    std::string* errorOut) {
    outRawAacFrames.clear();
    if (!_mft) {
        if (errorOut) {
            *errorOut = "AAC encoder is not open";
        }
        return false;
    }

    constexpr size_t kExpectedFloats = pcmFramesPerAccessUnit() * 2u;
    if (interleavedStereoPcm.size() != kExpectedFloats) {
        if (errorOut) {
            *errorOut = "AAC encoder requires exactly 1024 stereo frames (2048 floats)";
        }
        return false;
    }

    const DWORD byteCount = static_cast<DWORD>(kExpectedFloats * sizeof(int16_t));
    IMFMediaBuffer* inBuf = nullptr;
    HRESULT hr = MFCreateMemoryBuffer(byteCount, &inBuf);
    if (FAILED(hr) || !inBuf) {
        if (errorOut) {
            *errorOut = formatHresult("MFCreateMemoryBuffer failed for AAC input", hr);
        }
        return false;
    }

    BYTE* dst = nullptr;
    hr = inBuf->Lock(&dst, nullptr, nullptr);
    if (SUCCEEDED(hr) && dst) {
        auto* pcm16 = reinterpret_cast<int16_t*>(dst);
        for (size_t i = 0; i < kExpectedFloats; ++i) {
            const float clamped = std::clamp(interleavedStereoPcm[i] * 32767.0f, -32768.0f, 32767.0f);
            pcm16[i] = static_cast<int16_t>(clamped);
        }
        inBuf->Unlock();
        inBuf->SetCurrentLength(byteCount);
    } else {
        inBuf->Release();
        if (errorOut) {
            *errorOut = formatHresult("Failed to lock AAC input buffer", hr);
        }
        return false;
    }

    IMFSample* inSample = nullptr;
    hr = MFCreateSample(&inSample);
    if (SUCCEEDED(hr) && inSample) {
        inSample->AddBuffer(inBuf);
        const int64_t durationHns =
            (static_cast<int64_t>(pcmFramesPerAccessUnit()) * 10000000ll) / static_cast<int64_t>(_sampleRateHz);
        inSample->SetSampleTime(_sampleTimeHns);
        inSample->SetSampleDuration(durationHns);
        _sampleTimeHns += durationHns;
    }
    inBuf->Release();

    if (FAILED(hr) || !inSample) {
        if (inSample) {
            inSample->Release();
        }
        if (errorOut) {
            *errorOut = formatHresult("MFCreateSample failed for AAC input", hr);
        }
        return false;
    }

    hr = _mft->ProcessInput(0, inSample, 0);
    inSample->Release();

    if (hr == MF_E_NOTACCEPTING) {
        if (!_drainOutput(outRawAacFrames, errorOut)) {
            return false;
        }
        // Retry sample submission once output buffer has drained.
        IMFMediaBuffer* retryBuf = nullptr;
        if (SUCCEEDED(MFCreateMemoryBuffer(byteCount, &retryBuf)) && retryBuf) {
            BYTE* retryDst = nullptr;
            if (SUCCEEDED(retryBuf->Lock(&retryDst, nullptr, nullptr)) && retryDst) {
                auto* pcm16 = reinterpret_cast<int16_t*>(retryDst);
                for (size_t i = 0; i < kExpectedFloats; ++i) {
                    const float clamped = std::clamp(interleavedStereoPcm[i] * 32767.0f, -32768.0f, 32767.0f);
                    pcm16[i] = static_cast<int16_t>(clamped);
                }
                retryBuf->Unlock();
                retryBuf->SetCurrentLength(byteCount);
            }
            IMFSample* retrySample = nullptr;
            if (SUCCEEDED(MFCreateSample(&retrySample)) && retrySample) {
                retrySample->AddBuffer(retryBuf);
                const int64_t durationHns =
                    (static_cast<int64_t>(pcmFramesPerAccessUnit()) * 10000000ll) / static_cast<int64_t>(_sampleRateHz);
                retrySample->SetSampleTime(_sampleTimeHns);
                retrySample->SetSampleDuration(durationHns);
                hr = _mft->ProcessInput(0, retrySample, 0);
                retrySample->Release();
            }
            retryBuf->Release();
        }
    }

    if (FAILED(hr)) {
        if (errorOut) {
            *errorOut = formatHresult("ProcessInput failed on Windows AAC encoder", hr);
        }
        return false;
    }

    return _drainOutput(outRawAacFrames, errorOut);
}

bool AacEncoder::flush(std::vector<std::vector<uint8_t>>& outRawAacFrames, std::string* errorOut) {
    outRawAacFrames.clear();
    if (!_mft) {
        return true;
    }
    const HRESULT hr = _mft->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
    if (FAILED(hr)) {
        if (errorOut) {
            *errorOut = formatHresult("MFT_MESSAGE_COMMAND_DRAIN failed on AAC encoder", hr);
        }
        return false;
    }
    return _drainOutput(outRawAacFrames, errorOut);
}

bool AacEncoder::_drainOutput(std::vector<std::vector<uint8_t>>& outRawAacFrames, std::string* errorOut) {
    if (!_mft) {
        return false;
    }

    MFT_OUTPUT_STREAM_INFO outInfo{};
    HRESULT infoHr = _mft->GetOutputStreamInfo(0, &outInfo);
    if (FAILED(infoHr)) {
        if (errorOut) {
            *errorOut = formatHresult("GetOutputStreamInfo failed for AAC MFT", infoHr);
        }
        return false;
    }

    const bool mftProvidesSamples =
        (outInfo.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;

    bool handledStreamChange = false;
    for (;;) {
        MFT_OUTPUT_DATA_BUFFER outData{};
        outData.dwStreamID = 0;
        IMFSample* ownedSample = nullptr;

        if (!mftProvidesSamples) {
            if (FAILED(MFCreateSample(&ownedSample)) || !ownedSample) {
                if (errorOut) {
                    *errorOut = "Failed to allocate IMFSample for AAC output";
                }
                return false;
            }
            IMFMediaBuffer* outBuf = nullptr;
            const DWORD allocBytes = std::max<DWORD>(outInfo.cbSize, 4096u);
            if (FAILED(MFCreateMemoryBuffer(allocBytes, &outBuf)) || !outBuf) {
                ownedSample->Release();
                if (errorOut) {
                    *errorOut = "Failed to allocate IMFMediaBuffer for AAC output";
                }
                return false;
            }
            ownedSample->AddBuffer(outBuf);
            outBuf->Release();
            outData.pSample = ownedSample;
        }

        DWORD status = 0;
        const HRESULT hr = _mft->ProcessOutput(0, 1, &outData, &status);

        if (outData.pEvents) {
            outData.pEvents->Release();
            outData.pEvents = nullptr;
        }

        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
            if (ownedSample) {
                ownedSample->Release();
            } else if (outData.pSample) {
                outData.pSample->Release();
            }
            break;
        }

        if (hr == MF_E_TRANSFORM_STREAM_CHANGE && !handledStreamChange) {
            handledStreamChange = true;
            if (ownedSample) {
                ownedSample->Release();
            } else if (outData.pSample) {
                outData.pSample->Release();
            }
            IMFMediaType* newOut = nullptr;
            if (SUCCEEDED(_mft->GetOutputAvailableType(0, 0, &newOut)) && newOut) {
                _mft->SetOutputType(0, newOut, 0);
                newOut->Release();
            }
            _mft->GetOutputStreamInfo(0, &outInfo);
            continue;
        }

        if (FAILED(hr)) {
            if (ownedSample) {
                ownedSample->Release();
            } else if (outData.pSample) {
                outData.pSample->Release();
            }
            if (errorOut) {
                *errorOut = formatHresult("ProcessOutput failed on Windows AAC encoder", hr);
            }
            return false;
        }

        if (outData.pSample) {
            IMFMediaBuffer* contig = nullptr;
            if (SUCCEEDED(outData.pSample->ConvertToContiguousBuffer(&contig)) && contig) {
                BYTE* bytes = nullptr;
                DWORD curLen = 0;
                if (SUCCEEDED(contig->Lock(&bytes, nullptr, &curLen)) && bytes && curLen > 0) {
                    outRawAacFrames.emplace_back(bytes, bytes + curLen);
                    contig->Unlock();
                }
                contig->Release();
            }
        }

        if (ownedSample) {
            ownedSample->Release();
        } else if (outData.pSample) {
            outData.pSample->Release();
        }
    }

    return true;
}

} // namespace sony::ldac
