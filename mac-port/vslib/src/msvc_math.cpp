// 원본 MSVC CRT SSE2 수학 함수를 명령 단위로 옮긴 것. 주석의 주소는 vslib.dll 기준.
// XMM 레지스터는 (lo, hi) 두 double로 두고, 패킹 연산은 두 칸 모두, 스칼라 연산은 lo만 계산한다.
#include "msvc_math.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace vslib::crt {
namespace {

#include "msvc_math_tables.inc"

inline uint64_t B(double d) { uint64_t u; std::memcpy(&u, &d, 8); return u; }
inline double D(uint64_t u) { double d; std::memcpy(&d, &u, 8); return d; }
// 원본 주소의 double
inline double M(uint32_t va) { return D(kMathBits[(va - kMathBase) >> 3]); }
inline double andd(double a, double b) { return D(B(a) & B(b)); }
inline double ord(double a, double b) { return D(B(a) | B(b)); }
inline int cvtsd2si(double v) { return (int)std::nearbyint(v); }   // MXCSR 기본: 가까운 짝수

struct X { double lo, hi; };
inline X ld(uint32_t va) { return {M(va), M(va + 8)}; }
inline X mul(X a, X b) { return {a.lo * b.lo, a.hi * b.hi}; }
inline X add(X a, X b) { return {a.lo + b.lo, a.hi + b.hi}; }
inline X sub(X a, X b) { return {a.lo - b.lo, a.hi - b.hi}; }

// cos 0x100498f0 / sin 0x1004ab70 은 상수 위치와 표 오프셋만 다르다.
double sincosKernel(double x, uint32_t c, int addIdx) {
    X x0{x, x};
    double x1 = M(c + 0x40) * x;
    double x2s = M(c + 0x48);
    int edx = cvtsd2si(x1);
    x1 = x1 + x2s;
    x1 = x1 - x2s;
    X x2 = ld(c + 0x50);
    double x3 = M(c + 0x60) * x1;
    X x1p{x1, x1};
    edx = (edx + addIdx) & 0x3f;
    X x5 = ld(c + 0x30);
    const uint32_t t = 0x10056970u + (uint32_t)edx * 32;
    x2 = mul(x2, x1p);
    double x0lo = x0.lo - x3;
    x1p.lo = x1p.lo * M(c + 0x68);
    double x4 = x - x3;
    double x7 = M(t + 8);
    x0 = {x0lo, x0lo};
    x3 = x4;
    x4 = x4 - x2.lo;
    x5 = mul(x5, x0);
    x0 = sub(x0, x2);
    X x6 = ld(c + 0x10);
    x7 = x7 * x4;
    x3 = x3 - x4;
    x5 = mul(x5, x0);
    x0 = mul(x0, x0);
    x3 = x3 - x2.lo;
    x2 = {M(t), M(t + 8)};
    x1p.lo = x1p.lo - x3;
    x3 = M(t + 0x18);
    x2.lo = x2.lo + x3;
    x7 = x7 - x2.lo;
    x2.lo = x2.lo * x4;
    x6 = mul(x6, x0);
    x3 = x3 * x4;
    x2 = mul(x2, x0);
    x0 = mul(x0, x0);
    x5 = add(x5, ld(c + 0x20));
    x4 = x4 * M(t);
    x6 = add(x6, ld(c + 0x00));
    x5 = mul(x5, x0);
    x0.lo = x3;
    x3 = x3 + M(t + 8);
    x1p.lo = x1p.lo * x7;
    x7 = x4;
    x4 = x4 + x3;
    x6 = add(x6, x5);
    double x5lo = M(t + 8);
    x5lo = x5lo - x3;
    x3 = x3 - x4;
    x1p.lo = x1p.lo + M(t + 0x10);
    x6 = mul(x6, x2);
    x5lo = x5lo + x0.lo;
    x3 = x3 + x7;
    double r = x1p.lo + x5lo;
    r = r + x3;
    r = r + x6.lo;
    r = r + x6.hi;
    return x4 + r;
}

inline int hiExp16(double x) { return (int)((B(x) >> 48) & 0x7fff); }

} // namespace

