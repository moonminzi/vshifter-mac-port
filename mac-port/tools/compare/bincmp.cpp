// bincmp.cpp — double 배열 파일 두 개 비교 (Mac 검증용, python 없이)
//   bincmp <a.bin> <b.bin> [최소 SNR dB]
// 최소 SNR을 주지 않으면 바이트 단위 일치를 요구한다. 주면 SNR이 그 이상이면 통과.
// 출력: 한 줄 (SAME / SNR ... / DIFF ...). 통과하면 0, 아니면 1.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static bool readAll(const char* path, std::vector<unsigned char>& out) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    unsigned char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
    std::fclose(f);
    return true;
}

int main(int argc, char** argv) {
    if (argc < 3) { std::printf("usage: bincmp <a.bin> <b.bin> [min-snr-db]\n"); return 2; }
    std::vector<unsigned char> a, b;
    if (!readAll(argv[1], a)) { std::printf("MISSING %s\n", argv[1]); return 1; }
    if (!readAll(argv[2], b)) { std::printf("MISSING %s\n", argv[2]); return 1; }
    if (a.size() != b.size()) { std::printf("DIFF size %zu vs %zu\n", a.size(), b.size()); return 1; }
    if (a == b) { std::printf("SAME\n"); return 0; }
    size_t firstDiff = 0;
    while (a[firstDiff] == b[firstDiff]) ++firstDiff;
    const size_t n = a.size() / 8;
    double sig = 0, err = 0, maxd = 0;
    for (size_t i = 0; i < n; ++i) {
        double x, y;
        std::memcpy(&x, &a[i * 8], 8);
        std::memcpy(&y, &b[i * 8], 8);
        sig += x * x;
        err += (x - y) * (x - y);
        maxd = std::fmax(maxd, std::fabs(x - y));
    }
    const double snr = err > 0 ? 10.0 * std::log10(sig / err) : INFINITY;
    if (argc > 3) {
        const bool ok = snr >= std::atof(argv[3]);
        std::printf("%s SNR %.1f dB, max diff %.3g\n", ok ? "OK" : "LOW", snr, maxd);
        return ok ? 0 : 1;
    }
    std::printf("DIFF from byte %zu, SNR %.1f dB, max diff %.3g\n", firstDiff, snr, maxd);
    return 1;
}
