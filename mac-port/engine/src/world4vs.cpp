// world4vs.cpp — world4vs3.dll 재구현
//
// 구현: Initialize, OpenWaveFile(분석 + 캐시), CloseWaveFile, 프레임 캐시 로더,
//       SynthesizeW(0x10019770, 프레임 파라미터 반환), Synthesize(0x10018f40, 실시간 파형 합성)
//
// 원본 주소는 world4vs3.dll(sha256 ecc4c728...) 기준. [관찰]/[추정]/[미확인] 표기는 world4vs.h와 같다.
#include "world4vs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "world/cheaptrick.h"
#include "world/d4c.h"
#include "world/dio.h"
#include "world/harvest.h"
#include "world/matlabfunctions.h"
#include "world/stonemask.h"
#include "world/synthesisrealtime.h"

namespace {

// ---------------------------------------------------------------------------
// 상수 [관찰] OpenWaveFile 0x10016ef0
// ---------------------------------------------------------------------------
constexpr double kFramePeriodMs     = 5.0;    // handle+0x08 = 0x4014000000000000
constexpr double kHostFramesPerSec  = 200.0;  // 세그먼트 계산에 쓰는 호스트 프레임 = 5ms
constexpr int    kSegmentMaxFrames  = 6000;   // 0x10016ce0: 이 이상이면 분할
constexpr int    kSegmentSearchEdge = 1000;   // 분할점 탐색에서 양 끝 제외 폭
constexpr int    kSegmentMargin     = 20;     // 세그먼트 앞뒤 여유 프레임
constexpr int    kFrameCacheMax     = 1000;   // handle+0x1b4 = min(f0Length, 1000)
constexpr int    kSynthBufferSize   = 64;     // InitializeSynthesizer buffer_size
constexpr double kCheapTrickQ1      = -0.15;  // 0xbfc3333333333333
constexpr double kCheapTrickF0Floor = 71.0;   // 0x4051c00000000000
constexpr double kD4CThreshold      = 0.3;    // [관찰] 상수 0x10035cc0
// mode 2 = DioGeneralBody 인자 [관찰] 0x100176a3 호출부
constexpr double kDioF0Floor        = 40.0;
constexpr double kDioF0Ceil         = 800.0;
constexpr double kDioChannels       = 2.0;
constexpr int    kDioSpeed          = 1;
constexpr double kDioAllowedRange   = 0.2;
constexpr uint32_t kFlagHostPitch   = 0x8;    // [관찰] AND EAX, 0x8 (0x10017046)
constexpr uint32_t kFlagGainParam   = 0x4;    // [관찰] 0x10018d30 / 0x100181e0: +0x40 값으로 음량을 줄임
constexpr uint32_t kFlagAperMode    = 0x10;   // [관찰] Synthesize: (flags >> 4) & 1 → 0x10018990 모드

uint8_t g_initBlock[8] = {};  // [관찰] Initialize가 최대 8바이트를 전역에 복사

// [관찰] 원본 WORLD는 randn 상태가 전역 하나(.data 0x1003f8cc, 초기값 = 표준 시드)다.
//  합성기(InitializeSynthesizer/RefreshSynthesizer 0x10015430)는 이 상태를 다시 시드하지 않고 이어 쓴다.
//  upstream은 합성기마다 상태를 두고 Refresh 때 재시드하므로, Synthesize 동안만 전역 상태를 넣었다 뺀다.
//  [알려진 차이] 원본은 CheapTrick/D4C 분석도 같은 전역 상태를 재시드·소비한다. 포팅본은 분석 쪽
//  상태를 공유하지 않으므로, 같은 프로세스에서 새로 분석한 직후의 합성 잡음 위상은 원본과 다르다.
RandnState makeSeededRng() { RandnState r; randn_reseed(&r); return r; }
RandnState g_synthRng = makeSeededRng();

// [포팅 추가] 이어지는 호출(samplePos == nextPos)에서 원본은 남은 출력을 다 꺼내기 전에 새 프레임을 하나 더 넣는다.
//  호출이 잘게 나뉠수록(재생 블록 ~10 ms) 경계마다 5 ms 프레임이 끼어 소리가 깨진다. seamless 이면 먼저 꺼내고
//  모자랄 때만 프레임을 넣는다 — 한 번에 합성한 결과와 같아져 호출 크기에 상관없다. 기본은 원본 그대로 (비교 도구용).
int g_seamless = 0;

// [관찰] 호스트 피치: 440 * 2^((cent - 6900) / 1200)
double centToHz(double cent) { return 440.0 * std::pow(2.0, (cent - 6900.0) / 1200.0); }
// [관찰] 피치 범위: MIDI 노트 번호. 440 * 2^((note - 69) / 12)
double noteToHz(double note) { return 440.0 * std::pow(2.0, (note - 69.0) / 12.0); }

// ---------------------------------------------------------------------------
// CRC32 (IEEE, 0xEDB88320) [관찰] 0x10016b30 — 파일 전체, 128KB 단위로 읽음
// ---------------------------------------------------------------------------
uint32_t fileCrc32(const char* path) {
    uint32_t table[256];
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
        table[i] = c;
    }
    uint32_t crc = 0xFFFFFFFFu;
    FILE* f = std::fopen(path, "rb");
    if (f) {
        std::vector<uint8_t> buf(0x20000);
        size_t n;
        while ((n = std::fread(buf.data(), 1, buf.size(), f)) > 0)
            for (size_t i = 0; i < n; ++i) crc = (crc >> 8) ^ table[(buf[i] ^ crc) & 0xFF];
        std::fclose(f);
    }
    return ~crc;
}

