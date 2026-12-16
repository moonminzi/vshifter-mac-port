// w4vs_runner — 같은 입력으로 원본 world4vs3.dll 또는 포팅본 엔진을 돌려 캐시 파일을 만든다.
//
//  원본: x86(32bit) Windows로 빌드, -DW4VS_ORIG.  실행: w4vs_runner_orig.exe <world4vs3.dll> <출력폴더/>
//  포팅: 아무 플랫폼.                              실행: w4vs_runner_port     -           <출력폴더/>
//
// 두 출력 폴더의 *.w4vs 를 compare_caches.py 로 비교한다.
// 콜백은 원본 규약(stdcall)에 맞춰 선언. x64/arm64에서는 stdcall 지정이 무시된다.
#define _USE_MATH_DEFINES
#include "world4vs.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <algorithm>
#include <vector>

#if defined(_WIN32) && defined(_M_IX86) || defined(__i386__)
#define CB __stdcall
#else
#define CB
#endif

#ifdef W4VS_ORIG
#include <windows.h>
typedef int32_t(__stdcall* PFN_Init)(W4VSInitParam*);
typedef void*(__stdcall* PFN_Open)(const char*, const void*, VSHostCtx*);
typedef int32_t(__stdcall* PFN_Close)(void*);
typedef int32_t(__stdcall* PFN_SynthW)(void*, const void*, VSHostCtx*, int32_t, VSSynthFrame*);
typedef int32_t(__stdcall* PFN_Synth)(void*, const void*, VSHostCtx*, int32_t, int32_t, double*);
static PFN_Init   pInit;
static PFN_Open   pOpen;
static PFN_Close  pClose;
static PFN_SynthW pSynthW;
static PFN_Synth  pSynth;
#endif

// ---------------------------------------------------------------------------
// 가짜 호스트 (vslib 역할)
// ---------------------------------------------------------------------------
struct Case {
    const char* name;
    double seconds;
    double f0;
    int channels;
    int bits;          // 16 또는 24
    uint32_t mode;     // VSQ_ANALYZE_MODE
    uint32_t flags;    // VSQ_ANALYZE_FLAGS
    uint32_t noteLow;  // VSQ_PITCH_RANGE[0]
    uint32_t noteWidth;// VSQ_PITCH_RANGE[1]
};

static const Case* g_case = nullptr;
static int g_frames = 0;
static std::vector<double> g_level;
static std::string g_dir;
static std::string g_prefix;

