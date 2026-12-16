// analyzer.cpp — vslib.dll 내장 아이템 분석기 재구현
// 함수마다 원본 주소를 단다. 식의 연산 순서는 원본 SSE2 코드 그대로 둔다 (비트 단위 비교용).
#include "analyzer.h"
#include "msvc_math.h"
#include "vslib.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <thread>
#include <vector>

#include "world/dio.h"
#include "world/stonemask.h"

namespace vslib {
namespace ana {

namespace {

constexpr double kInv12 = 0.08333333333333333;      // [관찰] 0x10052dc0
constexpr double kInv1200 = 0.0008333333333333334;  // [관찰] 0x10052cc8

double g_sin[1280];
double g_win[1025];
std::once_flag g_tblOnce;

#include "analyzer_tables.inc"

void buildTables() {
    // [관찰] 0x10001000: sin(2πi/1024), i<1280 (cos는 +256)
    // [관찰] 0x10001810: (0.54 - 0.46cos(2πi/1024)) / 0.54, i<=1024
    // 원본은 미리 계산한 상수를 코드에 박아 두었고, 다시 계산한 값과 비트가 다르다 (sin 797개, 창 1018개).
    // 그래서 원본에서 덤프한 비트열을 그대로 쓴다.
    std::memcpy(g_sin, kSinBits, sizeof(g_sin));
    std::memcpy(g_win, kWinBits, sizeof(g_win));
}

// 8옥타브 신호 집합: lv[k]는 길이 n>>k
struct OctSet {
    std::vector<double> lv[8];
};

// [관찰] 0x10002680: 채널 분리 + 7단계 1/2 데시메이션 (0.25,0.5,0.25), 합/차 집합
void prepare(const double* x, const Cfg& c, OctSet sets[4]) {
    const int n = c.nSamples;
    OctSet& L = sets[2];
    OctSet& R = sets[3];
    L.lv[0].resize(n);
    R.lv[0].resize(n);
    for (int i = 0; i < n; ++i) { L.lv[0][i] = x[2 * i]; R.lv[0][i] = x[2 * i + 1]; }
    for (OctSet* s : {&L, &R}) {
        int len = n / 2;
        for (int k = 1; k < 8; ++k) {
            const std::vector<double>& p = s->lv[k - 1];
            std::vector<double>& o = s->lv[k];
            o.assign(std::max(len, 0), 0.0);
            for (int i = 1; i < len; ++i) o[i] = (p[2 * i - 1] + p[2 * i + 1]) * 0.25 + p[2 * i] * 0.5;
            len >>= 1;
        }
    }
    if (!c.doPitch) return;
    auto mix = [&](OctSet& d, double sign) {
        for (int k = 0; k < 8; ++k) {
            const size_t m = L.lv[k].size();
            d.lv[k].resize(m);
            for (size_t i = 0; i < m; ++i)
                d.lv[k][i] = sign > 0 ? (L.lv[k][i] + R.lv[k][i]) * 0.5 : (L.lv[k][i] - R.lv[k][i]) * 0.5;
        }
    };
    if (c.flags & 2) mix(sets[0], -1);
    if (c.flags & 5) mix(sets[1], +1);
}

// [관찰] 0x10003830: 창(해밍) 씌운 단일 주파수 DFT, 고정소수점 위상
void segDft(const double* x, int n, int pos, double fsd, double f, double& re, double& im) {
    const int N = (int)(fsd * 34.0 / f + 0.5);
    int s = pos - N / 2;
    if (s < 0) s = 0; else if (s > n) s = n;
    int e = s + N;
    if (e < 0) e = 0; else if (e > n) e = n;
    const int na = e - s;
    double ac = 0.0, as = 0.0;
    uint32_t wph = 0, ph = 0;
    if (s < e) {
        const int winc = (int)(0x4000000LL / na);
        const int pinc = (int)(f * 67108864.0 / fsd + 0.5);
        for (int i = s; i < e; ++i) {
            const double v = g_win[wph >> 16] * x[i];
            const uint32_t idx = (ph >> 16) & 0x3ff;
            wph += (uint32_t)winc;
            ac = ac + v * g_sin[idx + 256];
            as = as + v * g_sin[idx];
            ph += (uint32_t)pinc;
        }
    }
    const double k = 1.5707963267948966 / (double)na;   // na=0이면 원본도 inf×0=NaN
    re = k * ac;
    im = k * as;
}

inline int pickOctave(int fs, int thr, double f) {
    int k = 0;
    for (; k < 7; ++k)
        if ((double)thr * f > (double)(fs >> k)) break;
    return k;
}

inline int frameCenter(int frame, const Cfg& c) {
    return (int)((double)frame * (double)c.fs / (double)c.fps) + c.offset;
}

inline double binFreq(int i, const Cfg& c, double a4) {
    const int off = i - c.bps / 2;
    const double x = ((double)off / (double)c.bps + (double)c.low - 69.0) * kInv12;
    return crt::pow(2.0, x) * a4;
}

// [관찰] 0x10003950: 빈마다 서브프레임 DFT (출력: 빈당 복소 8칸)
void binsDft(const OctSet& s, double* out, const int* sub, const Cfg& c, int frame, double a4) {
    const int nbt = c.nb * c.bps;
    for (int i = 0; i < nbt; ++i, out += 16) {
        const double f = binFreq(i, c, a4);
        if (f + f > (double)c.fs) {
            std::fill(out, out + 16, 0.0);
            continue;
        }
        const int k = pickOctave(c.fs, c.octThr, f);
        const int nk = c.nSamples >> k;
        const int cnt = sub[i];
        const double fsd = (double)c.fs / (double)(1 << k);
        const int step = c.fs / (cnt * c.fps);
        int pos = frameCenter(frame, c);
        if (cnt > 0) {
            pos -= ((cnt - 1) * step) / 2;
            for (int j = 0; j < cnt; ++j, pos += step)
                segDft(s.lv[k].data(), nk, pos >> k, fsd, f, out[2 * j], out[2 * j + 1]);
        }
    }
}

// [관찰] 0x10003b70: 서브프레임 평균 크기 → 스펙트럼 5종 (0..1로 자름)
void combine(double* spec, const double* bl, const double* br, const int* sub, const Cfg& c) {
    const int nbt = c.nb * c.bps;
    const unsigned fl = (unsigned)c.flags;
    auto fin = [](double acc, int cnt) {
        const double m = acc / (double)cnt;
        return m <= 1.0 ? m : 1.0;
    };
    if (c.channels == 2) {
        for (int b = 0; b < nbt; ++b) {
            const int cnt = sub[b];
            const double* l = bl + b * 16;
            const double* r = br + b * 16;
            if (fl & 2) {
                double acc = 0.0;
                for (int j = 0; j < cnt; ++j) {
                    const double re = (l[2 * j] - r[2 * j]) * 0.5;
                    const double im = (l[2 * j + 1] - r[2 * j + 1]) * 0.5;
                    acc = std::sqrt(im * im + re * re) + acc;
                }
                spec[nbt + b] = cnt < 1 ? 0.0 : fin(acc, cnt);
            }
            if (fl & 5) {
                double acc = 0.0;
                for (int j = 0; j < cnt; ++j) {
                    const double re = (r[2 * j] + l[2 * j]) * 0.5;
                    const double im = (l[2 * j + 1] + r[2 * j + 1]) * 0.5;
                    acc = std::sqrt(im * im + re * re) + acc;
                }
                spec[2 * nbt + b] = cnt < 1 ? 0.0 : fin(acc, cnt);
            }
            if (fl & 9) {
                double acc = 0.0;
                for (int j = 0; j < cnt; ++j)
                    acc = std::sqrt(l[2 * j + 1] * l[2 * j + 1] + l[2 * j] * l[2 * j]) + acc;
                spec[3 * nbt + b] = cnt < 1 ? 0.0 : fin(acc, cnt);
            }
            if (fl & 0x11) {
                double acc = 0.0;
                for (int j = 0; j < cnt; ++j)
                    acc = std::sqrt(r[2 * j + 1] * r[2 * j + 1] + r[2 * j] * r[2 * j]) + acc;
                spec[4 * nbt + b] = cnt < 1 ? 0.0 : fin(acc, cnt);
            }
            if (fl & 1) spec[b] = (spec[4 * nbt + b] + spec[3 * nbt + b]) * 0.5;
        }
    } else {
        for (int b = 0; b < nbt; ++b) {
            const int cnt = sub[b];
            const double* l = bl + b * 16;
            double v = 0.0;
            if (cnt > 0) {
                double acc = 0.0;
                for (int j = 0; j < cnt; ++j)
                    acc = std::sqrt(l[2 * j + 1] * l[2 * j + 1] + l[2 * j] * l[2 * j]) + acc;
                acc = acc / (double)cnt;
                v = acc <= 1.0 ? acc : 1.0;
            }
            for (int a = 0; a < 5; ++a) spec[a * nbt + b] = v;
        }
    }
}

// [관찰] 0x1000c3e0 / 0x1000c510: 안정 정렬 (오름차순, idx 동반)
void insertSort(double* a, int32_t* idx, int n) {
    for (int i = 1; i < n; ++i) {
        const double v = a[i];
        if (!(v < a[i - 1])) continue;
        const int32_t t = idx[i];
        int j = i;
        do {
            a[j] = a[j - 1];
            idx[j] = idx[j - 1];
            --j;
        } while (j >= 1 && v < a[j - 1]);
        a[j] = v;
        idx[j] = t;
    }
}

void mergeSort(double* a, int32_t* idx, int n) {
    if (n < 0x21) { insertSort(a, idx, n); return; }
    const int h = n >> 1, r = n - h;
    mergeSort(a, idx, h);
    mergeSort(a + h, idx + h, r);
    std::vector<double> ta(n);
    std::vector<int32_t> ti(n);
    int i = 0, j = 0, o = 0;
    while (i < h && j < r) {
        if (a[h + j] < a[i]) { ta[o] = a[h + j]; ti[o++] = idx[h + j]; ++j; }
        else { ta[o] = a[i]; ti[o++] = idx[i]; ++i; }
    }
    while (i < h) { ta[o] = a[i]; ti[o++] = idx[i]; ++i; }
    while (j < r) { ta[o] = a[h + j]; ti[o++] = idx[h + j]; ++j; }
    std::memcpy(a, ta.data(), n * sizeof(double));
    std::memcpy(idx, ti.data(), n * sizeof(int32_t));
}

// [관찰] 0x10004200: 고조파 빗 커널로 후보 점수 → 최고 빈, 배음 판정
void coarsePick(const double* spec, int low, int nb, int width, int bps,
                int* outBin, int* outHarm, int hint) {
    std::vector<double> p(nb);
    double M = 0.0;
    for (int i = 0; i < nb; ++i) {
        p[i] = spec[i * bps + bps / 2];
        M = std::max(p[i], M);
    }
    const double thr = M * 0.01;   // [관찰] 0x10052d38
    for (int i = 0; i < nb; ++i)
        if (thr > p[i]) p[i] = 0.0;
    double K[128];
    HarmonicKernel(K);
    std::vector<double> score(std::max(width, 0));
    std::vector<int32_t> idx(std::max(width, 0));
    for (int o = 0; o < width; ++o) {
        double acc = 0.0;
        for (int i = 0; i < nb; ++i) {
            const unsigned d = (unsigned)(36 - o + i);
            if (d <= 72) acc += p[i] * K[64 - o + i];
        }
        score[width - 1 - o] = acc;
    }
    for (int k = 0; k < width; ++k) idx[k] = width - 1 - k;
    if (hint != -1) {
        for (int t = 0; t < width; ++t)
            if (t < hint - 2 || t > hint + 2) score[width - 1 - t] = -M;
    }
    mergeSort(score.data(), idx.data(), width);
    const int bin = width > 0 ? idx[width - 1] : 0;
    *outBin = bin;
    double a0 = p[bin];
    double a2 = bin + 12 < nb ? p[bin + 12] : 0.0;
    double a3 = bin + 19 < nb ? p[bin + 19] : 0.0;
    double a4 = bin + 24 < nb ? p[bin + 24] : 0.0;
    const int note = bin + low;
    // [관찰] 0xe10 / 0x12c0 비교. MIDI 번호라 앞 분기만 탄다 (원본 그대로)
    if (note < 0xe10) { a2 *= 4.0; a3 *= 4.0; a4 *= 8.0; }
    else if (note < 0x12c0) { a4 *= 4.0; a2 = a2 + a2; a3 = a3 + a3; }
    int h = 1;
    double best = a0;
    if (a2 > best) { h = 2; best = a2; }
    if (a3 > best) { h = 3; best = a3; }
    if (a4 > best) { h = 4; }
    *outHarm = h;
}

// [관찰] 0x100047b0: 시간 영역 AMDF(5주기 지연)로 ±2 cent 보정, 정규화 상관 → conf
int amdfRefine(const OctSet& s, int c, const Cfg& cf, int frame, double* conf, double a4) {
    const int n = cf.nSamples;
    const double* x = s.lv[0].data();
    const double F = crt::pow(2.0, (double)(c - 6900) * kInv1200) * a4;
    const double w5 = (double)cf.fs * 5.0;
    int len = (int)(w5 / F);
    const int center = frameCenter(frame, cf);
    const int st = std::max(center - len, 0);
    int best = 2;
    double minv = 0.0;
    for (int j = 0; j < 5; ++j) {
        const double fj = crt::pow(2.0, (double)(c - 2 + j - 6900) * kInv1200) * a4;
        const double lagd = w5 / fj;
        const int lag = (int)lagd;
        const double fr = lagd - (double)lag;
        if (n < st + lag + 1 + len) len = n - lag - st - 1;
        double sum = 0.0;
        for (int i = 0; i < len; ++i)
            sum = sum + std::fabs((x[st + lag + i] * (1.0 - fr) + x[st + lag + i + 1] * fr) - x[st + i]);
        if (j == 0 || sum < minv) { best = j; minv = sum; }
    }
    const double fb = crt::pow(2.0, (double)(c - 2 + best - 6900) * kInv1200) * a4;
    const double T = (double)cf.fs / fb;
    const int lag = (int)T;
    const double fr = T - (double)lag;
    int l2 = (int)(((double)cf.fs + (double)cf.fs) / F);
    const int s2 = std::max(center - (l2 * 2) / 3, 0);
    if (n < l2 + 1 + s2 + lag) l2 = n - s2 - lag - 1;
    double sxy = 0.0, sxx = 0.0, syy = 0.0;
    for (int i = 0; i < l2; ++i) {
        const double y = x[s2 + lag + i] * (1.0 - fr) + x[s2 + lag + i + 1] * fr;
        const double v = x[s2 + i];
        sxx = sxx + v * v;
        syy = syy + y * y;
        sxy = y * v + sxy;
    }
    const double den = std::sqrt(syy * sxx);
    double r = 0.0;
    if (den != 0.0) {
        const double q = sxy / den;
        if (q >= 0.0) r = q <= 1.0 ? q : 1.0;
    }
    *conf = r;
    return c - 2 + best;
}

// [관찰] 0x10004ae0: 1.25주기(최소 1프레임) 구간의 (max-min)/2
double amplitude(const OctSet& s, int pit, const Cfg& cf, int frame, double a4) {
    const int fs = cf.fs;
    const int n = cf.nSamples;
    const double* x = s.lv[0].data();
    const int minLen = (fs - 1 + cf.fps) / cf.fps;
    const double f = crt::pow(2.0, (double)(pit - 6900) * kInv1200) * a4;
    int len = (int)((double)fs * 1.25 / f);
    if (len <= minLen) len = minLen;
    int st = (int)((double)frame * (double)fs / (double)cf.fps) - len / 2 + cf.offset;
    if (st < 0) st = 0; else if (st > n) st = n;
    int en = len + st;
    if (en < 0) en = 0; else if (en > n) en = n;
    double mx = -1.0, mn = 1.0;
    for (int i = st; i < en; ++i) {
        const double v = x[i];
        if (v > mx) mx = v;
        if (v < mn) mn = v;
    }
    return (mx - mn) * 0.5;
}

// [관찰] 0x10004c70: 한 신호 집합의 피치 결정
void pitchOne(Rec& rec, const double* spec, const Cfg& cf, const OctSet& s, int frame, double a4) {
    int pit;
    if (cf.skip == 0) {
        int hint = -1;
        if (rec.pit[0] != 0) {
            hint = (rec.pit[0] + 50) / 100 - cf.low;
            if (hint < 0 || hint >= cf.nb) hint = -1;
        }
        int bin = 0, harm = 1;
        coarsePick(spec, cf.low, cf.nb, cf.width, cf.bps, &bin, &harm, hint);
        int c = (bin + cf.low) * 100;
        if (harm == 2) c += 1200;
        else if (harm == 3) c += 1902;
        else if (harm == 4) c += 2400;
        const double f0 = crt::pow(2.0, (double)(c - 6900) * kInv1200) * a4;
        const int k = pickOctave(cf.fs, cf.octThr, f0);
        const int nk = cf.nSamples >> k;
        const double* xk = s.lv[k].data();
        const double fsd = (double)cf.fs / (double)(1 << k);
        const int pos = frameCenter(frame, cf) >> k;
        int step = 25;
        for (int pass = 0; pass < 3; ++pass) {
            int best = 2;
            double mx = 0.0;
            int e = c - (step * 2 + 6900);
            for (int j = 0; j < 5; ++j, e += step) {
                const double fj = crt::pow(2.0, (double)e * kInv1200) * a4;
                double re, im;
                segDft(xk, nk, pos, fsd, fj, re, im);
                const double m = re * re + im * im;
                if (m > mx) { mx = m; best = j; }
            }
            c += (best - 2) * step;
            step /= 5;
        }
        if (harm == 2) c -= 1200;
        else if (harm == 3) c -= 1902;
        else if (harm == 4) c -= 2400;
        pit = amdfRefine(s, c, cf, frame, &rec.conf, a4);
    } else {
        pit = 6000;
    }
    rec.pit[0] = pit;
    rec.amp = amplitude(s, pit, cf, frame, a4);
    rec.ampConf = cf.skip == 0 ? rec.amp * rec.conf : rec.amp;
    rec.pit[1] = rec.pit[2] = rec.pit[3] = pit;
}

// [관찰] 0x10004f60
void pitchFrame(Rec* r, const double* spec, const Cfg& cf, const OctSet sets[4], int frame, double a4) {
    const int nbt = cf.nb * cf.bps;
    const unsigned fl = (unsigned)cf.flags;
    if (!cf.doPitch) return;
    if (fl & 2) pitchOne(r[1], spec + nbt, cf, sets[0], frame, a4);
    if (fl & 5) pitchOne(r[2], spec + 2 * nbt, cf, sets[1], frame, a4);
    if (fl & 8) pitchOne(r[3], spec + 3 * nbt, cf, sets[2], frame, a4);
    if (fl & 0x10) pitchOne(r[4], spec + 4 * nbt, cf, sets[3], frame, a4);
    if (fl & 1) {
        r[0] = r[2];
        const double al = amplitude(sets[2], r[0].pit[0], cf, frame, a4);
        const double ar = amplitude(sets[3], r[0].pit[0], cf, frame, a4);
        r[0].amp = ar <= al ? al : ar;
    }
}

} // namespace

const double* SinTable() { std::call_once(g_tblOnce, buildTables); return g_sin; }
const double* WinTable() { std::call_once(g_tblOnce, buildTables); return g_win; }

// [관찰] 0x10004020: d=1..8, n=1..32 배음/부배음 빗. 중심 64, 12·log2(n/d) 위치에 선형 보간
void HarmonicKernel(double K[128]) {
    std::fill(K, K + 128, 0.0);
    const double ln2 = crt::log(2.0);
    for (int d = 1; d <= 8; ++d) {
        for (int n = 1; n <= 32; ++n) {
            double w = 1.0 / (double)(n * d);
            if (d == 1) w = std::sqrt(w);
            const double pos = crt::log((double)n / (double)d) / ln2 * 12.0;
            const int e = (int)pos;
            if (pos >= 0.0) {
                const double a = std::fabs((double)e + 1.0 - pos);
                const double b = 1.0 - a;
                if (d == 1) { K[65 + e] = K[65 + e] + b * w; K[64 + e] = K[64 + e] + a * w; }
                else        { K[65 + e] = K[65 + e] - b * w; K[64 + e] = K[64 + e] - a * w; }
            } else {
                const double a = std::fabs((double)e - 1.0 - pos);
                const double b = 1.0 - a;
                if (d == 1) { K[63 + e] = b * w + K[63 + e]; K[64 + e] = K[64 + e] + a * w; }
                else        { K[63 + e] = K[63 + e] - b * w; K[64 + e] = K[64 + e] - a * w; }
            }
        }
    }
    std::fill(K + 101, K + 128, 0.0);
}

// [관찰] 0x100056c0 → 0x10005320 → 워커 0x10005110
void AnalyzeFrames(const double* stereo, double* specOut, Rec* recs, const Cfg& cf, int nThreads) {
    SinTable();
    const double a4 = 440.0;
    const int nbt = cf.nb * cf.bps;
    const int nf = cf.nFrames;
    if (nf < 1) return;
    std::vector<double> spec((size_t)nbt * 5 * nf, 0.0);
    std::vector<Rec> rr((size_t)nf * 5);
    std::memset(rr.data(), 0, rr.size() * sizeof(Rec));
    for (int i = 0; i < nf; ++i) rr[(size_t)i * 5 + 2].pit[0] = recs[i].pit[0];

    OctSet sets[4];
    prepare(stereo, cf, sets);

    // [관찰] 0x10005320: 빈마다 서브프레임 수 = (2·hop / N17 + 1), 1..8
    std::vector<int> sub(nbt);
    for (int i = 0; i < nbt; ++i) {
        const double f = binFreq(i, cf, a4);
        if (f + f <= (double)cf.fs) {
            const int hop = cf.fs / cf.fps;
            int v = (int)(((double)hop + (double)hop) / (double)(int)((double)cf.fs * 17.0 / f + 0.5) + 1.0);
            sub[i] = v < 1 ? 1 : (v > 8 ? 8 : v);
        } else {
            sub[i] = 0;
        }
    }

    int nt = std::max(1, std::min(8, nThreads));
    auto worker = [&](int tid) {
        std::vector<double> bl((size_t)nbt * 16), br((size_t)nbt * 16);
        for (int fr = tid; fr < nf; fr += nt) {
            double* sp = spec.data() + (size_t)nbt * fr * 5;
            if (cf.skip == 0) {
                binsDft(sets[2], bl.data(), sub.data(), cf, fr, a4);
                if (cf.channels == 2) binsDft(sets[3], br.data(), sub.data(), cf, fr, a4);
                combine(sp, bl.data(), br.data(), sub.data(), cf);
            }
            if (cf.doPitch) pitchFrame(&rr[(size_t)fr * 5], sp, cf, sets, fr, a4);
        }
    };
    if (nt == 1) worker(0);
    else {
        std::vector<std::thread> th;
        for (int t = 0; t < nt; ++t) th.emplace_back(worker, t);
        for (auto& t : th) t.join();
    }
    for (int i = 0; i < nf; ++i) {
        std::memcpy(specOut + (size_t)i * nbt, spec.data() + (size_t)i * nbt * 5, nbt * sizeof(double));
        recs[i] = rr[(size_t)i * 5];
    }
}

// [관찰] 0x10035a50
void VoiceDio(const double* stereo, int32_t* out, int fs, int low, int width,
              int count, int fps, int startSample) {
    if (count <= 0) return;
    const double period = (double)(1000 / fps);
    double floorHz = crt::pow(2.0, ((double)low - 69.0) * kInv12) * 440.0;
    const double ceilHz = crt::pow(2.0, ((double)(low + width) - 69.0) * kInv12) * 440.0;
    if (floorHz < 71.0) floorHz = 71.0;
    const int len = (fs * count) / fps + (fs * 200) / 1000;
    const int s0 = startSample - (fs * 100) / 1000;
    std::vector<double> x(len);
    for (int i = 0; i < len; ++i) x[i] = (stereo[2 * (s0 + i)] + stereo[2 * (s0 + i) + 1]) * 0.5;
    const int f0n = 1 - (int)(((double)len * -1000.0) / (double)fs / period);
    std::vector<double> tp(f0n), f0(f0n), rf(f0n);
    DioOption opt;
    InitializeDioOption(&opt);
    opt.f0_floor = floorHz;
    opt.f0_ceil = ceilHz;
    opt.channels_in_octave = 2.0;
    opt.frame_period = period;
    opt.speed = 1;
    opt.allowed_range = 0.2;   // [관찰] 0x10052e00
    Dio(x.data(), len, fs, &opt, tp.data(), f0.data());
    StoneMask(x.data(), len, fs, tp.data(), f0.data(), f0n, rf.data());
    const double ln2f = (double)(float)crt::log(2.0);   // [관찰] float로 한 번 반올림
    const int ofs = (fps * 100) / 1000;
    for (int k = 0; k < count; ++k) {
        const int i = k + ofs;
        int32_t v = 0;
        if (i < f0n && f0[i] >= floorHz * 0.5) {
            const double t = crt::log(rf[i] / 440.0) * 1200.0 / ln2f + 6900.0 + 0.5;
            v = std::isfinite(t) && t > -2147483648.0 && t < 2147483648.0 ? (int32_t)t : INT32_MIN;
        }
        out[k] = v;
    }
}

// CreateItemAnalyze 0x100202e0 (800프레임 청크) + CreateItemTerm 0x10020be0 후처리
void AnalyzeItem(Item& it, int analyzeMode, int skip) {
    ItemHeader& h = it.hdr;
    const int fs = h.sampFreq;
    const int total = h.orgSample;
    const int nF = h.nCtrlPnt;
    const int low = h.pitchLow;
    const int width = h.pitchWidth;
    const int nb = width + 12;
    // 원본처럼 코어 수에 따라 DIO 구간을 나눈다 (min(8, 코어 수)) → 결과가 기계의 코어 수에 따라 조금 달라진다.
    // VSLIB_ANALYZE_CPUS로 고정할 수 있다 (원본 비교: 기준 데이터를 만든 PC = 6).
    int ncpu = (int)std::max(1u, std::thread::hardware_concurrency());
    if (const char* e = std::getenv("VSLIB_ANALYZE_CPUS")) { const int v = std::atoi(e); if (v > 0) ncpu = v; }

    std::vector<double> spec((size_t)nb * 801, 0.0);   // [관찰] (width+12)×0x321
    std::vector<Rec> recs(800);
    std::vector<double> buf;
    for (int chunk = 0;; ++chunk) {
        const int fStart = chunk * 800;
        const int sStart = chunk * 4 * fs;
        const int cLen = sStart + 4 * fs <= total ? 4 * fs : total - sStart;
        const int nfc = fStart + 800 > nF ? nF - fStart : 800;
        // [관찰] 0x1000e060: [sStart - fs, sStart + cLen + fs) 를 0으로 채워 읽는다
        const int bLen = cLen + 2 * fs;
        buf.assign((size_t)bLen * 2, 0.0);
        for (int i = 0; i < bLen; ++i) {
            const int s = sStart - fs + i;
            if (s >= 0 && s < total) { buf[2 * i] = it.wave[2 * (size_t)s]; buf[2 * i + 1] = it.wave[2 * (size_t)s + 1]; }
        }
        for (Rec& r : recs) r.pit[0] = 0;   // 기존 아이템 힌트는 없음 (새 아이템)

        Cfg cf{bLen, fs, 0x40, 2, 1, 1, 32, low, nb, width, 1, nfc, kFramesPerSecond, fs, skip};
        AnalyzeFrames(buf.data(), spec.data() + nb, recs.data(), cf, ncpu);

        std::vector<int32_t> voice(std::max(nfc, 0), 0);
        bool loud = false;
        for (int i = 0; i < nfc; ++i) if (recs[i].amp > 0.001) { loud = true; break; }   // [관찰] 0x10052cd0
        if (loud && (analyzeMode == 0 || analyzeMode == 2)) {
            // [관찰] 스레드 수 min(8, ncpu), 스레드당 ceil(nfc / nthr) 프레임, 각자 DIO
            int nthr = ncpu, per = nfc;
            if (nthr > 8) { nthr = 8; per = nfc / 8 + (nfc % 8 != 0); }
            else if (nthr < 1) nthr = 1;
            else per = nfc / nthr + (nfc % nthr != 0);
            std::vector<std::thread> th;
            int remain = nfc, done = 0;
            for (int t = 0; t < nthr; ++t) {
                const int cnt = per > remain ? remain : per;
                const int start = (int)(((int64_t)t * per * fs) / 200) + fs;
                int32_t* o = voice.data() + done;
                // analyzeMode 0(0x10035520, Harvest 계열)은 아직 이식하지 않아 DIO로 대신한다
                if (cnt > 0) th.emplace_back([=, &buf] { VoiceDio(buf.data(), o, fs, low, width, cnt, 200, start); });
                done += per;
                remain -= per;
            }
            for (auto& t : th) t.join();
        }

        int acc = 0;
        for (int f = 0; f < nfc; ++f, acc += fs) {
            CtrlPnt& c = it.ctrl[fStart + f];
            const double* cur = spec.data() + (size_t)nb * (f + 1);
            const double* prv = spec.data() + (size_t)nb * f;
            double flux = 0.0;
            for (int i = 0; i < nb; ++i) {
                const double d = cur[i] - prv[i];
                if (d > 0.0) flux += d;
            }
            const Rec& r = recs[f];
            for (int k = 0; k < 4; ++k) c.pitAnalyze[k] = (int16_t)r.pit[k];
            c.dynOrg = r.amp;
            c.sdyn = r.ampConf;
            c.dsdyn = flux;
            c._50 = (int16_t)(int32_t)(r.conf * 10000.0);
            if (analyzeMode == 0 || analyzeMode == 2) {
                c.pitAnalyze[0] = (int16_t)voice[f];
                if (c.pitAnalyze[0] == 0) { c.sdyn = 0.0; c._50 = 0; }
            }
            const int s0 = acc / 200 + fs;
            const int s1 = (acc + fs) / 200 + fs;
            double lmax = buf[2 * s0], rmax = buf[2 * s0 + 1];
            double lmin = lmax, rmin = rmax;
            for (int s = s0 + 1; s < s1; ++s) {
                const double l = buf[2 * s], rr = buf[2 * s + 1];
                if (l > lmax) lmax = l; else lmin = std::min(l, lmin);
                if (rr > rmax) rmax = rr; else rmin = std::min(rr, rmin);
            }
            c.wave[0] = (int16_t)(int32_t)(lmax * 16384.0);
            c.wave[1] = (int16_t)(int32_t)(lmin * 16384.0);
            c.wave[2] = (int16_t)(int32_t)(rmax * 16384.0);
            c.wave[3] = (int16_t)(int32_t)(rmin * 16384.0);
        }
        if (nb > 0 && nfc > 0) std::memmove(spec.data(), spec.data() + (size_t)nb * nfc, nb * sizeof(double));
        if (fStart + nfc >= nF) break;
    }

    std::vector<CtrlPnt>& C = it.ctrl;
    const int n = nF;
    // [관찰] 0x1001eb70: dsdyn을 최대값으로 정규화
    {
        double m = 0.0;
        for (int i = 0; i < n; ++i) m = C[i].dsdyn <= m ? m : C[i].dsdyn;
        if (m != 0.0) {
            const double inv = 1.0 / m;
            for (int i = 0; i < n; ++i) C[i].dsdyn = C[i].dsdyn * inv;
        }
    }
    // [관찰] 0x1001ed50: dynOrg 5점 가중 평활 2회 (가중치 |j-i|/2, 결과를 [a, 1.5a]로 묶음), sdyn 비례 보정
    {
        std::vector<double> a(n), b(n);
        for (int i = 0; i < n; ++i) a[i] = C[i].dynOrg;
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < n; ++i) {
                const int lo = std::max(i - 2, 0), hi = std::min(i + 2, n - 1);
                double s = 0.0, sw = 0.0;
                for (int j = lo; j <= hi; ++j) {
                    const double w = (double)std::abs(j - i) * 0.5;
                    sw = sw + w;
                    s = s + w * a[j];
                }
                const double o = s / sw;
                double v = o;
                const double x = a[i];
                if (x > o) v = x;
                else if (o > x * 1.5) v = x * 1.5;
                b[i] = v;
            }
            a = b;
        }
        for (int i = 0; i < n; ++i) {
            const double d = C[i].dynOrg;
            if (d != 0.0) {
                double v = (a[i] / d) * C[i].sdyn;
                C[i].sdyn = v > 1.0 ? 1.0 : v;
            }
            C[i].dynOrg = a[i];
        }
    }
    // [관찰] 0x1001fc10: 무성 판정 (모드 0/2). skip이면 전부 무성
    if (skip == 0) {
        if (analyzeMode == 0 || analyzeMode == 2) {
            for (int i = 0; i < n; ++i) C[i].fixOrg = C[i].pitAnalyze[0] == 0;
            double M = 0.0;
            for (int i = 0; i < n; ++i) M = std::max(C[i].dynOrg, M);
            const double t1 = crt::pow(10.0, -2.0) * M;   // [관찰] 0x10053130
            const double t2 = crt::pow(10.0, -2.4) * M;   // [관찰] 0x10053148
            const double t3 = crt::pow(10.0, -1.6) * M;   // [관찰] 0x10053108
            bool on = false;
            for (int i = 0; i < n; ++i) {
                const double v = C[i].dynOrg;
                if (!on) { if (v > t1) on = true; else C[i].fixOrg = 1; }
                else if (t2 > v) { on = false; C[i].fixOrg = 1; }
            }
            on = false;
            int st = 0;
            for (int i = 0; i < n; ++i) {
                const int16_t fl = C[i].fixOrg;
                if (!on) {
                    if (fl == 0) { on = true; st = i; }
                } else if (fl == 1) {
                    on = false;
                    double m = 0.0;
                    for (int j = st; j < i; ++j) m = std::max(C[j].dynOrg, m);
                    if ((t3 > m || i - st <= 5) && st < i)
                        for (int j = st; j < i; ++j) C[j].fixOrg = 1;
                }
            }
        }
        // analyzeMode 1 (AnalyzeFixFlg)은 미구현
    } else {
        for (int i = 0; i < n; ++i) C[i].fixOrg = 1;
    }
    // [관찰] CreateItemTerm 마지막 루프
    for (CtrlPnt& r : C) {
        r.fixEdit = r.fixOrg;
        r.pitOrg = r.pitAnalyze[0];
        r.pitEdit = r.pitAnalyze[0];
        r.frm = 0;
        r.dynEdit = r.dynOrg;
        r.vol = 1.0;
        r.pan = 0.0;
    }
}

} // namespace ana
} // namespace vslib
