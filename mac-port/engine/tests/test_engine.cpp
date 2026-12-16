// 엔진 분석 경로 테스트: 합성 WAV + 가짜 호스트
#include "world4vs.h"
#define _USE_MATH_DEFINES
#include <cmath>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <vector>
#include <string>

static int g_frames = 0;
static std::vector<double> g_level;
static const char* g_dir = nullptr;

static int32_t cbFrameCount(VSHostCtx*) { return g_frames; }
static int32_t cbFrames(VSHostCtx*, int32_t s, int32_t n, VSFrameParam* o) {
    for (int i = 0; i < n; ++i) { std::memset(&o[i], 0, sizeof o[i]); o[i].rec20 = g_level[(size_t)(s + i)]; }
    return 0;
}
static int32_t cbStretchCount(VSHostCtx*) { return 0; }
static int32_t cbStretch(VSHostCtx*, int32_t, int32_t, VSStretchPoint*) { return 0; }
static double cbMap(VSHostCtx*, double t) { return t; }
static int32_t cbSetMode(VSHostCtx*, int32_t) { return 0; }
static int32_t cbDir(VSHostCtx*, uint32_t sz, char* b) { std::snprintf(b, sz, "%s", g_dir); return 0; }
static int32_t cbPrefix(VSHostCtx*, uint32_t sz, char* b) { std::snprintf(b, sz, "eetmp_0_0_0_"); return 0; }
static int32_t cbLog(VSHostCtx*, const char* m) { std::printf("[log] %s\n", m); return 0; }
static uint32_t g_flags = 0, g_mode = 0;
static int32_t cbQuery(VSHostCtx*, int32_t code, void* io) {
    auto* u = (uint32_t*)io;
    switch (code) {
        case VSQ_PITCH_RANGE: u[0] = 0; u[1] = 0; break;
        case VSQ_ANALYZE_FLAGS: u[0] = g_flags; break;
        case VSQ_ANALYZE_MODE: u[0] = g_mode; break;
        case VSQ_FRAME_PITCH: ((int32_t*)io)[1] = 5700; break;  // A3 = 220Hz
    }
    return 0;
}

static void writeWav(const char* path, double seconds, int fs, double f0) {
    const int n = (int)(seconds * fs);
    std::vector<int16_t> pcm((size_t)n * 2);
    g_frames = (int)(seconds * 200);
    g_level.assign((size_t)g_frames, 0.0);
    double ph = 0;
    for (int i = 0; i < n; ++i) {
        const double t = (double)i / fs;
        const double env = 0.5 + 0.45 * std::sin(2 * M_PI * 0.3 * t);  // 볼륨 변화 → 분할점 후보
        const double f = f0 * (1 + 0.02 * std::sin(2 * M_PI * 5.5 * t));
        ph += 2 * M_PI * f / fs;
        double v = 0;
        for (int h = 1; h <= 10; ++h) v += std::sin(h * ph) / h;
        v *= 0.3 * env;
        pcm[(size_t)i * 2] = pcm[(size_t)i * 2 + 1] = (int16_t)(v * 32767);
        const int fr = (int)(t * 200);
        if (fr < g_frames) g_level[(size_t)fr] = env;
    }
    FILE* f = std::fopen(path, "wb");
    uint32_t dataSize = (uint32_t)n * 4, riffSize = 36 + dataSize, fmtSize = 16, rate = (uint32_t)fs, byteRate = rate * 4;
    uint16_t fmt = 1, ch = 2, align = 4, bits = 16;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riffSize, 4, 1, f); std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f); std::fwrite(&fmtSize, 4, 1, f); std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f);
    std::fwrite(&rate, 4, 1, f); std::fwrite(&byteRate, 4, 1, f); std::fwrite(&align, 2, 1, f); std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&dataSize, 4, 1, f); std::fwrite(pcm.data(), 2, pcm.size(), f);
    std::fclose(f);
}


static int run(const char* label, const char* wav, double sec, uint32_t flags, uint32_t mode, double f0) {
    g_flags = flags; g_mode = mode;
    writeWav(wav, sec, 44100, f0);
    VSHostCallbacks cb{cbFrameCount, cbFrames, cbStretchCount, cbStretch, cbMap, cbMap, cbSetMode, cbDir, cbPrefix, cbLog, cbQuery};
    VSHostCtx ctx{nullptr, 0};
    W4VSInitParam ip{8, 0x78c2f615u};
    W4VS_Initialize(&ip);
    auto t0 = std::chrono::steady_clock::now();
    W4VSHandle* h = W4VS_OpenWaveFile(wav, &cb, &ctx);
    auto t1 = std::chrono::steady_clock::now();
    W4VSHandle* h2 = W4VS_OpenWaveFile(wav, &cb, &ctx);  // 두 번째는 캐시에서 로드
    auto t2 = std::chrono::steady_clock::now();
    std::printf("%-22s open=%s (%.2fs)  reopen=%s (%.3fs)\n", label, h ? "OK" : "FAIL",
                std::chrono::duration<double>(t1 - t0).count(), h2 ? "OK" : "FAIL",
                std::chrono::duration<double>(t2 - t1).count());
    W4VS_CloseWaveFile(h);
    W4VS_CloseWaveFile(h2);
    return h && h2 ? 0 : 1;
}

int main(int argc, char** argv) {
    g_dir = argc > 1 ? argv[1] : "./";
    int fail = 0;
    std::string d = g_dir;
    fail += run("harvest 3s",        (d + "t_harvest.wav").c_str(), 3.0, 0, 0, 200.0);
    fail += run("dio(mode2) 3s",     (d + "t_dio.wav").c_str(), 3.0, 0, 2, 220.0);
    fail += run("hostpitch 3s",      (d + "t_host.wav").c_str(), 3.0, 0x8, 0, 180.0);
    fail += run("harvest 40s split", (d + "t_long.wav").c_str(), 40.0, 0, 0, 200.0);
    return fail;
}