// ---------------------------------------------------------------------------
// WAV 읽기 [관찰] 0x10016800 + 0x10015b50
//  PCM 8/16/24/32bit, IEEE float 32/64bit, 모노/스테레오. 스테레오는 두 채널 평균.
// ---------------------------------------------------------------------------
bool readWave(const char* path, std::vector<double>& out, int& fs) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    auto rd32 = [&](uint32_t& v) { return std::fread(&v, 4, 1, f) == 1; };
    auto rd16 = [&](uint16_t& v) { return std::fread(&v, 2, 1, f) == 1; };

    uint32_t riff = 0, riffSize = 0, wave = 0;
    if (!rd32(riff) || !rd32(riffSize) || !rd32(wave) || riff != 0x46464952u || wave != 0x45564157u) {
        std::fclose(f);
        return false;
    }
    uint16_t format = 0, channels = 0, bits = 0;
    uint32_t rate = 0;
    long pos = 12;
    uint32_t dataSize = 0;
    long dataPos = -1;
    for (;;) {
        if (std::fseek(f, pos, SEEK_SET) != 0) break;
        uint32_t id = 0, size = 0;
        if (!rd32(id) || !rd32(size)) break;
        pos += 8;
        if (id == 0x20746d66u) {  // "fmt "
            uint32_t byteRate; uint16_t align;
            rd16(format); rd16(channels); rd32(rate); rd32(byteRate); rd16(align); rd16(bits);
        } else if (id == 0x61746164u) {  // "data"
            dataSize = size;
            dataPos = pos;
            break;
        }
        pos += (long)size + (long)(size & 1);  // 청크는 짝수 바이트 정렬
    }
    bool ok = dataPos > 0 && (format == 1 || format == 3) && (channels == 1 || channels == 2) &&
              rate > 0 && dataSize > 0;
    if (ok && format == 1) ok = bits == 8 || bits == 16 || bits == 24 || bits == 32;
    if (ok && format == 3) ok = bits == 32 || bits == 64;
    if (!ok) { std::fclose(f); return false; }

    const int bytesPerSample = bits / 8;
    const int frameBytes = bytesPerSample * channels;
    const size_t frames = dataSize / (uint32_t)frameBytes;
    std::vector<uint8_t> raw(frames * (size_t)frameBytes);
    std::fseek(f, dataPos, SEEK_SET);
    size_t got = std::fread(raw.data(), 1, raw.size(), f);
    std::fclose(f);
    if (got < raw.size()) std::memset(raw.data() + got, 0, raw.size() - got);

    auto sampleAt = [&](const uint8_t* p) -> double {
        if (format == 3) {
            if (bits == 32) { float v; std::memcpy(&v, p, 4); return v; }
            double v; std::memcpy(&v, p, 8); return v;
        }
        switch (bits) {
            case 8:  return ((int)p[0] - 128) / 128.0;
            case 16: { int16_t v; std::memcpy(&v, p, 2); return v / 32768.0; }
            case 24: { int32_t v = (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24);
                       return v / 2147483648.0; }
            default: { int32_t v; std::memcpy(&v, p, 4); return v / 2147483648.0; }
        }
    };
    out.resize(frames);
    for (size_t i = 0; i < frames; ++i) {
        const uint8_t* p = raw.data() + i * (size_t)frameBytes;
        out[i] = channels == 1 ? sampleAt(p) : 0.5 * (sampleAt(p) + sampleAt(p + bytesPerSample));
    }
    fs = (int)rate;
    return true;
}

// ---------------------------------------------------------------------------
// 분석 구간 분할 [관찰] 0x10016ce0
//  호스트 프레임(5ms)의 rec20(=VSFrameParam+0x28) 값이 가장 작은 곳(구간 중앙 가중)에서
//  6000프레임 미만이 될 때까지 나눈다.
// ---------------------------------------------------------------------------
struct Segment {
    int start;   // 여유 포함 시작 프레임 (클램프됨)
    int end;     // 여유 포함 끝 프레임
    int offset;  // 실제 구간 시작 - start
    int length;  // 실제 구간 길이 (프레임)
};

