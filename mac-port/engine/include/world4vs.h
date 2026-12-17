// world4vs.h — VocalShifter 분석/합성 엔진 인터페이스 (world4vs3.dll 재구성)
//
// 출처: REA 정적 분석 (Ghidra 12.2 디컴파일). 원본 소스가 아님.
//   world4vs3.dll sha256 ecc4c728...ab3c2
//   vslib.dll     sha256 a2bcce5d...1f2f
// 표기: [관찰] 디컴파일에서 직접 확인 / [추정] 사용 맥락으로 추론 / [미확인]
//
// 원본은 32bit stdcall. 포팅본은 엔진과 vslib을 둘 다 다시 짜므로
// 원본 ABI와 바이너리 호환은 목표가 아니다. 구조체 "필드 순서와 의미"만 보존한다.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// 엔진 핸들 [관찰] OpenWaveFile이 calloc(1, 0x5f0) 후 첫 DWORD에 'W4VS'(0x53563457) 기록
// ---------------------------------------------------------------------------
typedef struct W4VSHandle W4VSHandle;
#define W4VS_MAGIC 0x53563457u

// ---------------------------------------------------------------------------
// 호스트 컨텍스트 [관찰] vslib이 스택에 {project*, itemIndex}를 만들어 넘김
// ---------------------------------------------------------------------------
typedef struct VSHostCtx {
    void*   project;    // vslib 프로젝트 객체
    int32_t itemIndex;  // 프로젝트 내 아이템 인덱스
} VSHostCtx;

// ---------------------------------------------------------------------------
// 프레임 제어점 (호스트 → 엔진), 0x50바이트 [관찰] vslib 0x10017b40
// 원본 아이템 내부 레코드(0x60바이트, item+0x204)에서 필드를 골라 복사한다.
// ---------------------------------------------------------------------------
typedef struct VSFrameParam {
    int32_t  invFlag10;   // +0x00  1 - rec.s16[0x10]           [미확인]
    int32_t  invFlag12;   // +0x04  1 - rec.s16[0x12]           [관찰] 유성 프레임이면 1 (Synthesize가 0이면 이웃 프레임 사용)
    int32_t  rec00;       // +0x08  rec.s16[0x00]               [미확인]
    int32_t  pitch;       // +0x0C  rec.s16[0x14]               [관찰] 원래 피치(cent)
    int32_t  rec16;       // +0x10  rec.s16[0x16]               [관찰] 편집 피치(cent). f0 배율 = 2^((rec16-pitch)/1200)
    int32_t  rec18;       // +0x14  rec.s16[0x18]               [관찰] 포먼트 이동(cent)
    double   rec30;       // +0x18  rec.f64[0x30]               [관찰] 음량 배율
    double   rec38;       // +0x20  rec.f64[0x38]               [관찰] 팬 (-1..1)
    double   rec20;       // +0x28  rec.f64[0x20]               [관찰] 원래 다이내믹스 (분석 구간 분할에도 사용)
    double   rec28;       // +0x30  rec.f64[0x28]               [관찰] 편집 다이내믹스. 음량에 rec28/rec20 곱
    int32_t  rec1a;       // +0x38  rec.s16[0x1a]               [관찰] 비주기성 조정값 (0x10018990)
    int32_t  rec1c;       // +0x3C  rec.s16[0x1c]  (Query 0x12340102로 엔진이 되씀) SynthesizeW gain5
    int32_t  rec1e;       // +0x40  rec.s16[0x1e]               SynthesizeW gain4, flags&4면 음량 감쇠
    int32_t  rec52;       // +0x44  rec.s16[0x52]               SynthesizeW gain3
    int32_t  _reserved[2];// +0x48  복사되지 않음
} VSFrameParam;

// 타임스트레치 제어점, 0x10바이트 [관찰] vslib 0x10017ce0 (item+0x208)
typedef struct VSStretchPoint {
    double orgPos;   // [관찰] 원본 샘플 위치
    double edtPos;   // [관찰] 편집 후 샘플 위치 (마지막 값 = 편집 후 길이)
} VSStretchPoint;

// Query 코드 [관찰] vslib 0x10017f00
enum {
    VSQ_PITCH_RANGE   = 0x12340100, // out: {u32 = item.u16[0x124], u32 = item.u16[0x126]}  [추정] F0 탐색 범위
    VSQ_ANALYZE_FLAGS = 0x12340101, // out: {u32 = item.u32[0x140]}  비트 31~35 마스크 사용 흔적
    VSQ_SET_FRAME_1C  = 0x12340102, // in : {frameIdx, value} → rec.s16[0x1c] = value
    VSQ_ANALYZE_MODE  = 0x12340103, // out: {u32 = item.u16[0x128]}  엔진에서 ==2 이면 Harvest 경로 [추정]
    VSQ_FRAME_PITCH   = 0x12340104, // inout: {frameIdx, out pitch}; rec.s16[0x12]==0 이면 rec.s16[0x14], 아니면 0
};

