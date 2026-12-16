// vslib 내장 합성기 (GetSndData 계열) 이식.
#include "vslib.h"

#include "builtin_synth.h"
#include "msvc_math.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>

namespace vslib {

// ===========================================================================
// [관찰] 0x10026050 제어점 게인·팬·페이드 (GetSndData 후단). asm 순서 그대로.
// ===========================================================================
namespace {

double editToOrgSlope(const Item& it, double t, int* seg, double* slope);

struct FrameGain { double l = 0, r = 0; bool silent = true; };

FrameGain frameGain(const Item& it, int f) {
    const int nf = (int)it.ctrl.size();
    int k = f < 0 ? 0 : f;
    if (k >= nf) k = nf - 1;
    const CtrlPnt& cp = it.ctrl[(size_t)k];
    FrameGain g;
    if (cp.dynOrg == 0.0) return g;
    double v = cp.dynEdit / cp.dynOrg;
    if (it.hdr.synthMode == 8) {
        const int c = cp.clearness;
        if (c <= 0) v = 0.0;
        else if (c < 10000) v = v * ((double)c * 0.0001);
    }
    double pan = (-1.0 > cp.pan) ? -1.0 : cp.pan;
    v = v * cp.vol;
    pan = (1.0 < pan) ? 1.0 : pan;
    g.l = v;
    g.r = v;
    if (0.0 > pan) g.r = (pan + 1.0) * v;
    else if (pan > 0.0) g.l = v * (1.0 - pan);
    g.silent = false;
    return g;
}

} // namespace

void ApplyBuiltinControlGain(const Item& item, double* stereo, int32_t samplePos, int32_t count) {
    if (!stereo || count <= 0 || item.ctrl.empty() || item.time.size() < 2 ||
        item.hdr.sampFreq <= 0 || item.hdr.ctrlPntPs <= 0) return;
    const double fs = (double)item.hdr.sampFreq;
    const double cps = (double)item.hdr.ctrlPntPs;
    const int edLen = (int)item.time.back().edt;
    int seg = 0;
    const double org0 = editToOrgSlope(item, (double)samplePos, &seg, nullptr);
    int f = (int)(cps * org0 / fs);
    const double org1 = editToOrgSlope(item, (double)(count + samplePos), &seg, nullptr);
    const int fEnd = (int)(cps * org1 / fs) + 1;
    for (; f <= fEnd; ++f) {
        const double oa = fs * (double)f / cps;
        const int ea = (int)item.orgToEdit(oa, &seg);
        const double ob = fs * (double)(f + 1) / cps;
        const int eb = (int)item.orgToEdit(ob, &seg);
        FrameGain a = frameGain(item, f), b = frameGain(item, f + 1);
        // [관찰] 페이드는 원본(org) 위치로 판정한다 (편집 길이와 비교해도 org 위치를 쓴다)
        if (item.hdr.fadeInSamples > 0) {
            const double fi = (double)item.hdr.fadeInSamples;
            if (fi > oa) { const double s = oa / fi; a.r *= s; a.l *= s; }
            if (fi > ob) { const double s = ob / fi; b.r *= s; b.l *= s; }
        }
        if (item.hdr.fadeOutSamples > 0) {
            const double el = (double)edLen;
            const double fo = (double)item.hdr.fadeOutSamples;
            const double da = el - oa;
            if (fo > da) { const double s = da / fo; a.r *= s; a.l *= s; }
            const double db = el - ob;
            if (fo > db) { const double s = db / fo; b.r *= s; b.l *= s; }
        }
        double dl = 0.0, dr = 0.0;
        if (!b.silent) {
            if (!a.silent) { dl = b.l - a.l; dr = b.r - a.r; }
            else { a.l = b.l; a.r = b.r; }
        }
        const int ra = ea - samplePos, rb = eb - samplePos;
        int s0 = ra < 0 ? 0 : ra, s1 = rb < 0 ? 0 : rb;
        if (s0 > count) s0 = count;
        if (s1 > count) s1 = count;
        const double inv = 1.0 / (double)(rb - ra);
        for (int s = s0; s < s1; ++s) {
            const double t = (double)(s - ra) * inv;
            stereo[(size_t)s * 2 + 1] = (t * dr + a.r) * stereo[(size_t)s * 2 + 1];
            stereo[(size_t)s * 2] = (t * dl + a.l) * stereo[(size_t)s * 2];
        }
    }
}

// ===========================================================================
// 합성 코어 [관찰] GetSndData 0x10029a20 → 0x10029340 (프레임 구동)
//   → 0x100273f0/0x10026490 (시간영역 피치 변환) → 0x100274c0/0x10028740 (스펙트럼 보정)
// ===========================================================================
namespace {

// 원음 (스테레오 double, 범위 밖 0) [관찰] 0x1000e060 double 출력
inline double waveAt(const Item& it, long long i, int ch) {
    if (i < 0 || (size_t)(i * 2 + 1) >= it.wave.size()) return 0.0;
    return it.wave[(size_t)i * 2 + ch];
}
// [관찰] 0x1000e060 정수 출력: (int)((R + L) * 16384.0)
inline int waveInt(const Item& it, long long i) {
    return (int)((waveAt(it, i, 1) + waveAt(it, i, 0)) * 16384.0);
}

// [관찰] 0x10025890 편집→원본 위치. slope = 구간 edt 변화 / org 변화.
double editToOrgSlope(const Item& it, double t, int* seg, double* slope) {
    return it.editToOrg(t, seg, slope);   // [관찰] 0x10025890 (synthMode 4 리듬 분기 포함)
}

void initState(Item& it) {     // [관찰] 0x1001feb0
    auto st = std::make_unique<BuiltinState>();
    const int fs = it.hdr.sampFreq;
    st->tail.assign((size_t)fs * 2, 0.0);
    int N = 0x400;
    const int lim = fs / 16;   // (fs + (fs>>31 & 15)) >> 4
    for (int k = 0; k < 5 && N < lim; ++k) N += N;
    st->N = N;
    st->in.assign((size_t)N * 2, 0.0);
    st->ring.assign((size_t)N * 2, 0.0);
    st->inStart = st->ringStart = -N;
    st->win.resize(N);
    const double step = 6.283185307179586 / (double)N;
    double ph = 0.0;
    for (int i = 0; i < N; ++i) {           // 위상은 누적 덧셈
        st->win[i] = 0.5 - crt::cos(ph) * 0.5;
        ph = step + ph;
    }
    const int half = N / 2;
    st->bark.assign((size_t)half + 1, 0.0);
    if (half >= 1) {
        const double l100 = crt::log(100.0);
        const double den = (double)(float)crt::log(10.0) * 0.2;
        for (int k = 1; k <= half; ++k)
            st->bark[k] = (crt::log((double)fs * ((double)k / (double)N)) - l100) / den + 3.0;
    }
    st->ip.assign((size_t)(int)std::sqrt((double)N) + 2, 0);
    st->w.assign((size_t)half, 0.0);
    st->scratch.assign((size_t)std::max(fs, 1), 0);
    it.builtin = std::move(st);
}

// [관찰] 0x10025c60 해닝 그레인 하나를 buf[dst..]에 더한다
void addGrain(const Item& it, double* buf, double a, double fr, double w, double src, double dst) {
    int len = (int)(a + a);
    const int di = (int)dst;
    double* out = buf + (size_t)di * 2;
    const int si = (int)src;
    const double dfrac = dst - (double)di;
    const double sfrac = src - (double)si;
    const double step = 6.283185307179586 / (double)len;
    if (dfrac > 0.0) --len;
    for (int i = 0; i < len; ++i) {
        const double t = (double)i - dfrac;
        const double c = crt::cos(t * step);
        const double x = t * fr + sfrac;
        const int j = (int)x;
        const double win = (0.5 - c * 0.5) * w;
        const double f = (x - (double)j) * win;
        const double g = win - f;
        const long long s0 = (long long)si + j, s1 = s0 + 1;
        out[0] = (f * waveAt(it, s1, 0) + g * waveAt(it, s0, 0)) + out[0];
        out[1] = (f * waveAt(it, s1, 1) + g * waveAt(it, s0, 1)) + out[1];
        out += 2;
    }
}

// [관찰] 0x10025df0 AMDF로 ref의 len 샘플과 가장 닮은 위치를 center±radius에서 찾는다
double amdf(const Item& it, int center, int radius, int len, int* tmpl, double ref) {
    const int ri = (int)ref;
    for (int i = 0; i < len; ++i) tmpl[i] = waveInt(it, (long long)ri + i);
    const int start = center - radius;
    double bestPos = (double)center;
    uint32_t best = (uint32_t)len << 16;
    for (int j = 0; j < radius * 2; ++j) {
        uint32_t sum = 0;
        for (int i = 0; i < len; ++i) {
            const int32_t d = (int32_t)((uint32_t)waveInt(it, (long long)start + j + i) - (uint32_t)tmpl[i]);
            const int32_t m = d >> 31;
            sum += (uint32_t)((d ^ m) - m);
        }
        if (sum < best) bestPos = (double)(j + start);
        if (!(sum >= best)) best = sum;
    }
    return (ref - (double)ri) + bestPos;
}

inline const CtrlPnt& cpAt(const Item& it, int k) {
    static const CtrlPnt zero{};
    return (k >= 0 && k < (int)it.ctrl.size()) ? it.ctrl[(size_t)k] : zero;
}

// [관찰] 0x10026490 편집 위치 [start, start+count)의 피치 변환 파형 (스테레오)
void timeDomain(Item& it, double* out, int start, int count) {
    BuiltinState& st = *it.builtin;
    const int fs = it.hdr.sampFreq;
    const int cps = it.hdr.ctrlPntPs;
    const int nf = (int)it.ctrl.size();

    bool fast = true;
    for (const TimeCtrl& t : it.time) if (!(t.edt == t.org)) { fast = false; break; }
    if (fast)
        for (const CtrlPnt& c : it.ctrl)
            if (c.pitEdit != c.pitOrg || c.frm != 0) { fast = false; break; }
    if (fast) {   // 원음 그대로 (fs/4씩 읽음)
        for (int s = 0; s < count; ++s) {
            out[2 * s] = waveAt(it, (long long)start + s, 0);
            out[2 * s + 1] = waveAt(it, (long long)start + s, 1);
        }
        return;
    }

    std::vector<double> buf(((size_t)fs + count) * 2, 0.0);
    int* tmpl = st.scratch.data();
    double carry = 0, epoch = 0, prevP = 0, grainVar = 0;
    bool cont = false;
    if (st.lastEnd == start && start > 0) {
        carry = st.carry;
        const int m = (int)(carry + st.lastGrain) * 2 + 2;
        if (m > 0) std::copy(st.tail.begin(), st.tail.begin() + m, buf.begin());
        epoch = st.epoch;
        prevP = st.prevPeriod;
        cont = true;
    }

    // 프레임마다 가장 가까운 유성 프레임 (편집 무성 플래그 0 = 유성)
    std::vector<int> near((size_t)nf);
    {
        int last = -1;
        for (int k = 0; k < nf; ++k) {
            int v = k;
            if (it.ctrl[k].fixEdit != 0) v = last;
            last = v;
            near[k] = v;
        }
        int next = -1;
        for (int k = nf - 1; k >= 0; --k) {
            if (it.ctrl[k].fixEdit == 0) { next = k; continue; }
            const int v = near[k];
            if (v == -1) near[k] = next;
            else if (next >= 0 && std::abs(next - k) < std::abs(v - k)) near[k] = next;
        }
    }
    auto nearAt = [&](int k) { return near[(size_t)k]; };

    const int mode = it.hdr.synthMode;
    const double fstart = (double)start;
    int seg = 0;
    while (carry < (double)count) {
        double slope = 0;
        const double org = editToOrgSlope(it, fstart + carry, &seg, &slope);
        const double fpos = (double)cps * org / (double)fs;
        int f0 = (int)fpos;
        const double frac = fpos - (double)f0;
        const double omf = 1.0 - frac;
        int f1 = f0 + 1;
        if (f0 < 0) f0 = 0; else if (f0 >= nf) f0 = nf - 1;
        if (f1 < 0) f1 = 0; else if (f1 >= nf) f1 = nf - 1;
        const int v0 = nearAt(f0), v1 = nearAt(f1);

        double cents;
        if (it.pitchArrayCount == 0) {
            int s0 = 0;
            if (v0 >= 0) s0 = cpAt(it, v0).pitEdit - cpAt(it, v0).pitOrg;
            int s1 = s0;
            if (v1 >= 0) s1 = cpAt(it, v1).pitEdit - cpAt(it, v1).pitOrg;
            cents = (double)s0 * omf + (double)s1 * frac;
        } else {
            // [관찰] VslibSetPitchArray: 편집 위치/한 칸 길이로 배열을 선형 보간
            const int cnt = it.pitchArrayCount;
            const double x = (fstart + carry) / it.pitchArrayStep;
            const int k = (int)x;
            const int ib = (k + 1 < cnt) ? k + 1 : cnt - 1;
            const int ia = (k < cnt) ? k : cnt - 1;
            const double w = (double)(k + 1) - x;
            cents = (double)it.pitchArray[ib] * (1.0 - w) + (double)it.pitchArray[ia] * w;
        }
        double ratio = crt::pow(2.0, cents * 0.0008333333333333334);
        double fr;
        if (mode == 1 || mode == 8) {
            int c0 = 0;
            if (v0 >= 0) c0 = cpAt(it, v0).frm;
            int c1 = c0;
            if (v1 >= 0) c1 = cpAt(it, v1).frm;
            fr = crt::pow(2.0, ((double)c0 * omf + (double)c1 * frac) * 0.0008333333333333334);
        } else {
            fr = ratio;
        }
        if (!(it.hdr.engineFlags & 1) && it.ctrl[f0].fixEdit == 1 &&
            std::abs(near[f0] - f0) >= (cps * 20) / 1000) {
            fr = 1.0;
            ratio = 1.0;
        }
        double hz;
        if (mode != 2 && mode != 4) {
            int p0 = it.ctrl[f0].pitOrg, p1 = it.ctrl[f1].pitOrg;
            if (p0 == 0) p0 = cpAt(it, v0).pitOrg;   // 원본은 v0=-1이면 배열 앞 메모리를 읽는다
            if (p1 == 0) p1 = cpAt(it, nearAt(f1)).pitOrg;
            hz = crt::pow(2.0, (((double)p0 * omf + (double)p1 * frac) - 6900.0) * 0.0008333333333333334) * 440.0;
        } else {
            hz = 25.0 / ratio;
        }
        const double T = (double)fs / hz;
        double Tn = T / ratio;

        if (mode == 0 || mode == 1 || mode == 8) {
            double E;
            if (!cont) {
                E = org;
            } else {
                const double P = prevP;
                E = epoch;
                const double h = P * 0.5;
                const double eOld = E;
                int n = 0;
                while (E - h > org) { E = E - P; ++n; }
                while (org > h + E) { ++n; E = E + P; }
                if (n <= 2) {
                    const int i0 = (int)eOld;
                    const double fo = eOld - (double)i0;
                    const double vOld = (1.0 - fo) * (double)waveInt(it, i0) + (double)waveInt(it, (long long)i0 + 1) * fo;
                    const int i1 = (int)E;
                    const int b0 = waveInt(it, i1), b1 = waveInt(it, (long long)i1 + 1);
                    const double fn = E - (double)i1;
                    const double d = (double)(int32_t)((uint32_t)b1 - (uint32_t)b0);
                    if (d != 0.0) {
                        const double vNew = (1.0 - fn) * (double)b0 + (double)b1 * fn;
                        double c = (vOld - vNew) / d;
                        c = (-0.1 > c) ? -0.1 : c;
                        c = (0.1 < c) ? 0.1 : c;
                        E = E + c;
                    }
                } else {
                    E = amdf(it, (int)org, (int)T / 2 + 1, (int)T, tmpl, eOld + P);
                }
            }
            double wA = 0.0, wB = 1.0, wC = 0.0;
            epoch = E;
            if (ratio * slope > 2.0) {
                if (!(org < E)) {
                    double t = (org - E) / T;
                    t = (1.0 < t) ? 1.0 : t;
                    wC = t;
                    wB = 1.0 - t;
                } else {
                    double t = (E - org) / T;
                    wA = (1.0 < t) ? 1.0 : t;
                    wB = 1.0 - wA;
                }
            }
            const double a = T / fr;
            const double srcB = (Tn - a) * fr + E;
            if (wA > 0.0) addGrain(it, buf.data(), a, fr, wA, srcB - T, carry);
            if (wB > 0.0) addGrain(it, buf.data(), a, fr, wB, srcB, carry);
            if (wC > 0.0) addGrain(it, buf.data(), a, fr, wC, srcB + T, carry);
            grainVar = (a + a) - Tn;
            prevP = T;
        } else if (mode == 4) {
            // [관찰] 리듬 모드: fs/25 샘플마다 time 구간별로 리듬 경계 [lo, hi) 안의 원음을
            // 구간 피치 비율로 다시 읽어(선형 보간) 더한다. 위상 상태(epoch/prevP)는 건드리지 않는다.
            const double step = (double)fs / 25.0;
            const double pos = fstart + carry;
            const int n = (int)it.time.size();
            for (int j = 0; j < n; ++j) {
                const double prev = j != 0 ? it.time[(size_t)j - 1].edt : 0.0;
                const double next = (j == n - 1) ? it.time[(size_t)j].edt : it.time[(size_t)j + 1].edt;
                if (prev == next) continue;
                double lo, hi;
                if (j == 0) { lo = 0.0; hi = it.rhythmAt(0); }
                else {
                    lo = it.rhythmAt(j - 1);
                    hi = (j == n - 1) ? (double)it.hdr.orgSample : it.rhythmAt(j);
                }
                const double o = it.time[(size_t)j].org;
                const double d = it.time[(size_t)j].edt - o;
                int f = (int)(((double)cps * o) / (double)fs);
                if (f < 0) f = 0; else if (f >= nf) f = nf - 1;
                const double r = crt::pow(2.0, (double)(it.ctrl[(size_t)f].pitEdit - it.ctrl[(size_t)f].pitOrg) *
                                                   0.0008333333333333334);
                if (!(((hi - o) / r + o) + d > pos)) continue;
                if (pos + step < ((lo - o) / r + o) + d) continue;
                const int i0 = (int)carry, i1 = (int)(step + carry);
                for (int i = i0; i < i1; ++i) {
                    const double src = (((double)(start + i) - d) - o) * r + o;
                    if (src < lo || !(hi > src)) continue;
                    const int si = (int)src;
                    const double fr2 = src - (double)si;
                    const double om = 1.0 - fr2;
                    double* q = &buf[(size_t)i * 2];
                    q[0] = (fr2 * waveAt(it, (long long)si + 1, 0) + om * waveAt(it, si, 0)) + q[0];
                    q[1] = (fr2 * waveAt(it, (long long)si + 1, 1) + om * waveAt(it, si, 1)) + q[1];
                }
            }
            Tn = step;
            grainVar = step;
        } else {   // mode 2
            double E;
            if (!cont) {
                E = org;
            } else {
                E = prevP + epoch;
                epoch = E;
                const int lim = (fs * 15) / 1000;
                if (!((double)lim >= std::fabs(E - org)))
                    E = amdf(it, (int)org, lim, (int)Tn / 2, tmpl, (double)(int)E);
            }
            epoch = E;
            addGrain(it, buf.data(), Tn, fr, 1.0, E, carry);
            grainVar = Tn;
            prevP = Tn * fr;
        }
        carry = Tn + carry;
        cont = true;
    }

    std::copy(buf.begin(), buf.begin() + (size_t)count * 2, out);
    st.lastEnd = start + count;
    st.carry = carry - (double)count;
    st.epoch = epoch;
    st.lastGrain = grainVar;
    st.prevPeriod = prevP;
    const int m = (int)(st.carry + grainVar) * 2 + 2;
    for (int k = 0; k < m && k < (int)st.tail.size(); ++k) st.tail[k] = buf[(size_t)count * 2 + k];
}

// [관찰] 0x100273f0 범위 밖은 0, 안쪽만 0x10026490
void timeDomainClamped(Item& it, double* out, int start, int count) {
    const int len = it.editSample();
    const int s0 = start < 0 ? 0 : start;
    const int c = start < 0 ? start + count : count;
    int n = (s0 + c <= len) ? c : len - s0;
    int lead = start < 0 ? -start : 0;
    if (n < 0) { n = 0; lead = 0; }
    std::fill(out, out + (size_t)lead * 2, 0.0);
    std::fill(out + (size_t)(lead + n) * 2, out + (size_t)count * 2, 0.0);
    if (n > 0) timeDomain(it, out + (size_t)lead * 2, s0, n);
}

// Ooura fftsg.c rdft (원본은 같은 코드를 인라인했다. ip/w는 아이템 상태를 같이 쓴다)
extern "C" void rdft(int n, int isgn, double* a, int* ip, double* w);

// 2k, 2k+1 칸의 복소 크기 [관찰] 원본은 im² + re² 순서로 더한다
inline double magIR(const double* a, int k) {
    const double re = a[2 * k], im = a[2 * k + 1];
    return std::sqrt(im * im + re * re);
}

// [관찰] 0x100274c0 스펙트럼 포락 보정 (모드 0/1/8). 합성음(sl, sr)의 배음 크기를
// 원음(ol+or)의 배음 크기에 맞추고(모드 1/8), 브레시니스를 더한 뒤 피크를 원음에 맞춘다.
void spectralCorrect(Item& it, double* sl, double* sr, const double* ol, const double* orr, int N, int org) {
    BuiltinState& st = *it.builtin;
    const int fs = it.hdr.sampFreq;
    const int nf = (int)it.ctrl.size();
    int f = (int)((double)it.hdr.ctrlPntPs * (double)org / (double)fs);
    if (!(f < nf)) f = nf - 1;
    const CtrlPnt& cp = it.ctrl[(size_t)f];
    const int frm = cp.frm, po = cp.pitOrg, pe = cp.pitEdit, breath = cp.breathiness;
    const int mode = it.hdr.synthMode;
    if (mode == 1 || mode == 8) {
        if (po == pe && frm == 0 && breath == 0) return;
    } else if (breath == 0) {
        return;
    }
    const double f0o = crt::pow(2.0, (double)(po - 6900) / 1200.0) * 440.0;
    const double f0e = crt::pow(2.0, (double)(pe - 6900) / 1200.0) * 440.0;
    const double fr = crt::pow(2.0, (double)frm / 1200.0);
    const int half = N / 2;

    std::vector<double> A((size_t)N * 2, 0.0);
    double maxOrig = 0.0;
    for (int k = 0; k < N; ++k) {
        const double v = ol[k] + orr[k];
        A[k] = v;
        maxOrig = v > maxOrig ? v : maxOrig;
    }
    rdft(N, 1, A.data(), st.ip.data(), st.w.data());
    double Eo[65] = {}, Es[65] = {}, g[65] = {};
    {
        const double bph = f0o / (double)fs * (double)N;
        for (int c = 1; c <= 64; ++c) {
            const int hi = (int)(((double)c + 0.5) * bph), lo = (int)(((double)c - 0.5) * bph);
            const int h = hi < half + 1 ? hi : half, l = lo < half + 1 ? lo : half;
            double e = 0.0;
            for (int k = l; k < h; ++k) { const double m = magIR(A.data(), k); if (m > e) e = m; }
            Eo[c] = e;
        }
    }
    std::vector<double> B((size_t)N * 2, 0.0), C((size_t)N * 2, 0.0);
    std::copy(sl, sl + N, B.begin());
    rdft(N, 1, B.data(), st.ip.data(), st.w.data());
    std::copy(sr, sr + N, C.begin());
    rdft(N, 1, C.data(), st.ip.data(), st.w.data());
    const double bph2 = f0e / (double)fs * (double)N;
    for (int c = 1; c <= 64; ++c) {
        const int hi = (int)(((double)c + 0.5) * bph2), lo = (int)(((double)c - 0.5) * bph2);
        const int h = hi < half + 1 ? hi : half, l = lo < half + 1 ? lo : half;
        double e = 0.0;
        for (int k = l; k < h; ++k) {
            const double m = magIR(C.data(), k) + std::sqrt(B[2 * k] * B[2 * k] + B[2 * k + 1] * B[2 * k + 1]);
            if (m > e) e = m;
        }
        Es[c] = e;
    }
    for (int c = 1; c <= 64; ++c) {
        g[c] = 1.0;
        if (mode == 1 || mode == 8) {
            int h = c;
            if (c > 2) h = (int)((double)c * f0e / f0o / fr + 0.5);
            if ((unsigned)(h - 1) <= 63u && Es[c] != 0.0) {
                const double r = Eo[h] / Es[c];
                g[c] = r > 4.0 ? 4.0 : ((0.1 > r) ? 0.1 : r);
            }
        }
    }
    const double bf = crt::pow(10.0, (double)breath * 0.0001 * 12.0 / 20.0);
    for (int k = 0; k <= half; ++k) {
        const double x = (double)k / bph2;
        const int i = (int)x, j = i + 1;
        const double wlo = (double)j - x;
        double whi = 1.0 - wlo;
        double gA = 1.0, gB = 1.0;
        if (i == 0) gA = 0.0; else if ((unsigned)(i - 1) <= 63u) gA = g[i];
        if (j == 0) gB = 0.0; else if ((unsigned)i <= 63u) gB = g[j];
        double v = gB * whi;
        const double a0 = gA * wlo;
        double t = whi * wlo;
        v = v + a0;
        t = t * 4.0;
        if (breath != 0) {
            t = t * t;
            v = v * (t * (bf - 1.0) + 1.0);
        }
        B[2 * k] *= v; B[2 * k + 1] *= v;
        C[2 * k] *= v; C[2 * k + 1] *= v;
    }
    const double scale = 2.0 / (double)N;
    rdft(N, -1, B.data(), st.ip.data(), st.w.data());
    for (int k = 0; k < N; ++k) sl[k] = scale * B[k];
    rdft(N, -1, C.data(), st.ip.data(), st.w.data());
    for (int k = 0; k < N; ++k) sr[k] = scale * C[k];
    double m = 0.0;
    for (int k = 0; k < N; ++k) {
        const double v = sr[k] + sl[k];
        m = v > m ? v : m;
    }
    if (m == 0.0) return;
    double r = maxOrig / m;
    if (r > 1.0) r = crt::exp(crt::log(r) * 0.5);
    for (int k = 0; k < N; ++k) { sl[k] = r * sl[k]; sr[k] = r * sr[k]; }
}

// [관찰] 0x10028740 밝기·명료도·배음 EQ·홀수 배음 제거 (스펙트럼 곱셈)
void spectralEffects(Item& it, double* sl, double* sr, int N, int org) {
    BuiltinState& st = *it.builtin;
    const int fs = it.hdr.sampFreq;
    const int nf = (int)it.ctrl.size();
    int f = (int)((double)it.hdr.ctrlPntPs * (double)org / (double)fs);
    if (!(f < nf)) f = nf - 1;
    const CtrlPnt& cp = it.ctrl[(size_t)f];
    const int bright = cp.brightness, heq = cp.heq;
    const bool oddCut = (it.hdr.engineFlags & 2) != 0;
    const int clear = (it.hdr.engineFlags & 4) ? cp.clearness : 0;
    int pit = cp.pitEdit;
    if (pit == 0) {
        // [관찰] 피치가 0(무성)이면 앞뒤 7 프레임 안에서 가장 가까운 유성 피치
        for (int c = 1; c < 8; ++c) {
            if (f + c < nf) { pit = it.ctrl[(size_t)(f + c)].pitEdit; if (pit != 0) break; }
            if (f - c >= 0) { pit = it.ctrl[(size_t)(f - c)].pitEdit; if (pit != 0) break; }
        }
    }
    if (bright == 0 && clear == 0 && heq == 0 && !oddCut) return;

    std::vector<double> X((size_t)N * 2, 0.0), Y((size_t)N * 2, 0.0);
    std::copy(sl, sl + N, X.begin());
    rdft(N, 1, X.data(), st.ip.data(), st.w.data());
    std::copy(sr, sr + N, Y.begin());
    rdft(N, 1, Y.data(), st.ip.data(), st.w.data());
    const int half = N / 2;
    const double db = (double)clear, dbr = (double)bright;
    for (int k = 0; k <= half; ++k) {
        const double x = st.bark[(size_t)k];
        const int i = (int)x;
        const double t = x - (double)i;
        const double w4 = (3.0 - (t + t)) * t * t;
        const double w0 = 1.0 - w4;
        double a = 0.0, c = 0.0;
        if ((unsigned)i <= 14u) {
            a = (double)it.hdr.brightCurve[i] * w0 + 0.0;
            c = (double)it.hdr.clearCurve[i] * w0 + 0.0;
        }
        if ((unsigned)(i + 1) <= 14u) {
            a += (double)it.hdr.brightCurve[i + 1] * w4;
            c += (double)it.hdr.clearCurve[i + 1] * w4;
        }
        const double g = crt::pow(10.0, (dbr * a + db * c) * 0.1 * 0.0001 / 20.0);
        X[2 * k] *= g; X[2 * k + 1] *= g;
        Y[2 * k] *= g; Y[2 * k + 1] *= g;
    }
    const double inv = 1.0 / (double)N;
    const double f0 = crt::pow(2.0, (double)(pit - 6900) * 0.0008333333333333334) * 440.0;
    for (int k = 0; k <= half; ++k) {
        const double x = (double)k * inv * (double)fs / f0;
        const int i = (int)x;
        const double t = x - (double)i;
        const double w3 = (3.0 - (t + t)) * t * t;
        const double w1 = 1.0 - w3;
        double odd = 0.0, a = 0.0;
        if ((unsigned)(i - 1) <= 14u) {
            if (oddCut && i % 2 == 1) odd = w1 + 0.0;
            a = (double)it.hdr.heqCurve[i - 1] * w1 + 0.0;
        }
        if ((unsigned)i <= 14u) {
            if (oddCut && (i + 1) % 2 == 1) odd = odd + w3;
            a += (double)it.hdr.heqCurve[i] * w3;
        }
        double g = crt::pow(10.0, (double)heq * a * 0.1 * 0.0001 / 20.0);
        g = g * (1.0 - odd);
        X[2 * k] *= g; X[2 * k + 1] *= g;
        Y[2 * k] *= g; Y[2 * k + 1] *= g;
    }
    const double scale = 2.0 / (double)N;
    rdft(N, -1, X.data(), st.ip.data(), st.w.data());
    for (int k = 0; k < N; ++k) sl[k] = scale * X[k];
    rdft(N, -1, Y.data(), st.ip.data(), st.w.data());
    for (int k = 0; k < N; ++k) sr[k] = scale * Y[k];
}

// [관찰] 0x10029340 N 프레임 해닝 창 50% 중첩 가산
void frameCore(Item& it, double* out, int start, int count) {
    BuiltinState& st = *it.builtin;
    const int N = st.N, half = N / 2;
    std::vector<double> sl(N), sr(N), ol(N), orr(N);
    int done = 0;
    while (true) {
        const int p = done + start;
        if (p >= st.ringStart && p < half + st.ringStart) {
            int n = count - done;
            const int avail = half + st.ringStart - done - start;
            if (avail <= n) n = avail;
            const int off = done - st.ringStart + start;
            for (int k = 0; k < n; ++k) {
                out[(size_t)(done + k) * 2] = st.ring[(size_t)(off + k) * 2];
                out[(size_t)(done + k) * 2 + 1] = st.ring[(size_t)(off + k) * 2 + 1];
            }
            done += n;
        } else {
            int b = p - p % half;
            if (b == half + st.ringStart) {
                std::copy(st.ring.begin() + (size_t)half * 2, st.ring.end(), st.ring.begin());
                std::fill(st.ring.begin() + (size_t)half * 2, st.ring.end(), 0.0);
            } else {
                std::fill(st.ring.begin(), st.ring.end(), 0.0);
                b -= half;
            }
            if (b == st.inStart + half) {
                std::copy(st.in.begin() + (size_t)half * 2, st.in.end(), st.in.begin());
                st.inStart = b;
                timeDomainClamped(it, st.in.data() + (size_t)N, b + half, half);
            } else {
                st.inStart = b;
                timeDomainClamped(it, st.in.data(), b, N);
            }
            for (int k = 0; k < N; ++k) { sl[k] = st.in[2 * k]; sr[k] = st.in[2 * k + 1]; }
            int seg = 0;
            const int org = (int)editToOrgSlope(it, (double)(b + half), &seg, nullptr);
            for (int k = 0; k < N; ++k) {
                ol[k] = waveAt(it, (long long)org - half + k, 0);
                orr[k] = waveAt(it, (long long)org - half + k, 1);
            }
            for (int k = 0; k < N; ++k) {
                const double w = st.win[k];
                sl[k] = w * sl[k];
                sr[k] = w * sr[k];
                ol[k] = w * ol[k];
                orr[k] = w * orr[k];
            }
            if (it.hdr.synthMode == 0 || it.hdr.synthMode == 1 || it.hdr.synthMode == 8)
                spectralCorrect(it, sl.data(), sr.data(), ol.data(), orr.data(), N, org);
            spectralEffects(it, sl.data(), sr.data(), N, org);
            for (int k = 0; k < N; ++k) {
                st.ring[2 * k] = sl[k] + st.ring[2 * k];
                st.ring[2 * k + 1] = sr[k] + st.ring[2 * k + 1];
            }
            st.ringStart = b;
        }
        if (done == count) return;
    }
}

} // namespace

bool BuiltinSynthSupported(const Item& item) {
    const int mode = item.hdr.synthMode;
    if (mode != 0 && mode != 1 && mode != 2 && mode != 4) return false;
    if (item.ctrl.empty() || item.time.size() < 2 || item.wave.empty() || item.hdr.sampFreq <= 0)
        return false;
    return true;
}

void GetSndData(Item& item, double* out, int32_t pos, int32_t count) {
    if (!out || count <= 0) return;
    std::fill(out, out + (size_t)count * 2, 0.0);
    if (item.wave.empty()) return;
    if (!item.builtin) initState(item);
    const int len = item.editSample();
    const int s0 = pos < 0 ? 0 : pos;
    const int c = pos < 0 ? count + pos : count;
    int n = (c + s0 <= len) ? c : len - s0;
    int lead = pos < 0 ? -pos : 0;
    if (n < 0) { n = 0; lead = 0; }
    if (n > 0) {
        frameCore(item, out + (size_t)lead * 2, s0, n);
        ApplyBuiltinControlGain(item, out + (size_t)lead * 2, s0, n);
    }
}

} // namespace vslib
