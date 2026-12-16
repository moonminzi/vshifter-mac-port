// Minimal C++ wrapper around Ooura's 1D real DFT (fft4g.c).
// Ooura specifies rdft(n, -1) as the inverse of rdft(n, 1), scaled by 2/n.
#pragma once

#include <cmath>
#include <cstddef>
#include <vector>

extern "C" void rdft(int n, int isgn, double* a, int* ip, double* w);

namespace vslib {

class BuiltinRealFft {
public:
    explicit BuiltinRealFft(int size)
        : size_(size), ip_(size > 0 ? (size_t)(2 + std::sqrt(size / 2.0) + 1) : 0, 0),
          work_(size > 0 ? (size_t)size / 2 : 0, 0.0) {}

    int size() const { return size_; }

    bool valid() const {
        return size_ >= 2 && (size_ & (size_ - 1)) == 0 &&
               ip_.size() >= (size_t)(2 + std::sqrt(size_ / 2.0));
    }

    bool forward(std::vector<double>& data) {
        if (!valid() || data.size() != (size_t)size_) return false;
        rdft(size_, 1, data.data(), ip_.data(), work_.data());
        return true;
    }

    bool inverse(std::vector<double>& data) {
        if (!valid() || data.size() != (size_t)size_) return false;
        rdft(size_, -1, data.data(), ip_.data(), work_.data());
        const double scale = 2.0 / size_;
        for (double& sample : data) sample *= scale;
        return true;
    }

private:
    int size_;
    std::vector<int> ip_;
    std::vector<double> work_;
};

} // namespace vslib
