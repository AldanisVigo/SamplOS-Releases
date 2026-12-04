#pragma once

#include <cmath>
#include <complex>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace dsp {
// Prepared radix-2 FFT. Forward packs DC through Nyquist as interleaved
// complex pairs. The unscaled inverse matches the callers' overlap-add gain.
class RealFft {
public:
    explicit RealFft(unsigned order)
        : size(checkedSize(order)), bins(size), roots(size / 2), reversed(size) {
        constexpr double tau = 6.28318530717958647692;
        for (size_t index = 0; index < roots.size(); ++index) {
            const double angle = -tau * double(index) / double(size);
            roots[index] = {float(std::cos(angle)), float(std::sin(angle))};
        }
        for (size_t index = 1; index < size; ++index)
            reversed[index] = (reversed[index / 2] >> 1) | ((index & 1) * (size / 2));
    }

    void forward(float* data) noexcept {
        for (size_t i = 0; i < size; ++i) bins[reversed[i]] = {data[i], 0.f};
        transform(false);
        for (size_t i = 0; i <= size / 2; ++i) {
            data[2 * i] = bins[i].real();
            data[2 * i + 1] = (i && i != size / 2) ? bins[i].imag() : 0.f;
        }
    }

    void inverse(float* data) noexcept {
        bins[0] = {data[0], 0.f};
        bins[reversed[size / 2]] = {data[size], 0.f};
        for (size_t i = 1; i < size / 2; ++i) {
            bins[reversed[i]] = {data[2 * i], data[2 * i + 1]};
            bins[reversed[size - i]] = {data[2 * i], -data[2 * i + 1]};
        }
        transform(true);
        for (size_t i = 0; i < size; ++i) data[i] = bins[i].real();
    }

private:
    static size_t checkedSize(unsigned order) {
        if (!order || order > 20) throw std::invalid_argument("unsupported FFT order");
        return size_t(1) << order;
    }

    void transform(bool inverse) noexcept {
        for (size_t span = 2; span <= size; span *= 2) {
            const size_t half = span / 2;
            const size_t stride = size / span;
            for (size_t start = 0; start < size; start += span) {
                for (size_t k = 0; k < half; ++k) {
                    const auto root = roots[k * stride];
                    const auto odd = bins[start + k + half] * (inverse ? std::conj(root) : root);
                    const auto even = bins[start + k];
                    bins[start + k] = even + odd;
                    bins[start + k + half] = even - odd;
                }
            }
        }
    }

    size_t size;
    std::vector<std::complex<float>> bins, roots;
    std::vector<size_t> reversed;
};
} // namespace dsp
