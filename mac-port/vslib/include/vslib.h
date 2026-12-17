// vslib.h — VocalShifter 프로젝트 라이브러리 (vslib.dll 재구성)
//
// 출처: REA 정적 분석 (Ghidra 12.2). 원본 소스가 아님. 구조 메모는 docs/vslib_layout.md.
//   vslib.dll sha256 a2bcce5d…1f2f
// 표기: [관찰] 디컴파일에서 직접 확인 / [추정] / [미확인]
//
// 원본 ABI 호환은 목표가 아니다. 다만 .vshp 프로젝트 파일은 원본과 바이트 단위로 같은
// 레이아웃을 쓴다. 그래서 파일에 그대로 기록되는 블록(프로젝트 헤더, 트랙, 아이템 배치,
// 아이템 헤더, 제어점)은 원본과 같은 크기의 고정 레이아웃 구조체로 둔다.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "world4vs.h"

namespace vslib {

// 반환 코드 [관찰] 원본 함수들의 return 값
enum Result : int32_t {
    kOk          = 0,
    kErrArg      = 1,
    kErrOpen     = 2,
    kErrFormat   = 3,
    kErrSampRate = 6,   // CreateItemInit: 파일 샘플레이트가 프로젝트와 다름
    kErrLimit    = 7,   // 트랙/아이템 개수 초과
    kErrMemory   = 8,
    kErrWrite    = 9,
};

constexpr int kMaxTracks = 0x40;   // [관찰] AddTrack
constexpr int kMaxItems  = 0x400;  // [관찰] VslibGetItemInfo
constexpr int kFramesPerSecond = 200; // [관찰] 제어점 간격 5ms (fs/200 샘플)

#pragma pack(push, 1)
// 제어점 0x60 [관찰] GetICP_* / SaveItem "Ctrp"
struct CtrlPnt {
    int16_t pitAnalyze[4];   // +0x00 분석 피치 후보
    int16_t wave[4];         // +0x08 표시용 파형 최대/최소 (L max, L min, R max, R min) ×16384
    int16_t fixOrg;          // +0x10 원래 무성 플래그 (0=유성)
    int16_t fixEdit;         // +0x12 편집 무성 플래그
    int16_t pitOrg;          // +0x14 원래 피치 (cent, 6900 = A4)
    int16_t pitEdit;         // +0x16 편집 피치
    int16_t frm;             // +0x18 포먼트 이동 (cent)
    int16_t breathiness;     // +0x1a
    int16_t brightness;      // +0x1c
    int16_t clearness;       // +0x1e
    double  dynOrg;          // +0x20
    double  dynEdit;         // +0x28
    double  vol;             // +0x30
    double  pan;             // +0x38
    double  sdyn;            // +0x40 [미확인]
    double  dsdyn;           // +0x48 [미확인]
    int16_t _50;             // +0x50 [미확인] (CreateItemAnalyze: 다이내믹스 ×10000)
    int16_t heq;             // +0x52
    uint8_t _54[0x0c];       // +0x54
};
static_assert(sizeof(CtrlPnt) == 0x60, "CtrlPnt");

// 타임스트레치 제어점 0x10 [관찰] item+0x208
struct TimeCtrl {
    double org;  // 원본 샘플 위치
    double edt;  // 편집 후 샘플 위치
};

// 프로젝트 헤더 0x100 [관찰] CreateProject, SaveProject "PRJP"
struct ProjectHeader {
    int32_t nTrack;       // +0x00
    int32_t nItem;        // +0x04
    int32_t flags;        // +0x08 bit0 = 저장 시 상대 경로 [관찰] SaveProject
    int32_t key;          // +0x0C 저장 시 0x78c2f615 기록
    int32_t sampFreq;     // +0x10
    int32_t beatNum;      // +0x14 [추정]
    int32_t beatDen;      // +0x18 [추정]
    int32_t _1c;
    double  tempo;        // +0x20
    double  masterVolume; // +0x28
    int32_t _30;
    int32_t _34;          // 기본 16 [미확인]
    int32_t _38;          // 기본 2 [미확인]
    uint8_t _3c[0x100 - 0x3c];
};
static_assert(sizeof(ProjectHeader) == 0x100, "ProjectHeader");

// 트랙 0x100 [관찰] AddTrack, VslibGetTrackInfo, 믹서 0x100182f0
struct Track {
    char    name[0x40];   // +0x00 "Track%03d"
    double  volume;       // +0x40
    double  pan;          // +0x48 (-1..1)
    int32_t mute;         // +0x50
    int32_t solo;         // +0x54
    int32_t select;       // +0x58 [관찰] 믹스 모드 1의 대상. CreateProject가 첫 트랙에 1을 넣음
    int32_t _5c;
    int32_t invPhase;     // +0x60
    int32_t morph;        // +0x64 [관찰] 모핑 그룹 (SetTrackMorphingGroup). 0이 아니면 모핑 트랙
    int32_t morphFlags;   // +0x68 [관찰] 트랙 옵션 (SetTrackOption). 모핑: bit0 피치 제외, bit1 스펙트럼 제외
    uint8_t _6c[0x100 - 0x6c];
};
static_assert(sizeof(Track) == 0x100, "Track");

// 프로젝트 안 아이템 배치 0x200 [관찰] VslibGetItemInfo, SaveProject "ITMP"
struct PrjItem {
    char    path[0x100];  // +0x000
    int32_t id;           // +0x100 아이템 고유 번호(1부터) [관찰] 엔진 인스턴스 표 (id-1) 인덱스
    int32_t selected;     // +0x104 [추정] 믹스 모드 2의 대상 (SetPrjItemSelFlg)
    int32_t track;        // +0x108
    int32_t _10c;
    double  offset;       // +0x110 프로젝트 내 시작 위치(샘플)
    double  measOffset;   // +0x118 소절 오프셋(초) [관찰] Get/SetPrjItemMeasOffset
    double  freqA4;       // +0x120 기본 440 [관찰] AddPrjItemInit
    int32_t key;          // +0x128 조 0=없음 1..12=C..B [관찰] GetPrjItemKey
    int32_t tune;         // +0x12c 음률 0 평균율 1 순정률 2 피타고라스 3 중전 4 사용자 [관찰] GetPrjItemTune
    int8_t  userTune[12]; // +0x130 사용자 음률 (cent) [관찰] GetPrjItemUserTune
    uint16_t baseType;    // +0x13c 기준 주파수 지정 방식 (원본 창은 3) [관찰] GetPrjItemBaseFreq
    uint16_t baseNote;    // +0x13e 기준 음 (MIDI 노트)
    double  baseFreq;     // +0x140 기준 음 주파수
    int8_t  keyType;      // +0x148 0 장조 1 단조 [관찰] GetPrjItemKeyType
    uint8_t _149[3];
    int32_t option;       // +0x14c [관찰] SetPrjItemOption. 모핑: bit0 피치 제외, bit1 스펙트럼 제외, bit2 남은 가중치 몫
    uint8_t _150[0x200 - 0x150];
};
static_assert(sizeof(PrjItem) == 0x200, "PrjItem");

// 아이템 헤더 0x100 = 원본 item+0x104 ~ +0x203 [관찰] SaveItem "Itmp", OpenItem
struct ItemHeader {
    int32_t orgSample;    // +0x104
    int32_t sampFreq;     // +0x108
    int32_t channel;      // +0x10c
    int8_t  smf;          // +0x110
    uint8_t _111[3];
    int32_t ctrlPntPs;    // +0x114 초당 제어점 수 = 200 [관찰] GetII_waveRange: frame = sample*이값/fs
    int32_t nCtrlPnt;     // +0x118
    int32_t nTimeCtrl;    // +0x11c
    uint32_t flags;       // +0x120 bit1 = 분석 파라미터 지정됨 [관찰] 기본 3
    uint16_t pitchLow;    // +0x124 피치 탐색 하한 (MIDI 노트)
    uint16_t pitchWidth;  // +0x126 피치 탐색 폭
    uint16_t analyzeMode; // +0x128
    uint8_t _12a[0x134 - 0x12a];
    int16_t synthMode;    // +0x134 기본 1 [관찰]
    int16_t _136;         // 기본 60 [관찰]
    uint8_t _138[2];
    int16_t _13a;         // 기본 -40 [관찰] (fixThrDyn 후보)
    int16_t _13c;         // 기본 -10 [관찰]
    int16_t _13e;         // 기본 2500 [관찰]
    uint32_t engineFlags; // +0x140 → 엔진 VSQ_ANALYZE_FLAGS
    int32_t fadeInSamples;  // +0x144 [관찰] 내장 합성기 0x10026050
    int32_t fadeOutSamples; // +0x148 [관찰] 내장 합성기 0x10026050
    uint8_t _14c[0x186 - 0x14c];
    int16_t spctDim1;     // +0x186
    int16_t spctDim2;     // +0x188
    uint8_t _18a[2];
    int32_t spctDim3;     // +0x18c
    uint8_t _190[4];
    int32_t nNote;        // +0x194
    int32_t nLabel;       // +0x198
    uint8_t _19c[0x1a4 - 0x19c];
    // [관찰] 내장 합성기 효과 0x10028740 의 주파수 곡선 (cent·dB 계열 정수)
    int16_t brightCurve[16]; // +0x1a4 밝기: bark 0..14 지점 값 (bark 표로 보간)
    int16_t clearCurve[16];  // +0x1c4 명료도(engineFlags&4): bark 0..14 지점 값
    int16_t heqCurve[16];    // +0x1e4 배음 EQ: 배음 1..15 → [0..14]
};
static_assert(sizeof(ItemHeader) == 0x100, "ItemHeader");
#pragma pack(pop)

constexpr size_t kNoteSize = 0x20;   // [관찰] AddIP_noteData
constexpr size_t kLabelSize = 0x60;  // [관찰] AddIP_label

// 노트 0x20 [관찰] GetIP_noteData: +0 시작 프레임, +4 길이(프레임), +8 피치(cent, uint16), +0x0a 플래그(uint8)
struct NoteData {
    int32_t start;
    int32_t length;
    uint32_t pitch;
    uint32_t flag;
};
// 라벨 0x60 [관찰] GetIP_label: +0 위치, +4 길이, +8 플래그(int8), +0x20 문자열 0x40
struct LabelData {
    int32_t pos;
    int32_t length;
    int32_t flag;
    char text[0x40];
};

struct BuiltinState;  // builtin_synth.h

// 메모리 안 아이템 객체 (원본 calloc 0x290)
struct Item {
    std::string fileName;               // item+0x000
    ItemHeader hdr{};                   // item+0x104
    std::vector<CtrlPnt> ctrl;          // item+0x204
    std::vector<TimeCtrl> time;         // item+0x208
    // 노트·라벨 표. 원본처럼 용량 단위로 잡는다 (크기 = 용량 × 레코드 크기, 앞 nNote/nLabel개만 유효).
    std::vector<uint8_t> notes;         // item+0x20c 노트 0x20 × 용량(+0x21c)
    std::vector<uint8_t> labels;        // item+0x210 라벨 0x60 × 용량(+0x220)
    std::vector<uint8_t> spct;          // item+0x214
    // 원음 (스테레오 인터리브, -1..1). 원본은 item+0x100 파형 객체가 필요 구간만 읽는다.
    std::vector<double> wave;
    // 내장 합성기 실행 상태 (원본 item+0x224~0x278). 파일에는 저장하지 않는다.
    std::unique_ptr<BuiltinState> builtin;
    // 엔진 핸들
    W4VSHandle* engine = nullptr;
    // [관찰] item+0x254 리듬 경계 (time 구간마다 원본 위치 1개). UpdateRhythmTimeCtrl이 채운다.
    // 원본은 0x100개를 0으로 잡아 두고 nTimeCtrl이 넘치면 nTimeCtrl+0x20으로 다시 잡는다.
    std::vector<double> rhythm = std::vector<double>(0x100, 0.0);
    // [관찰] VslibSetPitchArray (item+0x27c 배열, +0x280 개수, +0x288 한 칸 길이(편집 샘플)).
    // 개수가 0이 아니면 내장 합성기 피치 변화량(cent)을 제어점 대신 이 배열에서 읽는다. 배열은 호출자 소유.
    const int32_t* pitchArray = nullptr;
    int32_t pitchArrayCount = 0;
    double pitchArrayStep = 0.0;