static int32_t CB cbFrameCount(VSHostCtx*) { return g_frames; }
// 합성 비교용으로 모든 편집 필드를 프레임마다 다르게 채운다
static void fillFrame(int i, VSFrameParam* o) {
    std::memset(o, 0, sizeof *o);
    const double t = i / 200.0;
    o->invFlag10 = 1;
    o->invFlag12 = (i % 150 < 12) ? 0 : 1;                     // 가끔 무성
    o->pitch     = 5700;
    o->rec16     = 5700 + (int)std::lround(300 * std::sin(2 * M_PI * 0.4 * t));
    o->rec18     = (int)std::lround(250 * std::sin(2 * M_PI * 0.25 * t)); // 포먼트 ±250 cent
    o->rec30     = 0.8 + 0.2 * std::sin(2 * M_PI * 0.7 * t);    // 음량
    o->rec38     = 0.9 * std::sin(2 * M_PI * 0.33 * t);         // 팬
    o->rec20     = g_level[(size_t)i];
    o->rec28     = g_level[(size_t)i] * (1.1 + 0.3 * std::sin(2 * M_PI * 0.5 * t));
    o->rec1a     = (int)std::lround(3000 * std::sin(2 * M_PI * 0.2 * t));
    o->rec1c     = (int)std::lround(500 * std::sin(2 * M_PI * 0.3 * t));
    o->rec1e     = (int)std::lround(2000 * std::sin(2 * M_PI * 0.6 * t));
    o->rec52     = -700;
}
static int32_t CB cbFrames(VSHostCtx*, int32_t s, int32_t n, VSFrameParam* o) {
    if (s < 0 || n < 0 || s + n > g_frames) return 1;
    for (int i = 0; i < n; ++i) fillFrame(s + i, &o[i]);
    return 0;
}
static int32_t CB cbStretchCount(VSHostCtx*) { return 0; }
static int32_t CB cbStretch(VSHostCtx*, int32_t, int32_t, VSStretchPoint*) { return 0; }
// 타임스트레치 흉내: 출력 위치 → 원본 위치 0.9배, 그 역변환
static double  CB cbMapA(VSHostCtx*, double t) { return t * 0.9; }
static double  CB cbMapB(VSHostCtx*, double t) { return t / 0.9; }
static int32_t CB cbSetMode(VSHostCtx*, int32_t) { return 0; }
static int32_t CB cbDir(VSHostCtx*, uint32_t sz, char* b) { std::snprintf(b, sz, "%s", g_dir.c_str()); return 0; }
static int32_t CB cbPrefix(VSHostCtx*, uint32_t sz, char* b) { std::snprintf(b, sz, "%s", g_prefix.c_str()); return 0; }
static int32_t CB cbLog(VSHostCtx*, const char* m) { std::printf("  [log] %s\n", m); return 0; }
static int32_t CB cbQuery(VSHostCtx*, int32_t code, void* io) {
    auto* u = (uint32_t*)io;
    switch (code) {
        case VSQ_PITCH_RANGE:   u[0] = g_case->noteLow; u[1] = g_case->noteWidth; break;
        case VSQ_ANALYZE_FLAGS: u[0] = g_case->flags; break;
        case VSQ_ANALYZE_MODE:  u[0] = g_case->mode; break;
        case VSQ_FRAME_PITCH: {
            // 프레임마다 조금씩 움직이는 피치 (cent). 0이면 무성 처리되는 것도 확인
            int32_t f = ((int32_t*)io)[0];
            ((int32_t*)io)[1] = (f % 400 < 40) ? 0 : 5700 + (f % 100);
            break;
        }
    }
    return 0;
}

static void writeWav(const std::string& path, const Case& c, int fs) {
    const int n = (int)(c.seconds * fs);
    g_frames = (int)(c.seconds * 200);
    g_level.assign((size_t)g_frames, 0.0);
    const int bps = c.bits / 8;
    std::vector<uint8_t> data((size_t)n * c.channels * bps);
    double ph = 0;
    uint32_t noise = 12345;
    for (int i = 0; i < n; ++i) {
        const double t = (double)i / fs;
        const double env = 0.5 + 0.45 * std::sin(2 * M_PI * 0.3 * t);
        const double f = c.f0 * (1 + 0.02 * std::sin(2 * M_PI * 5.5 * t));
        ph += 2 * M_PI * f / fs;
        double v = 0;
        for (int h = 1; h <= 12; ++h) v += std::sin(h * ph) / h;
        noise = noise * 1664525u + 1013904223u;
        v = 0.3 * env * v + 0.01 * ((double)(noise >> 8) / 16777216.0 - 0.5);
        for (int ch = 0; ch < c.channels; ++ch) {
            const double vv = ch == 0 ? v : v * 0.8;
            uint8_t* p = data.data() + ((size_t)i * c.channels + ch) * bps;
            if (c.bits == 16) { int16_t s = (int16_t)std::lround(vv * 32767); std::memcpy(p, &s, 2); }
            else { int32_t s = (int32_t)std::lround(vv * 8388607); p[0] = s & 0xff; p[1] = (s >> 8) & 0xff; p[2] = (s >> 16) & 0xff; }
        }
        const int fr = (int)(t * 200);
        if (fr < g_frames) g_level[(size_t)fr] = env;
    }
    FILE* f = std::fopen(path.c_str(), "wb");
    const uint32_t dataSize = (uint32_t)data.size(), riffSize = 36 + dataSize, fmtSize = 16, rate = (uint32_t)fs;
    const uint16_t fmt = 1, ch = (uint16_t)c.channels, align = (uint16_t)(c.channels * bps), bits = (uint16_t)c.bits;
    const uint32_t byteRate = rate * align;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riffSize, 4, 1, f); std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f); std::fwrite(&fmtSize, 4, 1, f); std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f);
    std::fwrite(&rate, 4, 1, f); std::fwrite(&byteRate, 4, 1, f); std::fwrite(&align, 2, 1, f); std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&dataSize, 4, 1, f); std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
}

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: %s <dll|-> <outdir/>\n", argv[0]); return 2; }
    g_dir = argv[2];