double cos(double x) {
    const uint16_t ax = (uint16_t)(hiExp16(x) - 0x3030);
    if (ax > 0x10c5) {
        if ((int16_t)ax > 0x10c5) return std::cos(x);   // 큰 값: 원본은 x87 경로
        return M(0x10054da0) - std::fabs(x);             // 아주 작은 값
    }
    return sincosKernel(x, 0x10054d10u, 0x1c7610);
}

double sin(double x) {
    const uint16_t ax = (uint16_t)(hiExp16(x) - 0x3030);
    if (ax > 0x10c5) {
        if ((int16_t)ax > 0x10c5) return std::sin(x);
        if ((uint16_t)(ax >> 4) == 0xcfd) return x * M(0x100550f0);
        double x3 = M(0x100550e0) * x;
        x3 = x3 - x;
        return x3 * M(0x100550e8);
    }
    return sincosKernel(x, 0x10055070u, 0x1c7600);
}

double exp(double x) {   // 0x10049ab0
    X x0{x, x};
    X x1 = ld(0x10054e20), x6 = ld(0x10054e00), x2 = ld(0x10054e30), x3 = ld(0x10054e40);
    int eax = hiExp16(x);
    int edx = 0x408f - eax;
    eax -= 0x3c90;
    if ((uint32_t)(edx | eax) >= 0x80000000u) return std::exp(x);
    x1 = mul(x1, x0);
    x1 = add(x1, x6);
    X x7 = x1;
    x1 = sub(x1, x6);
    x2 = mul(x2, x1);
    X x4 = ld(0x10054e50);
    x3 = mul(x3, x1);
    X x5 = ld(0x10054e60);
    x0 = sub(x0, x2);
    int32_t e = (int32_t)(uint32_t)B(x7.lo);
    const uint32_t ecx = ((uint32_t)e & 0x3f) << 4;
    e >>= 6;
    edx = e;
    x0 = sub(x0, x3);
    x2 = ld(0x10057170u + ecx);
    x4 = mul(x4, x0);
    x1 = x0;
    x0 = mul(x0, x0);
    x5 = add(x5, x4);
    x0.lo = x0.lo * x0.lo;
    x1.lo = x1.lo + x2.lo;
    x2.lo = x2.hi;
    // x7 &= [0x10054de0]; x7 += [0x10054df0] (64비트 정수); x7 <<= 46
    uint64_t q0 = B(x7.lo), q1 = B(x7.hi);
    q0 = ((q0 & B(M(0x10054de0))) + B(M(0x10054df0))) << 46;
    q1 = ((q1 & B(M(0x10054de8))) + B(M(0x10054df8))) << 46;
    x0 = mul(x0, x5);
    x1.lo = x1.lo + x0.lo;
    x2.lo = D(B(x2.lo) | q0);
    double r = x0.hi + x1.lo;
    edx += 0x37e;
    if ((uint32_t)edx > 0x77c) return std::exp(x);   // 원본은 x87 배율 경로
    (void)q1;
    r = r * x2.lo;
    return r + x2.lo;
}

double log(double x) {   // 0x10049d90
    X x0{x, x};
    int ecx = (int)((B(x) >> 52) & 0xffff);
    X x1 = ld(0x10054ed0), x3 = ld(0x10054f30), x4 = ld(0x10054ee0), x6 = ld(0x10054ef0);
    x0 = {andd(x0.lo, x1.lo), andd(x0.hi, x1.hi)};
    x0 = {ord(x0.lo, x3.lo), ord(x0.hi, x3.hi)};
    x4 = add(x4, x0);
    uint32_t eax = (uint32_t)(B(x4.lo) & 0xffff) & 0x7f0;
    x4 = ld(0x10057580u + eax);
    X x7 = ld(0x10057990u + eax);
    x6 = {andd(x6.lo, x0.lo), andd(x6.hi, x0.hi)};
    x0 = sub(x0, x6);
    x6 = mul(x6, x4);
    x6 = sub(x6, x3);
    x7.lo = x7.lo + x6.lo;
    x0 = mul(x0, x4);
    x4 = x0;
    x0 = add(x0, x6);
    ecx &= 0xfff;
    ecx -= 1;
    if ((uint32_t)ecx > 0x7fd) return std::log(x);   // 0 이하·비정규·무한대·NaN
    ecx -= 0x3fe;
    const double fe = (double)ecx;
    x6 = {fe, fe};
    eax += (uint32_t)(ecx << 10);
    const uint32_t edx = eax == 0 ? 0x10 : 0;
    x1 = ld(0x10054f80);
    x3 = x0;
    X x2 = ld(0x10054f90);
    x1 = mul(x1, x0);
    x3 = mul(x3, x3);
    x1 = add(x1, x2);
    x2 = ld(0x10054fa0);
    x3.lo = x3.lo * x3.lo;
    X x5 = ld(0x10054f00);
    x6 = mul(x6, x5);
    x5 = ld(0x10054f10u + edx);
    x4 = {andd(x4.lo, x5.lo), andd(x4.hi, x5.hi)};
    x7 = add(x7, x6);
    x7 = add(x7, x4);
    x1 = mul(x1, x0);
    x3.lo = x3.lo * x0.lo;
    x1 = add(x1, x2);
    x6 = {x7.hi, x7.hi};
    x1 = mul(x1, x3);
    double r = x1.lo + x1.hi;
    r = r + x6.lo;
    return r + x7.lo;
}