// ---------------------------------------------------------------------------
// 호스트 콜백 테이블 (vslib → 엔진), 11 항목 [관찰] vslib .data 0x1005f8b0
// 모든 콜백의 첫 인자는 VSHostCtx*.
// ---------------------------------------------------------------------------
typedef struct VSHostCallbacks {
    int32_t (*getFrameCount)(VSHostCtx*);                                              // +0x00 item+0x118
    int32_t (*getFrames)(VSHostCtx*, int32_t start, int32_t count, VSFrameParam* out); // +0x04 0=성공
    int32_t (*getStretchCount)(VSHostCtx*);                                            // +0x08 item+0x11c
    int32_t (*getStretchPoints)(VSHostCtx*, int32_t start, int32_t count, VSStretchPoint* out); // +0x0C
    double  (*mapTimeEditToOrg)(VSHostCtx*, double t);  // +0x10 [관찰] vslib 0x10025890: 편집 샘플 → 원본 샘플 (스트레치 표 선형 보간)
    double  (*mapTimeOrgToEdit)(VSHostCtx*, double t);  // +0x14 [관찰] vslib 0x100259f0: 원본 샘플 → 편집 샘플
    int32_t (*setStretchMode)(VSHostCtx*, int32_t mode);// +0x18 전역에 저장
    int32_t (*getTempDir)(VSHostCtx*, uint32_t size, char* buf);    // +0x1C 캐시 디렉터리
    int32_t (*getTempPrefix)(VSHostCtx*, uint32_t size, char* buf); // +0x20 "eetmp_%d_%d_%d_"
    int32_t (*log)(VSHostCtx*, const char* msg);                    // +0x24 → AddLogData
    int32_t (*query)(VSHostCtx*, int32_t code, void* inout);        // +0x28 VSQ_*
} VSHostCallbacks;

// ---------------------------------------------------------------------------
// 합성 1프레임 결과 [관찰] SynthesizeW가 채움 (32bit에서 오프셋 0,8,0xC,0x10,0x18,0x20,0x28)
// ---------------------------------------------------------------------------
typedef struct VSSynthFrame {
    double  f0;            // 시프트 적용된 F0 = pow(2, x) * f0[frame]
    int32_t fftSize;       // handle+0x50
    double* spectrum;      // fftSize/2+1 개
    double* aperiodicity;  // fftSize/2+1 개
    double  gain3;         // (v+10000)*1e-4, v==0이면 1.0  [추정] clearness
    double  gain4;         //                               [추정] brightness
    double  gain5;         //                               [추정] breathiness
} VSSynthFrame;

// ---------------------------------------------------------------------------
// 엔진 export 5개
// ---------------------------------------------------------------------------
typedef struct W4VSInitParam {
    int32_t  size;   // vslib은 8을 넘김
    uint32_t key;    // vslib은 0x78c2f615를 넘김 [미확인] 용도
} W4VSInitParam;

int32_t     W4VS_Initialize(W4VSInitParam* p);

// 음성 파일 분석(또는 캐시 로드) 후 핸들 반환. 실패 시 NULL.
// 캐시: <tempDir><prefix>_%08x_{f0,sp,ap,st}.w4vs — 4개가 다 있으면 분석을 건너뜀.
//  st 파일 = { double framePeriodMs; int32 fs; int32 f0Length; int32 fftSize }
//  f0/sp/ap = 원시 double 배열 (sp/ap는 프레임마다 fftSize/2+1 개)
W4VSHandle* W4VS_OpenWaveFile(const char* path, const VSHostCallbacks* cb, VSHostCtx* ctx);
int32_t     W4VS_CloseWaveFile(W4VSHandle* h);

// [관찰] 샘플 위치 → 프레임 인덱스 = (t / fs * 1000) / framePeriod, [0, f0Length-1]로 클램프
int32_t     W4VS_SynthesizeW(W4VSHandle* h, const VSHostCallbacks* cb, VSHostCtx* ctx,
                             int32_t samplePos, VSSynthFrame* out);

// [관찰] samplePos부터 count 샘플을 out[count][2] (스테레오 double)에 합성. 음량/팬 적용 포함.
int32_t     W4VS_Synthesize(W4VSHandle* h, const VSHostCallbacks* cb, VSHostCtx* ctx,
                            int32_t samplePos, int32_t count, double* out);
// [포팅 추가] 1 이면 호출을 잘게 나눠도 한 번에 합성한 것과 같은 출력 (재생용). 0 = 원본 그대로 (기본)
void        W4VS_SetSeamless(int on);

// ---------------------------------------------------------------------------
// 엔진 내부 WORLD 설정값 [관찰] OpenWaveFile 상수
//   framePeriod = 5.0 ms
//   Harvest: f0_floor = 71.0, f0_ceil = 800.0, channels_in_octave = 40 (upstream 기본값과 같음)
//   CheapTrick: q1 = -0.15 (upstream 기본값), f0_floor = 71.0
//   실시간 합성기 buffer_size = 64  (upstream InitializeSynthesizer)
//   분석은 구간 단위로 나눠 실행하고 캐시 파일에 이어 씀 ("wb" 후 "ab")
// 내부 함수 ↔ upstream WORLD 대응
//   0x10015820 Harvest()  [관찰] 1ms 분석 후 nearest 간추림, dimension_ratio=round(fs/8000), 40 채널 — upstream과 구조 일치
//   0x10007bb0 DIO 계열 + 0x10013970 프레임별 F0 보정(StoneMask 계열)  [추정] mode==2 경로
//   0x10001cc0 CheapTrick  0x100050a0 D4C  0x100151c0 InitializeSynthesizer  [추정, 인자 모양]
//   0x10015430 RefreshSynthesizer  0x10015640 Synthesis2  AddParameters/IsLocked는 Synthesize에 인라인  [관찰]
//   0x100186c0 포먼트 이동  0x10018990 비주기성 조정  0x10018d30 음량(SynthesizeW)  0x10018330 좌우 음량(Synthesize)
//   0x10016b30 CRC32(파일 전체) → 캐시 파일명 %08x  [관찰]
//   0x10016ce0 분석 구간 분할(6000프레임 이상이면 조용한 지점에서 분할, 앞뒤 20프레임 여유)  [관찰]
//   모드 선택: 호스트 피치 플래그(VSQ_ANALYZE_FLAGS & 0x8, [추정]) > mode==2 → DIO > 그 외 Harvest
// ---------------------------------------------------------------------------

#ifdef __cplusplus
}
#endif