#ifdef W4VS_ORIG
    HMODULE m = LoadLibraryA(argv[1]);
    if (!m) { std::fprintf(stderr, "LoadLibrary failed: %lu\n", GetLastError()); return 1; }
    pInit  = (PFN_Init)GetProcAddress(m, "_Initialize@4");
    pOpen  = (PFN_Open)GetProcAddress(m, "_OpenWaveFile@12");
    pClose = (PFN_Close)GetProcAddress(m, "_CloseWaveFile@4");
    pSynthW = (PFN_SynthW)GetProcAddress(m, "_SynthesizeW@20");
    pSynth  = (PFN_Synth)GetProcAddress(m, "_Synthesize@24");
    if (!pInit || !pOpen || !pClose || !pSynthW || !pSynth) { std::fprintf(stderr, "GetProcAddress failed\n"); return 1; }
    auto doInit  = [](W4VSInitParam* p) { return pInit(p); };
    auto doOpen  = [](const char* w, const VSHostCallbacks* cb, VSHostCtx* x) { return pOpen(w, cb, x); };
    auto doClose = [](void* h) { return pClose(h); };
    auto doSynthW = [](void* h, const VSHostCallbacks* cb, VSHostCtx* x, int32_t pos, VSSynthFrame* o) { return pSynthW(h, cb, x, pos, o); };
    auto doSynth  = [](void* h, const VSHostCallbacks* cb, VSHostCtx* x, int32_t pos, int32_t n, double* o) { return pSynth(h, cb, x, pos, n, o); };
    const char* tag = "orig";
#else
    auto doInit  = [](W4VSInitParam* p) { return W4VS_Initialize(p); };
    auto doOpen  = [](const char* w, const VSHostCallbacks* cb, VSHostCtx* x) { return (void*)W4VS_OpenWaveFile(w, cb, x); };
    auto doClose = [](void* h) { return W4VS_CloseWaveFile((W4VSHandle*)h); };
    auto doSynthW = [](void* h, const VSHostCallbacks* cb, VSHostCtx* x, int32_t pos, VSSynthFrame* o) { return W4VS_SynthesizeW((W4VSHandle*)h, cb, x, pos, o); };
    auto doSynth  = [](void* h, const VSHostCallbacks* cb, VSHostCtx* x, int32_t pos, int32_t n, double* o) { return W4VS_Synthesize((W4VSHandle*)h, cb, x, pos, n, o); };
    const char* tag = "port";
