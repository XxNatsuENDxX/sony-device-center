#include "sony/transport/NativeRfcommBridge.h"

#include <atomic>

namespace sony::transport {

namespace {
std::atomic<INativeRfcommProvider*> gNativeRfcommProvider{nullptr};
} // namespace

void registerNativeRfcommProvider(INativeRfcommProvider* provider) noexcept {
    gNativeRfcommProvider.store(provider, std::memory_order_release);
}

INativeRfcommProvider* getNativeRfcommProvider() noexcept {
    return gNativeRfcommProvider.load(std::memory_order_acquire);
}

} // namespace sony::transport
