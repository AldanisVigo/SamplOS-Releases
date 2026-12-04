#pragma once

#include <cstdint>
#if defined(__SSE2__)
#include <xmmintrin.h>
#endif

namespace dsp {
class ScopedFlushToZero {
public:
    ScopedFlushToZero() noexcept {
#if defined(__aarch64__)
        asm volatile("mrs %0, fpcr" : "=r"(previous));
        const auto mode = previous | (uint64_t(1) << 24);
        asm volatile("msr fpcr, %0" :: "r"(mode) : "memory");
#elif defined(__SSE2__)
        previous = _mm_getcsr();
        _mm_setcsr(static_cast<unsigned>(previous) | (1u << 15));
#endif
    }

    ~ScopedFlushToZero() {
#if defined(__aarch64__)
        asm volatile("msr fpcr, %0" :: "r"(previous) : "memory");
#elif defined(__SSE2__)
        _mm_setcsr(static_cast<unsigned>(previous));
#endif
    }

    ScopedFlushToZero(const ScopedFlushToZero&) = delete;
    ScopedFlushToZero& operator=(const ScopedFlushToZero&) = delete;

private:
    [[maybe_unused]] uint64_t previous = 0;
};
} // namespace dsp