#endif

    static const Case cases[] = {
        // name             sec   f0     ch bits mode flags low width
        {"harvest_st16",    3.0, 200.0, 2, 16, 0,   0,    36, 48},
        {"harvest_mono24",  3.0, 150.0, 1, 24, 0,   0x14, 36, 48},  // 0x14: 비주기 모드1 + 음량 감쇠
        {"harvest_narrow",  3.0, 250.0, 2, 16, 0,   0x4,  55, 12},
        {"dio_mode2",       3.0, 220.0, 2, 16, 2,   0,    36, 48},
        {"hostpitch",       3.0, 180.0, 2, 16, 0,   0x8,  36, 48},
        {"harvest_long40",  40.0, 200.0, 2, 16, 0,  0,    36, 48},
    };

    // 콜백 테이블: 원본 vslib .data 0x1005f8b0 과 같은 순서
    VSHostCallbacks cb;
    std::memset(&cb, 0, sizeof cb);
    cb.getFrameCount    = (decltype(cb.getFrameCount))cbFrameCount;
    cb.getFrames        = (decltype(cb.getFrames))cbFrames;
    cb.getStretchCount  = (decltype(cb.getStretchCount))cbStretchCount;
    cb.getStretchPoints = (decltype(cb.getStretchPoints))cbStretch;
    cb.mapTimeEditToOrg = (decltype(cb.mapTimeEditToOrg))cbMapA;
    cb.mapTimeOrgToEdit = (decltype(cb.mapTimeOrgToEdit))cbMapB;
    cb.setStretchMode   = (decltype(cb.setStretchMode))cbSetMode;
    cb.getTempDir       = (decltype(cb.getTempDir))cbDir;
    cb.getTempPrefix    = (decltype(cb.getTempPrefix))cbPrefix;
    cb.log              = (decltype(cb.log))cbLog;
    cb.query            = (decltype(cb.query))cbQuery;

    W4VSInitParam ip{8, 0x78c2f615u};
    doInit(&ip);

    int fail = 0;
    for (const Case& c : cases) {
        g_case = &c;
        g_prefix = std::string(c.name);
        const std::string wav = g_dir + c.name + ".wav";
        writeWav(wav, c, 44100);
        VSHostCtx ctx{nullptr, 0};
        void* h = doOpen(wav.c_str(), &cb, &ctx);
        std::printf("[%s] %-16s %s\n", tag, c.name, h ? "OK" : "FAIL");
        if (!h) { ++fail; continue; }
        if (c.seconds <= 3.0) {
            // SynthesizeW: 여러 위치의 프레임 파라미터 → <name>_synthw.bin
            //  레코드 = f0, fftSize(double로), g3, g4, g5, sp[bins], ap[bins]
            const std::string pw = g_dir + c.name + "_synthw.bin";
            FILE* fw = std::fopen(pw.c_str(), "wb");
            for (int pos = 0; pos < (int)(c.seconds * 44100); pos += 2205) {
                VSSynthFrame fr;
                std::memset(&fr, 0, sizeof fr);
                doSynthW(h, &cb, &ctx, pos, &fr);
                const int bins = fr.fftSize / 2 + 1;
                const double hd[5] = {fr.f0, (double)fr.fftSize, fr.gain3, fr.gain4, fr.gain5};
                std::fwrite(hd, sizeof(double), 5, fw);
                std::fwrite(fr.spectrum, sizeof(double), (size_t)bins, fw);
                std::fwrite(fr.aperiodicity, sizeof(double), (size_t)bins, fw);
            }
            std::fclose(fw);

            // Synthesize: 이어지는 블록(크기 들쭉날쭉) + 중간 점프 → <name>_synth.bin (스테레오 double)
            const int total = (int)(c.seconds * 44100);
            std::vector<double> wave((size_t)total * 2, 0.0);
            static const int blocks[] = {441, 1000, 64, 37, 4410, 2048, 333};
            int pos = 0, bi = 0;
            while (pos < total) {
                int n = std::min(blocks[bi++ % 7], total - pos);
                if (pos >= total / 2 && pos < total / 2 + 5000) { pos += 777; continue; }  // 점프 → Refresh 경로
                doSynth(h, &cb, &ctx, pos, n, wave.data() + (size_t)pos * 2);
                pos += n;
            }
            const std::string ps = g_dir + c.name + "_synth.bin";
            FILE* fs2 = std::fopen(ps.c_str(), "wb");
            std::fwrite(wave.data(), sizeof(double), wave.size(), fs2);
            std::fclose(fs2);
        }
        doClose(h);
    }
    return fail;
}