std::vector<Segment> splitSegments(const VSHostCallbacks* cb, VSHostCtx* ctx, int maxFrames) {
    int total = cb->getFrameCount(ctx);
    if (total > maxFrames) total = maxFrames;
    if (total < 0) total = 0;

    std::vector<double> level((size_t)total, 0.0);
    VSFrameParam fp{};
    for (int i = 0; i < total; ++i) {
        cb->getFrames(ctx, i, 1, &fp);
        level[(size_t)i] = fp.rec20;
    }

    std::vector<int> bounds{0, total};
    for (size_t k = 1; k < bounds.size();) {
        const int a = bounds[k - 1], b = bounds[k];
        const int len = b - a;
        if (len < kSegmentMaxFrames) { ++k; continue; }
        int best = -1;
        double bestVal = 2.0;  // [관찰] 초기값 0x4000000000000000
        int rel = kSegmentSearchEdge;
        for (int i = a + kSegmentSearchEdge; i < b - kSegmentSearchEdge; ++i, ++rel) {
            if (i >= total) continue;
            const double r = (double)rel / len;
            const double w = (1.0 - 2.0 * (1.0 - r) * r) * level[(size_t)i];
            // [관찰] 0x10016e1d~0x10016e26: 비교는 가중값 w로 하지만, 갱신 시 저장하는 값은
            // 가중 전 level이다 (원본 동작. 분할 위치를 원본과 맞추기 위해 그대로 따른다).
            if (w < bestVal) { bestVal = level[(size_t)i]; best = i; }
        }
        if (best < 0) best = a + len / 2;  // [추정] 원본은 -1을 그대로 넣음; 방어 처리
        bounds.insert(bounds.begin() + (long)k, best);
    }

    std::vector<Segment> segs;
    for (size_t k = 0; k + 1 < bounds.size(); ++k) {
        const int s = bounds[k], e = bounds[k + 1];
        Segment g;
        g.start = std::clamp(s - kSegmentMargin, 0, total);
        g.end = std::clamp(e + kSegmentMargin, 0, total);
        g.offset = s - g.start;
        g.length = e - s;
        segs.push_back(g);
    }
    return segs;
}

// ---------------------------------------------------------------------------
// 캐시 파일 [관찰]
// ---------------------------------------------------------------------------
struct CacheHeader {  // *_st.w4vs
    double  framePeriodMs;
    int32_t fs;
    int32_t f0Length;
    int32_t fftSize;
};

bool fileExists(const std::string& p) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}

} // namespace

// ---------------------------------------------------------------------------
// 핸들 [관찰] 원본 0x5f0 바이트 구조체의 의미만 옮김
// ---------------------------------------------------------------------------
struct W4VSHandle {
    uint32_t magic = W4VS_MAGIC;
    std::string pathF0, pathSp, pathAp, pathSt;
    CacheHeader header{};                    // +0x40..+0x50
    std::vector<double> f0;                  // +0x1a4 (전체 로드)
    int cacheBase = -1;                      // +0x1b0
    int cacheCapacity = 0;                   // +0x1b4
    int cacheCount = 0;
    std::vector<std::vector<double>> sp;     // +0x1a8
    std::vector<std::vector<double>> ap;     // +0x1ac
    WorldSynthesizer synth{};                // +0x58
    bool synthReady = false;
    // +0x1b8..+0x1cc: fftSize 크기 작업 배열 6개
    //  [0] x (주파수축, 포먼트 이동용)  [1] xi  [2] log 스펙트럼  [3] 보간 결과
    //  [4] 현재 프레임 스펙트럼        [5] 현재 프레임 비주기성
    std::vector<double> work[6];
    double* spWork = nullptr;                // = work[4].data(). 합성기에는 이 변수의 주소를 넘긴다
    double* apWork = nullptr;                // = work[5].data()
    std::vector<double> synthOut;            // +0x1d0 남은 출력 (스테레오 buffer_size 쌍)
    int leftover = 0;                        // +0x1d4 synthOut에 남은 쌍 수
    int nextPos = 0;                         // +0x1d8 이어지는 호출이면 다음 samplePos

    ~W4VSHandle() { if (synthReady) DestroySynthesizer(&synth); }

    // [관찰] 0x10018560: 1000프레임 단위로 정렬된 블록을 sp/ap 파일에서 읽는다.
    //  개수는 헤더의 f0Length 기준이라 파일 끝을 넘으면 fread가 짧게 끝나고 이전 내용이 남는다(원본 동작).
    void ensureFrame(int frame) {
        if (cacheBase != -1 && frame >= cacheBase && frame < cacheBase + kFrameCacheMax) return;
        cacheBase = (frame / kFrameCacheMax) * kFrameCacheMax;
        int n = kFrameCacheMax;
        if (header.f0Length < cacheBase + kFrameCacheMax) n = header.f0Length - cacheBase;
        const int bins = header.fftSize / 2 + 1;
        const long off = (long)cacheBase * bins * (long)sizeof(double);
        auto load = [&](const std::string& p, std::vector<std::vector<double>>& dst) {
            FILE* f = std::fopen(p.c_str(), "rb");
            if (!f) return;
            std::fseek(f, off, SEEK_SET);
            for (int i = 0; i < n && i < (int)dst.size(); ++i) {
                size_t got = std::fread(dst[(size_t)i].data(), sizeof(double), (size_t)bins, f);
                (void)got;
            }
            std::fclose(f);
        };
        load(pathSp, sp);
        load(pathAp, ap);
        cacheCount = n;
    }