double pow(double x, double y) {   // 0x1004a020 (정상 경로)
    const double cFC0 = M(0x10054fc0), cFD0 = M(0x10054fd0), c018 = M(0x10055018);
    double x7 = andd(cFC0, x);
    const double x4in = x;
    const uint64_t u0 = B(x) >> 44;
    uint32_t eax = (uint32_t)(u0 & 0xffff);
    x7 = ord(x7, cFD0);
    int ecx = (int)((B(x4in) >> 48) & 0xffff);
    eax = ((eax & 0xff) + 1) & 0x1fe;
    x7 = x7 * M(0x10057db0u + eax * 4);
    double x5 = M(0x10057db0u + eax * 4);
    eax += eax;
    X x6 = ld(0x100581c0u + eax * 4);
    {
        const int edx = 0x7fef - ecx;
        const int t = (ecx - 0x10) | edx;
        if ((uint32_t)t >= 0x80000000u) return std::pow(x, y);   // x ≤ 0, 비정규, 무한대, NaN
    }
    ecx = 0;
    uint64_t q = u0 - 0x3fe7fu;
    q >>= 8;
    const double x0cv = (double)(int32_t)(uint32_t)q;
    double x1 = c018;
    double x3 = x7;
    eax = (uint32_t)((B(x7) >> 38) & 0xffff);
    double x4 = andd(x4in, cFC0);
    eax = ((eax & 0xff) + 1) & 0x1fe;
    x3 = x3 * M(0x100589d0u + eax * 4);
    x5 = x5 * M(0x100589d0u + eax * 4);
    eax += eax;
    x6 = add(x6, ld(0x10058de0u + eax * 4));
    x4 = ord(x4, cFD0);
    x6.lo = x6.lo + x0cv;
    x1 = andd(x1, x4);
    double x2 = x3;
    eax = (uint32_t)((B(x3) >> 31) & 0xffff);
    double x0 = c018;
    x4 = x4 - x1;
    x7 = M(0x10055020);
    eax = ((eax & 0x1ff) + 1) & 0x3fe;
    x5 = x5 * M(0x100595f0u + eax * 4);
    x2 = x2 * M(0x100595f0u + eax * 4);
    x6 = add(x6, ld(0x10059e00u + eax * 8));
    x0 = andd(c018, x5);
    x5 = x5 - x0;
    x7 = x7 + x2;
    x3 = x0;
    x0 = x0 * x1;
    x1 = x1 * x5;
    x3 = x3 * x4;
    x2 = x2 - x0;
    x4 = x4 * x5;
    x0 = x6.lo;
    x2 = x2 - x1;
    x6.lo = x6.lo + x7;
    x1 = y;
    uint32_t ey = (uint32_t)((B(y) >> 48) & 0xffff);
    x2 = x2 - x3;
    x0 = x0 - x6.lo;
    x3 = c018;
    uint32_t ed = (uint32_t)((B(x6.lo) >> 48) & 0xffff);
    x2 = x2 - x4;
    x4 = x6.lo;
    x0 = x0 + x7;
    x7 = x7 - x2;
    x6.lo = x6.lo - x2;
    X x7p{x7, x7};
    ey &= 0x7ff0;
    if (ey >= 0x7ff0) return std::pow(x, y);   // y 무한대·NaN
    ed &= 0x7ff0;
    {
        int a = (int)ey - 0x3ff0 + (int)ed;
        int e2 = 0x40a0 - a;
        a -= 0x3c70;
        if ((uint32_t)(e2 | a) >= 0x80000000u) {
            // 0x1004aad4: y·log2(x)가 아주 작거나 큰 경우
            const double p0 = y * x6.lo;
            int a2 = (int)((B(p0) >> 48) & 0x7ff0);
            int e3 = 0x40a0 - a2;
            a2 -= 0x3c70;
            if ((uint32_t)(e3 | a2) >= 0x80000000u) {
                if ((uint32_t)a2 >= 0x80000000u)
                    return D((uint64_t)(uint32_t)(ecx | 0x1ff80) << 45);   // ≈ 1.0
                return std::pow(x, y);   // 넘침/아래넘침
            }
        }
    }
    // 0x1004a225
    x4 = x4 - x6.lo;
    x2 = x2 - x4;
    x4 = c018;
    x3 = andd(x3, x1);
    x4 = andd(c018, x6.lo);
    x0 = x0 - x2;
    double x2s = D(0x4060ull << 48);   // 128.0
    x5 = x3;
    x3 = x3 * x4;
    x6.lo = x6.lo - x4;
    x1 = x1 - x5;
    x3 = x3 * x2s;
    x5 = x5 * x6.lo;
    X x2p = ld(0x1005ae10);
    x4 = x4 * x1;
    int ei = cvtsd2si(x3);
    x6.lo = x6.lo * x1;
    X x1p = ld(0x1005ae20);
    x5 = x5 + x4;
    double x4b = x6.hi;   // pshufd 0xee
    x5 = x5 + x6.lo;
    {
        int ed2 = 0x1ff7f - ei;
        int ea = ei + 0x1e1ff;
        ed2 |= ea;
        if (ed2 <= 0) return std::pow(x, y);   // 결과 지수 범위 밖
    }
    ecx += ei;
    uint32_t idx = (uint32_t)ei & 0x7f;
    ecx &= (int)0xffffff80;
    ecx += 0x1ff80;
    x4b = x4b + x0;
    x0 = x3;
    x3 = x3 + M(0x10054fb0);
    x2p = mul(x2p, x7p);
    x3 = x3 - M(0x10054fb0);
    x7p = mul(x7p, x7p);
    x0 = x0 - x3;
    idx <<= 4;
    X x3p = ld(0x1005ae30u + idx);
    X x6p = ld(0x10054ff0);
    x1p = mul(x1p, x7p);
    x2p = add(x2p, x1p);
    double x1b = x2p.hi;
    x2p.lo = x2p.lo * x7p.lo;
    const double c2m7 = D(0x3f80ull << 48);   // 2^-7
    x2p.lo = x2p.lo + x1b;
    x2p.lo = x2p.lo + x4b;
    double x4c = M(0x10055010);
    const double sc = D((uint64_t)(uint32_t)ecx << 45);
    x2p.lo = x2p.lo * y;
    x0 = x0 * c2m7;
    X x1s{sc, sc};
    X x7q = ld(0x10055000);
    x5 = x5 + x2p.lo;
    x3p = mul(x3p, x1s);
    x0 = x0 + x5;
    X x0p{x0, x0};
    x6p = mul(x6p, x0p);
    x4c = x4c * x0p.lo;
    x0p = mul(x0p, x0p);
    x7q = add(x7q, x6p);
    x7q = mul(x7q, x0p);
    double r = x0p.lo * x3p.lo;
    double x6b = x7q.hi;
    r = r * x7q.lo;
    const double x5b = x3p.hi;
    x6b = x6b * x3p.lo;
    x4c = x4c * x3p.lo;
    r = r + x5b;
    r = r + x6b;
    r = r + x4c;
    return r + x3p.lo;
}

} // namespace vslib::crt

// Ooura fftsg.c (C) 가 makewt/makect에서 부른다.
extern "C" double vslib_crt_cos(double x) { return vslib::crt::cos(x); }
extern "C" double vslib_crt_sin(double x) { return vslib::crt::sin(x); }