    double rhythmAt(int i) const { return (i >= 0 && i < (int)rhythm.size()) ? rhythm[(size_t)i] : 0.0; }

    ~Item();
    int32_t editSample() const;         // 마지막 time.edt  [관찰] GetII_editSample
    double  editToOrg(double t, int* seg = nullptr, double* slope = nullptr) const;  // [관찰] 0x10025890
    double  orgToEdit(double t, int* seg = nullptr) const;  // [관찰] 0x100259f0
};

struct MorphSynth;   // vslib.cpp: 모핑용 WORLD 실시간 합성기 (원본 project+0x85108)

struct Project {
    ProjectHeader hdr{};
    Track tracks[kMaxTracks]{};
    PrjItem prjItems[kMaxItems]{};
    std::unique_ptr<Item> items[kMaxItems];
    std::shared_ptr<MorphSynth> morph;   // 처음 믹스할 때 만든다
};

// ---- 프로젝트 ------------------------------------------------------------
int32_t CreateProject(std::unique_ptr<Project>& out);             // [관찰] 0x1001c6f0
int32_t AddTrack(Project& p);                                     // [관찰] 0x1001bb80
int32_t OpenProject(std::unique_ptr<Project>& out, const char* path);   // [관찰] 0x1001c790
int32_t SaveProject(Project& p, const char* path);                // [관찰] 0x1001cf10

// 음성 파일을 아이템으로 추가한다 (CreateItem + 배치). 성공 시 아이템 번호를 *index에.
int32_t AddItem(Project& p, const char* path, int32_t track, double offsetSamples, int32_t* index);

// ---- 아이템 파일 블록 -------------------------------------------------------
std::vector<uint8_t> SaveItem(const Item& it);                    // [관찰] 0x100215c0
int32_t OpenItem(std::unique_ptr<Item>& out, const char* path, const uint8_t* data, size_t size); // [관찰] 0x10020fe0
// [관찰] 0x10021a20 리듬 경계 갱신 (time 구간 가운데~끝에서 원래 다이내믹스가 가장 작은 프레임)
void UpdateRhythmTimeCtrl(Item& it);
// [관찰] VslibSetPitchArray 0x1001e910
void SetPitchArray(Item& it, const int32_t* cents, int32_t count, double stepSamples);

// ---- 아이템 편집 (item_edit.cpp) ---------------------------------------------
// time 제어점 [관찰] AddIP_tctrlTime 0x10023fc0. org가 기존 구간 안쪽이 아니면 1.
int32_t AddTimeCtrl(Item& it, double org, double edt);
// [관찰] DetectAttackTctrl 0x10024140: 어택 위치마다 time 제어점 추가 (clear면 중간 제어점을 먼저 지움)
int32_t DetectAttackTctrl(Item& it, bool clear);
// [관찰] CreateNoteWeight 0x10022fa0: 노트 a..b 구간의 가중치(0..1)를 w[nCtrlPnt]에 쓴다.
// 앞뒤 노트와의 경계는 *PIT(pitOrg) 변화로 정한 전이 구간에서 0→1로 이어진다. range = 쓴 구간 [lo, hi).
int32_t CreateNoteWeight(const Item& it, double* w, int32_t a, int32_t b, int32_t range[2]);
// [관찰] AnalyzeFixFlg 0x1001f7c0: 다이내믹스 문턱(_13a dB)과 _50 문턱(_13e)으로 [s, e) 유무성 판정을 다시 한다.
void AnalyzeFixFlg(Item& it, int32_t s, int32_t e);
// 노트 [관찰] AddIP/DelIP/GetIP/SetIP_noteData, DetectNote 0x10022400, SetNotePitch 0x10022eb0
int32_t AddNoteData(Item& it, int32_t start, int32_t len, int16_t pitch);
int32_t DelNoteData(Item& it, int32_t idx);
int32_t GetNoteData(const Item& it, int32_t idx, NoteData* out);
int32_t SetNoteData(Item& it, int32_t idx, const NoteData& d);
void DetectNote(Item& it);
void SetNotePitch(Item& it);
// 라벨 [관찰] AddIP/DelIP/GetIP/SetIP/SortIP_label
int32_t AddLabel(Item& it, int32_t pos, int32_t len, const char text[0x40]);
int32_t DelLabel(Item& it, int32_t idx);
int32_t GetLabel(const Item& it, int32_t idx, LabelData* out);
int32_t SetLabel(Item& it, int32_t idx, const LabelData& d);
int32_t SortLabels(Item& it);
// [관찰] CopyItem 0x10021380 / CopyItemEditPrm 0x100250f0
int32_t CopyItem(std::unique_ptr<Item>& out, const Item& src);
int32_t CopyItemEditPrm(Item& dst, const Item& src);

// 엔진 인스턴스 갱신 [관찰] UpdateItemTable 0x10017990 → 0x10017770
// 엔진 모드 아이템마다 엔진 핸들을 연다(분석 또는 캐시 로드). 원본은 스레드로 돌리고 WaitUpdateItemTable로 기다린다.
void UpdateItemTable(Project& p);

// 엔진 분석 캐시 폴더 (끝에 구분자 포함). 비우면 작업 폴더 [관찰] 원본 기본 동작
void SetTempDir(const char* dir);

// synthMode가 vslib 내장 합성기 모드인지 [관찰] 믹서: 0,1,2,4면 GetSndData, 그 밖이면 synthMode 번 슬롯의 엔진 DLL
inline bool IsBuiltinSynthMode(int m) { return m == 0 || m == 1 || m == 2 || m == 4; }

// 내장 합성기 후단 제어점 게인·팬·페이드 (원본 FUN_10026050).
void ApplyBuiltinControlGain(const Item& item, double* stereo, int32_t samplePos, int32_t count);
// 이식된 내장 합성 경로로 이 아이템을 낼 수 있는지 (아직 안 옮긴 효과·모드면 false)
bool BuiltinSynthSupported(const Item& item);
// [관찰] GetSndData 0x10029a20 의 double 스테레오 부분: 아이템 편집 위치 pos부터 count 샘플.
// 범위 밖은 0. out[count][2].
void GetSndData(Item& item, double* out, int32_t pos, int32_t count);

// ---- 믹스다운 -------------------------------------------------------------
// [관찰] 0x100182f0. 결과는 out[count][2] 스테레오 double (마스터 볼륨 적용, 클립 없음).
// peak가 NULL이 아니면 절댓값 최대치를 돌려준다.
// 믹스 모드 [관찰] GetMixDataEx 8번째 인자 int[5] = {mode, track, item, start, end}
//   0 일반(뮤트·솔로)  1 선택 트랙(+0x58)  2 선택 아이템(+0x104)  3 track 번호 트랙만  4 item 번호 아이템만
//   5 item 번호 아이템만, 아이템 안 위치 기준(start<end면 [start,end) 구간을 0부터), 트랙 볼륨·팬·마스터 없이 1.0
// 모드 1~5는 뮤트·솔로를 보지 않는다.
struct MixMode {
    int32_t mode = 0;
    int32_t track = 0;
    int32_t item = 0;
    int32_t start = 0;
    int32_t end = 0;
};
// levels가 NULL이 아니면 10ms(fs/100 샘플) 블록마다 트랙별 L/R 절댓값 최대 (levels[b*130 + t*2 + {0,1}])와
// 마스터 (levels[b*130 + 128 + {0,1}])를 쓴다 [관찰] 0x100182f0 끝
void GetMixData(Project& p, double* out, int32_t pos, int32_t count, const MixMode& mode,
                double* peak = nullptr, double* levels = nullptr);
inline void GetMixData(Project& p, double* out, int32_t pos, int32_t count, double* peak = nullptr) {
    GetMixData(p, out, pos, count, MixMode{}, peak, nullptr);
}

// [관찰] 0x10019840 메트로놈 클릭을 out에 더한다. type 0=사인, 1=톱니, 2=임펄스
void AddMetronome(const Project& p, double* out, int32_t pos, int32_t count, int32_t type, double volume);

// 엔진 콜백 테이블 [관찰] vslib .data 0x1005f8b0
const VSHostCallbacks* HostCallbacks();

// WAV 읽기 (PCM 8/16/24/32, float32). 스테레오 인터리브로 펼친다.
bool ReadWave(const char* path, std::vector<double>& stereo, int& fs, int& channels);

} // namespace vslib