    // 캐시의 frame 스펙트럼/비주기성을 작업 배열로 복사 (원본은 SynthesizeW/Synthesize 안에 인라인)
    void loadWork(int frame) {
        const int bins = header.fftSize / 2 + 1;
        const size_t idx = (size_t)(frame - cacheBase);
        std::memcpy(spWork, sp[idx].data(), sizeof(double) * (size_t)bins);
        std::memcpy(apWork, ap[idx].data(), sizeof(double) * (size_t)bins);
    }

    // [관찰] 0x100186c0 포먼트 이동. cent 값 v → r = 2^(v/1200)
    //  log 스펙트럼을 주파수축 i*r*fs/fft 위에 놓고 i*fs/fft 로 선형 보간(interp1).
    //  r < 1 이면 원래 나이퀴스트에 해당하는 bin 이후를 직전 값으로 채운다.
    void shiftFormant(int v) {
        if (v == 0) return;
        const double r = std::pow(2.0, (double)v / 1200.0);
        const int fft = header.fftSize, fs = header.fs;
        const int half = fft / 2;
        double* x = work[0].data(); double* xi = work[1].data();
        double* y = work[2].data(); double* yi = work[3].data();
        for (int i = 0; i <= half; ++i) {
            x[i] = (double)i * r / (double)fft * (double)fs;
            xi[i] = (double)i / (double)fft * (double)fs;
        }
        for (int i = 0; i <= half; ++i) y[i] = std::log(spWork[i]);
        interp1(x, y, half + 1, xi, half + 1, yi);
        for (int i = 0; i <= half; ++i) spWork[i] = std::exp(yi[i]);
        if (r < 1.0) {
            const int k = (int)((double)fft * 0.5 * r);
            for (int i = k; i <= half; ++i) spWork[i] = spWork[k - 1];
        }
    }

    // [관찰] 0x10018990 비주기성 조정. 비주기 성분 a를 바꾸면서 전체 에너지(sp)를 같이 보정한다.
    //  mode 0: r = 10^(v*20/10000/20),  a' = a*r / (a*r + 1 - a)
    //  mode 1: k = (10000 - v)/10000 (v > 0일 때만), a' = a / ((1 - a)*k + a)
    void adjustAperiodicity(int v, int mode) {
        if (v == 0) return;
        const int half = header.fftSize / 2;
        if (mode == 0) {
            double e = (double)v * 20.0;
            e /= 10000.0;
            e /= 20.0;
            const double r = std::pow(10.0, e);
            for (int i = 0; i <= half; ++i) {
                const double a = apWork[i];
                const double t = a * r;
                const double d = (t + 1.0) - a;
                apWork[i] = t / d;
                spWork[i] = d * spWork[i];
            }
        } else {
            const double k = v > 0 ? (double)(10000 - v) * 0.0001 : 1.0;
            for (int i = 0; i <= half; ++i) {
                const double a = apWork[i];
                const double d = (1.0 - a) * k + a;
                apWork[i] = a / d;
                spWork[i] = d * spWork[i];
            }
        }
    }

    // [관찰] 0x10018d30 (SynthesizeW 전용) 음량을 스펙트럼에 곱한다
    void applyGain(const VSFrameParam& p, const VSHostCallbacks* cb, VSHostCtx* ctx) {
        const double org = p.rec20, vol = p.rec30;
        if (org == 0.0 || (vol == 1.0 && p.rec28 == org)) return;
        const double edt = p.rec28;
        uint32_t flags = 0;
        cb->query(ctx, VSQ_ANALYZE_FLAGS, &flags);
        double g = ((flags & kFlagGainParam) && p.rec1e > 0) ? (double)(10000 - p.rec1e) * 0.0001 : 1.0;
        g = g * (edt / org) * vol;
        if (g <= 0.0) g = 1e-10;
        const int half = header.fftSize / 2;
        for (int i = 0; i <= half; ++i) spWork[i] = g * spWork[i];
    }

    // [관찰] 샘플 위치 → 프레임. (t / fs * 1000) / framePeriod 를 [0, f0Length-1]로,
    //  다시 호스트 프레임 수 -1 이하로 자른다 (음수면 0, 단 호스트 프레임이 0개면 -1).
    int frameAt(double t, int hostFrames) const {
        const int f = (int)(t / (double)header.fs * 1000.0 / header.framePeriodMs);
        int e;
        if (f < 0) {
            e = 0;
        } else {
            e = std::min(f, header.f0Length - 1);
            if (e < 0) return 0;
        }
        return std::min(e, hostFrames - 1);
    }
};

