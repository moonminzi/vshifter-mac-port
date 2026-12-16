// analyzer.h — vslib.dll 내장 아이템 분석기 재구현 (내부용)
// 근거: CreateItemAnalyze 0x100202e0 / CreateItemTerm 0x10020be0 / 0x100056c0 계열
#pragma once
#include <cstdint>

namespace vslib {
struct Item;

namespace ana {

// 프레임별 분석 레코드 0x28 [관찰] 0x10004c70
struct Rec {
    int32_t pit[4];   // +0x00 피치 (cent, 6900=A4). [0]은 입력 시 힌트
    double  ampConf;  // +0x10 amp × conf
    double  amp;      // +0x18 반(peak-to-peak)
    double  conf;     // +0x20 정규화 상관 (0..1)
};
static_assert(sizeof(Rec) == 0x28, "Rec");

// 분석 설정 int[15] [관찰] 0x100056c0
struct Cfg {
    int32_t nSamples;   // 0  버퍼 길이 (샘플)
    int32_t fs;         // 1
    int32_t format;     // 2  0x40 = double
    int32_t channels;   // 3  2
    int32_t flags;      // 4  1
    int32_t doPitch;    // 5  1
    int32_t octThr;     // 6  32
    int32_t low;        // 7  MIDI 하한
    int32_t nb;         // 8  width + 12
    int32_t width;      // 9  후보 수
    int32_t bps;        // 10 반음당 빈 수 (1)
    int32_t nFrames;    // 11
    int32_t fps;        // 12 200
    int32_t offset;     // 13 버퍼 앞 여백 (샘플)
    int32_t skip;       // 14 피치 탐색 생략
};

// 표 [관찰] 0x10001000 (sin 1280), 0x10001810 (창 1025), 0x10004020 (커널 128)
const double* SinTable();
const double* WinTable();
void HarmonicKernel(double k[128]);

// 0x100056c0: stereo 버퍼(cfg.nSamples 샘플, 인터리브)에서 프레임별 스펙트럼(nb개)과 레코드를 계산.
// recs[i].pit[0]은 힌트로 읽고 결과로 덮어쓴다.
void AnalyzeFrames(const double* stereo, double* specOut, Rec* recs, const Cfg& cfg, int nThreads);

// 0x10035a50: DIO + StoneMask 유무성/피치 (cent, 무성 0)
void VoiceDio(const double* stereo, int32_t* out, int fs, int low, int width,
              int count, int fps, int startSample);

// CreateItemAnalyze 전체 + CreateItemTerm 후처리 (SMF 경로 제외)
void AnalyzeItem(Item& it, int analyzeMode, int skip);

} // namespace ana
} // namespace vslib