namespace {

// [관찰] 0x100181e0 프레임 하나의 좌/우 음량. 실패(원래 음량 0)면 1을 돌려준다.
int frameGain(const VSHostCallbacks* cb, VSHostCtx* ctx, int frame, double* left, double* right) {
    const int n = cb->getFrameCount(ctx);
    if (frame < 0) frame = 0;
    else if (frame > n - 1) frame = n - 1;
    VSFrameParam p;
    std::memset(&p, 0, sizeof p);
    cb->getFrames(ctx, frame, 1, &p);
    uint32_t flags = 0;
    cb->query(ctx, VSQ_ANALYZE_FLAGS, &flags);
    double g = ((flags & kFlagGainParam) && p.rec1e > 0) ? (double)(10000 - p.rec1e) * 0.0001 : 1.0;
    if (p.rec20 == 0.0) { *left = 0.0; *right = 0.0; return 1; }
    g = (p.rec28 / p.rec20) * p.rec30 * g;
    const double pan = p.rec38;
    if (pan < 0.0) { *left = g; *right = (pan + 1.0) * g; return 0; }
    *left = pan > 0.0 ? g * (1.0 - pan) : g;
    *right = g;
    return 0;
}

// [관찰] 0x10018330 합성 후처리: 호스트 프레임(1/200초) 경계마다 좌/우 음량을 구해
//  프레임 사이를 선형 보간해 곱한다. out은 스테레오 [count][2].
void applyStereoGain(int fs, const VSHostCallbacks* cb, VSHostCtx* ctx, double* out, int pos, int count) {
    const double fsd = (double)fs;
    int i = (int)(cb->mapTimeEditToOrg(ctx, (double)pos) * 200.0 / fsd);
    const int last = 1 - (int)(cb->mapTimeEditToOrg(ctx, (double)(count + pos)) * -200.0 / fsd);
    for (; i <= last; ++i) {
        const int s0 = (int)cb->mapTimeOrgToEdit(ctx, (double)i * (double)fs / 200.0);
        const int s1 = (int)cb->mapTimeOrgToEdit(ctx, (double)(i + 1) * (double)fs / 200.0);
        double l0, r0, l1, r1;
        const int e0 = frameGain(cb, ctx, i, &l0, &r0);
        const int e1 = frameGain(cb, ctx, i + 1, &l1, &r1);
        double dl = 0.0, dr = 0.0;
        if (e0 == 0) {
            if (e1 == 0) { dl = l1 - l0; dr = r1 - r0; }
        } else if (e1 == 0) {
            l0 = l1; r0 = r1;
        }
        const int b0 = s0 - pos, b1 = s1 - pos;
        const int a = b0 < 0 ? 0 : std::min(b0, count);
        const int b = b1 < 0 ? 0 : std::min(b1, count);
        const double inv = 1.0 / (double)(b1 - b0);
        for (int j = a; j < b; ++j) {
            const double t = (double)(j - b0) * inv;
            out[j * 2] = (t * dl + l0) * out[j * 2];
            out[j * 2 + 1] = (t * dr + r0) * out[j * 2 + 1];
        }
    }
}

} // namespace

extern "C" {

int32_t W4VS_Initialize(W4VSInitParam* p) {
    if (!p) return 0;
    const int32_t n = p->size < 8 ? p->size : 8;
    if (n > 0) std::memcpy(g_initBlock, p, (size_t)n);
    return 0;
}

W4VSHandle* W4VS_OpenWaveFile(const char* path, const VSHostCallbacks* cb, VSHostCtx* ctx) {
    if (!path || !cb) return nullptr;
    auto h = std::make_unique<W4VSHandle>();

    // --- 호스트 설정 질의 [관찰] ---
    uint32_t range[2] = {0, 0};
    cb->query(ctx, VSQ_PITCH_RANGE, range);
    uint32_t mode = 0;
    cb->query(ctx, VSQ_ANALYZE_MODE, &mode);
    uint32_t flags = 0;
    cb->query(ctx, VSQ_ANALYZE_FLAGS, &flags);

    // [관찰] range = {하한 노트, 폭(노트)}; 상한 = 하한 + 폭. 0일 때의 보정은 원본에도 없음
    const double f0Floor = noteToHz((double)(int32_t)range[0]);
    const double f0Ceil  = noteToHz((double)((int32_t)range[0] + (int32_t)range[1]));

    // --- 캐시 경로 [관찰] "%s%s_%08x_{f0,sp,ap,st}.w4vs" ---
    char dir[1024] = {}, prefix[1024] = {};
    cb->getTempDir(ctx, sizeof dir, dir);
    cb->getTempPrefix(ctx, sizeof prefix, prefix);
    char crc[16];
    std::snprintf(crc, sizeof crc, "%08x", fileCrc32(path));
    const std::string base = std::string(dir) + prefix + "_" + crc;
    h->pathF0 = base + "_f0.w4vs";
    h->pathSp = base + "_sp.w4vs";
    h->pathAp = base + "_ap.w4vs";
    h->pathSt = base + "_st.w4vs";

    const bool cached = fileExists(h->pathF0) && fileExists(h->pathSp) &&
                        fileExists(h->pathAp) && fileExists(h->pathSt);

    if (!cached) {
        std::vector<double> x;
        int fs = 0;
        if (!readWave(path, x, fs) || x.empty()) return nullptr;
        const int xLen = (int)x.size();

        CheapTrickOption ctOpt;
        InitializeCheapTrickOption(fs, &ctOpt);
        ctOpt.q1 = kCheapTrickQ1;
        ctOpt.f0_floor = kCheapTrickF0Floor;
        const int fftSize = GetFFTSizeForCheapTrick(fs, &ctOpt);
        ctOpt.fft_size = fftSize;
        const int bins = fftSize / 2 + 1;

        D4COption d4cOpt;
        InitializeD4COption(&d4cOpt);
        d4cOpt.threshold = kD4CThreshold;

        const int maxHostFrames = (int)((double)xLen * kHostFramesPerSec / fs);
        const std::vector<Segment> segs = splitSegments(cb, ctx, maxHostFrames);

        FILE* fF0 = std::fopen(h->pathF0.c_str(), "wb");
        FILE* fSp = std::fopen(h->pathSp.c_str(), "wb");
        FILE* fAp = std::fopen(h->pathAp.c_str(), "wb");
        if (!fF0 || !fSp || !fAp) {
            if (fF0) std::fclose(fF0);
            if (fSp) std::fclose(fSp);
            if (fAp) std::fclose(fAp);
            return nullptr;
        }

        int totalFrames = 0;
        for (const Segment& seg : segs) {
            // [추정] 호스트 프레임 → 샘플: frame * fs / 200
            const int s0 = std::min(xLen, (int)((double)seg.start * fs / kHostFramesPerSec));
            const int s1 = std::min(xLen, (int)((double)seg.end * fs / kHostFramesPerSec));
            const int segLen = s1 - s0;
            if (segLen <= 0) continue;
            const double* xs = x.data() + s0;

            std::vector<double> tpos, f0;
            if (flags & kFlagHostPitch) {
                // 호스트가 준 피치 사용 [관찰] VSQ_FRAME_PITCH 경로, 0이면 무성
                const int n = 1 + (int)((double)segLen * 1000.0 / fs / kFramePeriodMs);
                tpos.resize((size_t)n);
                f0.resize((size_t)n);
                for (int i = 0; i < n; ++i) {
                    tpos[(size_t)i] = i * kFramePeriodMs / 1000.0;
                    int32_t q[2] = {seg.start + i, 0};
                    cb->query(ctx, VSQ_FRAME_PITCH, q);
                    f0[(size_t)i] = q[1] ? centToHz((double)q[1]) : 0.0;
                }
            } else if (mode == 2) {
                // [관찰] DioGeneralBody(5ms, 40, 800, ch 2, speed 1, 0.2) + 프레임별 F0 보정(0x10013970)
                DioOption opt;
                InitializeDioOption(&opt);
                opt.frame_period = kFramePeriodMs;
                opt.f0_floor = kDioF0Floor;
                opt.f0_ceil = kDioF0Ceil;
                opt.channels_in_octave = kDioChannels;
                opt.speed = kDioSpeed;
                opt.allowed_range = kDioAllowedRange;
                const int n = GetSamplesForDIO(fs, segLen, kFramePeriodMs);
                tpos.resize((size_t)n);
                std::vector<double> raw((size_t)n);
                f0.resize((size_t)n);
                Dio(xs, segLen, fs, &opt, tpos.data(), raw.data());
                StoneMask(xs, segLen, fs, tpos.data(), raw.data(), n, f0.data());
            } else {
                // [관찰] 0x10015820 = upstream Harvest()와 동일
                HarvestOption opt;
                InitializeHarvestOption(&opt);
                opt.frame_period = kFramePeriodMs;
                opt.f0_floor = f0Floor;
                opt.f0_ceil = f0Ceil;
                const int n = GetSamplesForHarvest(fs, segLen, kFramePeriodMs);
                tpos.resize((size_t)n);
                f0.resize((size_t)n);
                Harvest(xs, segLen, fs, &opt, tpos.data(), f0.data());
            }
            const int n = (int)f0.size();

            std::vector<std::vector<double>> spBuf((size_t)n, std::vector<double>((size_t)bins));
            std::vector<std::vector<double>> apBuf((size_t)n, std::vector<double>((size_t)bins));
            std::vector<double*> spPtr((size_t)n), apPtr((size_t)n);
            for (int i = 0; i < n; ++i) { spPtr[(size_t)i] = spBuf[(size_t)i].data(); apPtr[(size_t)i] = apBuf[(size_t)i].data(); }

            CheapTrick(xs, segLen, fs, tpos.data(), f0.data(), n, &ctOpt, spPtr.data());
            D4C(xs, segLen, fs, tpos.data(), f0.data(), n, fftSize, &d4cOpt, apPtr.data());

            // [관찰] 여유 구간을 뺀 [offset, offset+length) 프레임만 이어 씀
            const int from = std::min(seg.offset, n);
            const int to = std::min(seg.offset + seg.length, n);
            for (int i = from; i < to; ++i) {
                std::fwrite(&f0[(size_t)i], sizeof(double), 1, fF0);
                std::fwrite(spPtr[(size_t)i], sizeof(double), (size_t)bins, fSp);
                std::fwrite(apPtr[(size_t)i], sizeof(double), (size_t)bins, fAp);
            }
            // [관찰] 원본은 헤더 프레임 수에 "여유 포함 분석 길이 n"을 더한다 (0x10017b87).
            // 파일에는 to-from 프레임만 쓰므로 헤더 값이 실제보다 크다. 캐시 호환을 위해 그대로 따른다.
            totalFrames += n;
        }
        std::fclose(fF0);
        std::fclose(fSp);
        std::fclose(fAp);

        FILE* fSt = std::fopen(h->pathSt.c_str(), "wb");
        if (!fSt) return nullptr;
        const double fp = kFramePeriodMs;
        const int32_t fs32 = fs, len32 = totalFrames, fft32 = fftSize;
        std::fwrite(&fp, 8, 1, fSt);
        std::fwrite(&fs32, 4, 1, fSt);
        std::fwrite(&len32, 4, 1, fSt);
        std::fwrite(&fft32, 4, 1, fSt);
        std::fclose(fSt);
    }

    // --- 캐시 로드 + 핸들 초기화 [관찰] ---
    FILE* fSt = std::fopen(h->pathSt.c_str(), "rb");
    if (!fSt) return nullptr;
    CacheHeader& hd = h->header;
    const bool okHd = std::fread(&hd.framePeriodMs, 8, 1, fSt) == 1 && std::fread(&hd.fs, 4, 1, fSt) == 1 &&
                      std::fread(&hd.f0Length, 4, 1, fSt) == 1 && std::fread(&hd.fftSize, 4, 1, fSt) == 1;
    std::fclose(fSt);
    if (!okHd || hd.f0Length <= 0 || hd.fftSize <= 0 || hd.fs <= 0) return nullptr;

    h->f0.assign((size_t)hd.f0Length, 0.0);
    if (FILE* f = std::fopen(h->pathF0.c_str(), "rb")) {
        size_t got = std::fread(h->f0.data(), sizeof(double), h->f0.size(), f);
        (void)got;
        std::fclose(f);
    }

    const int bins = hd.fftSize / 2 + 1;
    h->cacheCapacity = std::min(hd.f0Length, kFrameCacheMax);
    h->sp.assign((size_t)h->cacheCapacity, std::vector<double>((size_t)bins, 0.0));
    h->ap.assign((size_t)h->cacheCapacity, std::vector<double>((size_t)bins, 0.0));
    h->cacheBase = -1;

    // [관찰] number_of_pointers = f0Length (ECX = [EDI+0x4c])
    InitializeSynthesizer(hd.fs, hd.framePeriodMs, hd.fftSize, kSynthBufferSize, hd.f0Length, &h->synth);
    h->synthReady = true;
    h->synthOut.assign((size_t)kSynthBufferSize * 2, 0.0);
    for (auto& w : h->work) w.assign((size_t)hd.fftSize, 0.0);
    h->spWork = h->work[4].data();
    h->apWork = h->work[5].data();

    return h.release();
}

int32_t W4VS_CloseWaveFile(W4VSHandle* h) {
    delete h;
    return 0;
}

// [관찰] 0x10019770: 샘플 위치의 프레임 파라미터를 편집값으로 가공해 돌려준다 (파형은 만들지 않음).
int32_t W4VS_SynthesizeW(W4VSHandle* h, const VSHostCallbacks* cb, VSHostCtx* ctx,
                         int32_t samplePos, VSSynthFrame* out) {
    const int hostFrames = cb->getFrameCount(ctx);
    if (samplePos < 0) return 0;
    const double t = cb->mapTimeEditToOrg(ctx, (double)samplePos);
    const int frame = h->frameAt(t, hostFrames);
    h->ensureFrame(frame);
    VSFrameParam p;
    cb->getFrames(ctx, frame, 1, &p);
    const double f0 = std::pow(2.0, (double)(p.rec16 - p.pitch) / 1200.0) * h->f0[(size_t)frame];
    h->loadWork(frame);
    h->shiftFormant(p.rec18);
    h->adjustAperiodicity(p.rec1a, 0);
    h->applyGain(p, cb, ctx);
    out->f0 = f0;
    out->fftSize = h->header.fftSize;
    out->spectrum = h->spWork;
    out->aperiodicity = h->apWork;
    auto scale = [](int32_t v) { return v != 0 ? (double)(v + 10000) * 0.0001 : 1.0; };
    out->gain5 = scale(p.rec1c);  // +0x28 ← +0x3C
    out->gain4 = scale(p.rec1e);  // +0x20 ← +0x40
    out->gain3 = scale(p.rec52);  // +0x18 ← +0x44
    return 0;
}

// [관찰] 0x10018f40: samplePos부터 count 샘플을 스테레오 double [count][2]로 합성한다.
//  WORLD 실시간 합성기(upstream synthesisrealtime과 같은 구조)에 출력 위치의 프레임을 1개씩 넣고
//  buffer_size(64) 단위로 꺼낸다. 직전 호출에 이어지는 위치면 남은 출력부터 쓴다.
int32_t W4VS_Synthesize(W4VSHandle* h, const VSHostCallbacks* cb, VSHostCtx* ctx,
                        int32_t samplePos, int32_t count, double* out) {
    const int hostFrames = cb->getFrameCount(ctx);
    uint32_t flags = 0;
    cb->query(ctx, VSQ_ANALYZE_FLAGS, &flags);
    const int aperMode = (flags & kFlagAperMode) ? 1 : 0;  // (flags >> 4) & 1
    if (samplePos < 0) return 0;

    int produced = 0;
    const bool continuing = samplePos == h->nextPos;
    if (continuing && g_seamless && h->leftover > count) {   // 남은 출력만으로 채워지는 짧은 호출
        for (int j = 0; j < count; ++j) {
            out[j * 2] = h->synthOut[(size_t)j * 2];
            out[j * 2 + 1] = h->synthOut[(size_t)j * 2 + 1];
        }
        const int rest = h->leftover - count;
        for (int j = 0; j < rest * 2; ++j) h->synthOut[(size_t)j] = h->synthOut[(size_t)count * 2 + (size_t)j];
        h->leftover = rest;
        h->nextPos = samplePos + count;
        applyStereoGain(h->header.fs, cb, ctx, out, samplePos, count);
        return 0;
    }
    if (continuing) {
        if (h->leftover > 0) {
            produced = std::min(h->leftover, count);
            for (int j = 0; j < produced; ++j) {
                out[j * 2] = h->synthOut[(size_t)j * 2];
                out[j * 2 + 1] = h->synthOut[(size_t)j * 2 + 1];
            }
            h->leftover = 0;
        }
    } else {
        RefreshSynthesizer(&h->synth);
        h->leftover = 0;
    }

    WorldSynthesizer* sy = &h->synth;
    sy->randn_state = g_synthRng;
    bool skipAdd = g_seamless && continuing;   // 이미 넣은 프레임에서 먼저 꺼낸다
    for (;;) {
      if (!skipAdd) {
        const double t = cb->mapTimeEditToOrg(ctx, (double)(samplePos + produced));
        const int frame = h->frameAt(t, hostFrames);
        h->ensureFrame(frame);
        VSFrameParam rec, cur;
        cb->getFrames(ctx, frame, 1, &rec);
        cur = rec;
        // [관찰] 무성 프레임(+0x04 == 0)이면 앞뒤 9프레임 안의 유성 프레임 레코드로 피치 편집량을 정한다
        if (cur.invFlag12 == 0) {
            bool found = false;
            for (int k = 1; k < 10 && !found; ++k) {
                if (frame - k >= 0) {
                    cb->getFrames(ctx, frame - k, 1, &cur);
                    if (cur.invFlag12 != 0) { found = true; break; }
                }
                if (frame + k < hostFrames) {
                    cb->getFrames(ctx, frame + k, 1, &cur);
                    if (cur.invFlag12 != 0) { found = true; break; }
                }
            }
            if (!found) cur = rec;
        }
        double f0 = std::pow(2.0, (double)(cur.rec16 - cur.pitch) / 1200.0) * h->f0[(size_t)frame];
        h->loadWork(frame);
        h->shiftFormant(rec.rec18);
        h->adjustAperiodicity(rec.rec1a, aperMode);
        AddParameters(&f0, 1, &h->spWork, &h->apWork, sy);
      }
      skipAdd = false;

        while (Synthesis2(sy)) {
            int n = kSynthBufferSize;
            if (produced + n > count) n = count - produced;
            for (int j = 0; j < n; ++j) {
                out[(produced + j) * 2] = sy->buffer[j];
                out[(produced + j) * 2 + 1] = sy->buffer[j];
            }
            produced += n;
            if (produced == count) {
                h->nextPos = count + samplePos;
                if (n < kSynthBufferSize) {
                    h->leftover = kSynthBufferSize - n;
                    for (int j = 0; j < h->leftover; ++j) {
                        h->synthOut[(size_t)j * 2] = sy->buffer[n + j];
                        h->synthOut[(size_t)j * 2 + 1] = sy->buffer[n + j];
                    }
                } else {
                    h->leftover = 0;
                }
                goto done;
            }
        }
        if (produced == count) {
            if (g_seamless) h->nextPos = samplePos + count;   // 남은 출력만으로 채운 호출도 이어지게
            break;
        }
        if (IsLocked(sy)) break;
    }
done:
    g_synthRng = sy->randn_state;
    applyStereoGain(h->header.fs, cb, ctx, out, samplePos, count);
    return 0;
}

void W4VS_SetSeamless(int on) { g_seamless = on ? 1 : 0; }

} // extern "C"
