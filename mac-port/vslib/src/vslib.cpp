// vslib.cpp — vslib.dll 재구현: 프로젝트 모델, .vshp 입출력, 엔진 콜백, 믹스다운
// 근거 주소는 각 함수 주석. 구조 메모: docs/vslib_layout.md
#include "vslib.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "analyzer.h"
#include "builtin_synth.h"
#include "msvc_math.h"
#include "world/matlabfunctions.h"
#include "world/synthesisrealtime.h"

namespace vslib {

namespace {

constexpr uint32_t fourcc(char a, char b, char c, char d) {
    return (uint32_t)(uint8_t)a | ((uint32_t)(uint8_t)b << 8) | ((uint32_t)(uint8_t)c << 16) | ((uint32_t)(uint8_t)d << 24);
}
// [관찰] SaveProject / SaveItem 의 청크 태그 (리틀엔디언 DWORD)
constexpr uint32_t kTagVSPD = 0x44505356; // "VSPD" 파일 머리
constexpr uint32_t kTagPRJP = 0x504a5250; // "PRJP" 프로젝트 헤더 0x100
constexpr uint32_t kTagTRKP = 0x504b5254; // "TRKP" 트랙 0x100
constexpr uint32_t kTagITMP = 0x504d5449; // "ITMP" 아이템 배치 0x200
constexpr uint32_t kTagITMD = 0x444d5449; // "ITMD" 아이템 데이터
constexpr uint32_t kTagItmp = 0x706d7449; // "Itmp" 아이템 헤더 0x100
constexpr uint32_t kTagCtrp = 0x70727443; // "Ctrp" 제어점 0x60
constexpr uint32_t kTagTime = 0x656d6954; // "Time" 타임스트레치 0x10
constexpr uint32_t kTagSpct = 0x74637053; // "Spct"
constexpr uint32_t kTagNote = 0x65746f4e; // "Note" 0x20 × n
constexpr uint32_t kTagLabl = 0x6c62614c; // "Labl" 0x60 × n
static_assert(fourcc('V','S','P','D') == kTagVSPD, "fourcc");

constexpr int32_t kFileVersion = 2;         // [관찰] SaveProject는 2, OpenProject는 1·2 허용
constexpr int32_t kProjectKey  = 0x78c2f615;

void put32(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back((uint8_t)(v >> (8 * i)));
}
void putBytes(std::vector<uint8_t>& b, const void* p, size_t n) {
    const uint8_t* s = (const uint8_t*)p;
    b.insert(b.end(), s, s + n);
}
uint32_t get32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// ---- 경로 처리 [관찰] SaveProject / OpenProjectEx -------------------------
// 원본은 '\\' 기준 문자열 처리. 포팅본은 std::filesystem으로 같은 의미를 구현한다.
std::string toRelative(const std::string& target, const std::string& projectFile) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path base = fs::path(projectFile).parent_path();
    fs::path rel = fs::relative(fs::path(target), base, ec);
    if (ec || rel.empty()) return target;
    std::string s = rel.generic_string();
    if (s.rfind("..", 0) != 0) s = "./" + s;   // 원본은 ".\\" 접두어
    return s;
}
std::string fromRelative(const std::string& stored, const std::string& projectFile) {
    namespace fs = std::filesystem;
    if (stored.empty() || stored[0] != '.') return stored;
    std::string s = stored;
    std::replace(s.begin(), s.end(), '\\', '/');
    return (fs::path(projectFile).parent_path() / fs::path(s)).lexically_normal().string();
}

// ---- 엔진 콜백 [관찰] .data 0x1005f8b0 의 11개 함수 ------------------------
Project* projOf(VSHostCtx* c) { return (Project*)c->project; }
Item* itemOf(VSHostCtx* c) {
    Project* p = projOf(c);
    if (!p || c->itemIndex < 0 || c->itemIndex >= kMaxItems) return nullptr;
    return p->items[c->itemIndex].get();
}

int g_stretchHint[kMaxItems];       // 원본 DAT_100a28f4 계열: 구간 탐색 시작 위치
std::string g_tempDir;              // 원본 DAT_100a27f0

int32_t cbGetFrameCount(VSHostCtx* c) {            // 0x10017b10
    Item* it = itemOf(c);
    return it ? it->hdr.nCtrlPnt : 0;
}
int32_t cbGetFrames(VSHostCtx* c, int32_t start, int32_t count, VSFrameParam* out) { // 0x10017b40
    Item* it = itemOf(c);
    if (!it || !out || count < 0 || start < 0 || start + count > it->hdr.nCtrlPnt) return 1;
    for (int i = 0; i < count; ++i) {
        const CtrlPnt& r = it->ctrl[start + i];
        VSFrameParam& f = out[i];
        f.invFlag10 = 1 - r.fixOrg;
        f.invFlag12 = 1 - r.fixEdit;
        f.rec00 = r.pitAnalyze[0];
        f.pitch = r.pitOrg;
        f.rec16 = r.pitEdit;
        f.rec18 = r.frm;
        f.rec30 = r.vol;
        f.rec38 = r.pan;
        f.rec20 = r.dynOrg;
        f.rec28 = r.dynEdit;
        f.rec1a = r.breathiness;
        f.rec1c = r.brightness;
        f.rec1e = r.clearness;
        f.rec52 = r.heq;
    }
    return 0;
}
int32_t cbGetStretchCount(VSHostCtx* c) {          // 0x10017cc0
    Item* it = itemOf(c);
    return it ? it->hdr.nTimeCtrl : 0;
}
int32_t cbGetStretchPoints(VSHostCtx* c, int32_t start, int32_t count, VSStretchPoint* out) { // 0x10017ce0
    Item* it = itemOf(c);
    if (!it || !out || count < 0 || start < 0 || start + count > it->hdr.nTimeCtrl) return 1;
    for (int i = 0; i < count; ++i) {
        out[i].orgPos = it->time[start + i].org;
        out[i].edtPos = it->time[start + i].edt;
    }
    return 0;
}
double cbEditToOrg(VSHostCtx* c, double t) {       // 0x10017e20 → 0x10025890
    Item* it = itemOf(c);
    return it ? it->editToOrg(t, &g_stretchHint[c->itemIndex]) : 0.0;
}
double cbOrgToEdit(VSHostCtx* c, double t) {       // 0x10017e80 → 0x100259f0
    Item* it = itemOf(c);
    return it ? it->orgToEdit(t, &g_stretchHint[c->itemIndex]) : 0.0;
}
int32_t cbSetStretchHint(VSHostCtx* c, int32_t v) { // 0x10017e00
    if (!c) return 1;
    if (c->itemIndex >= 0 && c->itemIndex < kMaxItems) g_stretchHint[c->itemIndex] = v;
    return 0;
}
int32_t cbGetTempDir(VSHostCtx* c, uint32_t size, char* buf) { // 0x10017d70
    if (!c || !buf || size == 0) return 1;
    // [관찰] 원본은 전역 문자열(DAT_100a27f0)을 그대로 준다. 비어 있으면 작업 폴더에 캐시가 생긴다.
    std::snprintf(buf, size, "%s", g_tempDir.c_str());
    return 0;
}
int32_t cbGetTempPrefix(VSHostCtx* c, uint32_t size, char* buf) { // 0x10017da0
    if (!c || !buf || size == 0) return 1;
    // [관찰] 원본 실행 결과 "eetmp_0_3_1_" = (0, synthMode(엔진 슬롯), 아이템 id). 첫 값은 [미확인]
    Item* it = itemOf(c);
    Project* p = projOf(c);
    const int mode = it ? it->hdr.synthMode : 0;
    const int id = (p && c->itemIndex >= 0 && c->itemIndex < kMaxItems) ? p->prjItems[c->itemIndex].id : 0;
    std::snprintf(buf, size, "eetmp_%d_%d_%d_", 0, mode, id);
    return 0;
}
int32_t cbLog(VSHostCtx* c, const char* msg) {     // 0x10017ee0 → AddLogData
    if (c && msg) std::fprintf(stderr, "[engine] %s\n", msg);
    return 0;
}
int32_t cbQuery(VSHostCtx* c, int32_t code, void* inout) { // 0x10017f00
    Item* it = itemOf(c);
    uint32_t* io = (uint32_t*)inout;
    if (!it || !io) return 0;
    switch ((uint32_t)code) {
    case VSQ_PITCH_RANGE:   io[0] = it->hdr.pitchLow; io[1] = it->hdr.pitchWidth; return 0;
    case VSQ_ANALYZE_FLAGS: io[0] = it->hdr.engineFlags; return 0;
    case VSQ_SET_FRAME_1C:
        if ((int32_t)io[0] >= 0 && (int32_t)io[0] < it->hdr.nCtrlPnt) it->ctrl[io[0]].brightness = (int16_t)io[1];
        return 0;
    case VSQ_ANALYZE_MODE:  io[0] = it->hdr.analyzeMode; return 0;
    case VSQ_FRAME_PITCH: {
        int32_t i = (int32_t)io[0];
        io[1] = (i >= 0 && i < it->hdr.nCtrlPnt && it->ctrl[i].fixEdit == 0) ? (uint32_t)(int32_t)it->ctrl[i].pitOrg : 0;
        return 0;
    }
    }
    return 0;
}

const VSHostCallbacks kCallbacks = {
    cbGetFrameCount, cbGetFrames, cbGetStretchCount, cbGetStretchPoints,
    cbEditToOrg, cbOrgToEdit, cbSetStretchHint,
    cbGetTempDir, cbGetTempPrefix, cbLog, cbQuery,
};

bool g_engineInit = false;
void ensureEngine() {
    if (g_engineInit) return;
    W4VSInitParam ip{8, (uint32_t)kProjectKey};   // [관찰] LoadEngineDll
    W4VS_Initialize(&ip);
    g_engineInit = true;
}

// 아이템마다 엔진에 넘길 컨텍스트. 엔진이 포인터를 보관하므로 주소가 고정돼야 한다.
VSHostCtx g_ctx[kMaxItems];

void openEngine(Project& p, int idx) {
    Item* it = p.items[idx].get();
    if (!it || it->engine) return;
    ensureEngine();
    g_ctx[idx].project = &p;
    g_ctx[idx].itemIndex = idx;
    it->engine = W4VS_OpenWaveFile(it->fileName.c_str(), &kCallbacks, &g_ctx[idx]);
}

int16_t rd16(const uint8_t* p) { return (int16_t)(p[0] | (p[1] << 8)); }

} // namespace

// ---- WAV ------------------------------------------------------------------
bool ReadWave(const char* path, std::vector<double>& stereo, int& fs, int& channels) {
    FILE* fp = std::fopen(path, "rb");
    if (!fp) return false;
    std::vector<uint8_t> b;
    std::fseek(fp, 0, SEEK_END);
    long sz = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    if (sz < 44) { std::fclose(fp); return false; }
    b.resize((size_t)sz);
    size_t got = std::fread(b.data(), 1, b.size(), fp);
    std::fclose(fp);
    if (got != b.size() || std::memcmp(b.data(), "RIFF", 4) || std::memcmp(b.data() + 8, "WAVE", 4)) return false;
    int fmt = 0, bits = 0;
    channels = 0;
    size_t pos = 12;
    const uint8_t* data = nullptr;
    size_t dataLen = 0;
    while (pos + 8 <= b.size()) {
        const uint32_t len = get32(&b[pos + 4]);
        const uint8_t* c = &b[pos + 8];
        if (!std::memcmp(&b[pos], "fmt ", 4) && len >= 16) {
            fmt = rd16(c) & 0xffff;
            channels = rd16(c + 2);
            fs = (int)get32(c + 4);
            bits = rd16(c + 14);
            if (fmt == 0xfffe && len >= 26) fmt = rd16(c + 24) & 0xffff;   // WAVE_FORMAT_EXTENSIBLE
        } else if (!std::memcmp(&b[pos], "data", 4)) {
            data = c;
            dataLen = std::min<size_t>(len, b.size() - (pos + 8));
        }
        pos += 8 + len + (len & 1);
    }
    if (!data || channels < 1 || bits == 0) return false;
    const int bps = bits / 8;
    const size_t frames = dataLen / ((size_t)bps * channels);
    stereo.assign(frames * 2, 0.0);
    for (size_t i = 0; i < frames; ++i) {
        for (int ch = 0; ch < std::min(channels, 2); ++ch) {
            const uint8_t* s = data + (i * channels + ch) * bps;
            double v = 0;
            if (fmt == 3 && bits == 32) { float f; std::memcpy(&f, s, 4); v = f; }
            else if (fmt == 3 && bits == 64) { std::memcpy(&v, s, 8); }
            else if (bits == 8) v = (s[0] - 128) / 128.0;
            else if (bits == 16) v = rd16(s) / 32768.0;
            else if (bits == 24) v = (double)((int32_t)((s[0] << 8) | (s[1] << 16) | ((uint32_t)s[2] << 24)) >> 8) / 8388608.0;
            else if (bits == 32) v = (int32_t)get32(s) / 2147483648.0;
            stereo[2 * i + ch] = v;
        }
        if (channels == 1) stereo[2 * i + 1] = stereo[2 * i];
    }
    return true;
}

// ---- Item -----------------------------------------------------------------
Item::~Item() {
    if (engine) W4VS_CloseWaveFile(engine);
}

int32_t Item::editSample() const {
    return time.empty() ? 0 : (int32_t)time.back().edt;
}

// [관찰] 0x10025890: t(편집)를 [0, 마지막 edt]로 자르고 edt 열에서 구간을 찾아 org로 보간.
// synthMode 4(리듬)는 구간을 늘이지 않고 리듬 경계(item+0x254) 앞뒤를 통째로 옮긴다.
double Item::editToOrg(double t, int* seg, double* slope) const {
    const int n = (int)time.size();
    if (n < 2) return t;
    int i = seg ? *seg : 0;
    if (i < 0 || i > n - 2) i = 0;
    if (time[i].edt > t || t > time[i + 1].edt) {
        if (0.0 > t) t = 0.0;
        else { const double last = time[n - 1].edt; t = last < t ? last : t; }
        if (time[0].edt > t) i = 0;
        else {
            i = n - 2;
            for (int k = 0; k < n - 1; ++k)
                if (!(t < time[k].edt) && time[k + 1].edt >= t) { i = k; break; }
        }
    }
    if (seg) *seg = i;
    const double o0 = time[i].org, e0 = time[i].edt, o1 = time[i + 1].org, e1 = time[i + 1].edt;
    const double dOrg = o1 - o0, dEdt = e1 - e0;
    if (slope) *slope = dEdt / dOrg;
    if (hdr.synthMode != 4) return dEdt > 0.0 ? (t - e0) / dEdt * dOrg + o0 : o0;
    const double B = rhythmAt(i), sa = e0 - o0, sb = e1 - o1;
    if (!(dEdt < dOrg)) {
        if (B + sa > t) return t - sa;
        if (t > B + sb) return t - sb;
        return B;
    }
    return (B + sb > t) ? t - sa : t - sb;
}

// [관찰] 0x100259f0: org 열에서 구간을 찾아 edt로 보간 (자르지 않음). synthMode 4는 리듬 경계 기준 이동.
double Item::orgToEdit(double t, int* seg) const {
    const int n = (int)time.size();
    if (n < 2) return t;
    int i = seg ? *seg : 0;
    if (i < 0 || i > n - 2) i = 0;
    if (time[i].org > t || t > time[i + 1].org) {
        if (time[0].org > t) i = 0;
        else {
            i = n - 2;
            for (int k = 0; k < n - 1; ++k)
                if (!(t < time[k].org) && time[k + 1].org >= t) { i = k; break; }
        }
    }
    if (seg) *seg = i;
    const double o0 = time[i].org, e0 = time[i].edt, o1 = time[i + 1].org, e1 = time[i + 1].edt;
    const double dOrg = o1 - o0, dEdt = e1 - e0;
    if (hdr.synthMode != 4) return dOrg > 0.0 ? (t - o0) / dOrg * dEdt + e0 : e0;
    const double B = rhythmAt(i), sa = e0 - o0, sb = e1 - o1;
    if (!(dEdt < dOrg)) return t + (B > t ? sa : sb);
    double x;
    if (B > t) {
        const double p = B + sb, q = sa + t;
        x = p < q ? p : q;            // MINSD
    } else {
        x = sb + t;
    }
    return e0 > x ? e0 : x;           // MAXSD
}

void UpdateRhythmTimeCtrl(Item& it) {     // [관찰] 0x10021a20
    const int n = (int)it.time.size();
    if ((int)it.rhythm.size() < n) it.rhythm.assign((size_t)n + 0x20, 0.0);
    const int nf = (int)it.ctrl.size();
    const int fs = it.hdr.sampFreq, cps = it.hdr.ctrlPntPs;
    for (int j = 0; j < n - 1; ++j) {
        const double o0 = it.time[j].org, o1 = it.time[j + 1].org;
        int f0 = (int)(((double)cps * o0) / (double)fs);
        int f1 = (int)(((double)cps * o1) / (double)fs);
        if (f0 < 0) f0 = 0; else if (f0 >= nf) f0 = nf;
        if (f1 < 0) f1 = 0; else if (f1 >= nf) f1 = nf;
        int m = (f1 + f0) / 2, best = m;
        if (m < f1) {
            double lo = it.ctrl[(size_t)m].dynOrg;
            for (int k = m; k < f1; ++k)
                if (it.ctrl[(size_t)k].dynOrg < lo) { best = k; lo = it.ctrl[(size_t)k].dynOrg; }
        }
        const double v = (double)((int32_t)((uint32_t)fs * (uint32_t)best) / cps);
        double r = o0;
        if (o0 <= v) { r = o1; if (v <= o1) r = v; }
        it.rhythm[(size_t)j] = r;
    }
}

void SetPitchArray(Item& it, const int32_t* cents, int32_t count, double stepSamples) {
    it.pitchArray = cents;
    it.pitchArrayCount = count;
    it.pitchArrayStep = stepSamples;
}

// ---- 프로젝트 ---------------------------------------------------------------
int32_t AddTrack(Project& p) {          // [관찰] 0x1001bb80
    const int i = p.hdr.nTrack;
    if (i >= kMaxTracks) return kErrLimit;
    p.hdr.nTrack = i + 1;
    Track& t = p.tracks[i];
    t = Track{};
    std::snprintf(t.name, sizeof(t.name), "Track%03d", i + 1);
    t.volume = 1.0;
    return kOk;
}

int32_t CreateProject(std::unique_ptr<Project>& out) {   // [관찰] 0x1001c6f0
    out = std::make_unique<Project>();
    ProjectHeader& h = out->hdr;
    h.sampFreq = 44100;
    h.beatNum = 4;
    h.beatDen = 4;
    h.tempo = 120.0;
    h.masterVolume = 1.0;
    h._34 = 16;
    h._38 = 2;
    AddTrack(*out);
    out->tracks[0].select = 1;   // [관찰] piVar1[0x56] = 1 (= 프로젝트 +0x158 = 트랙0 +0x58)
    return kOk;
}

static int32_t createItem(std::unique_ptr<Item>& out, const char* path, int projectFs) {
    // [관찰] CreateItemInit 0x10020120 / CreateItemTerm 0x10020be0 (SMF 경로는 제외)
    auto it = std::make_unique<Item>();
    int fs = 0, ch = 0;
    if (!ReadWave(path, it->wave, fs, ch)) return kErrOpen;
    if (fs != projectFs) return kErrSampRate;
    it->fileName = path;
    ItemHeader& h = it->hdr;
    h.orgSample = (int32_t)(it->wave.size() / 2);
    h.sampFreq = fs;
    h.channel = ch;
    h.smf = 0;
    h.flags = 3;
    h.pitchLow = 0x18;      // [관찰] 분석 파라미터가 비어 있으면 24 / 84
    h.pitchWidth = 0x54;
    h.analyzeMode = 2;     // [관찰] AddPrjItem → AddPrjItemEx(..., 0x18, 0x54, 0, 2)
    h.synthMode = 1;
    h._136 = 60;
    h._13a = -40;
    h._13c = -10;
    h._13e = 2500;
    h.ctrlPntPs = kFramesPerSecond;
    int n = (int)((double)h.orgSample * 200.0 / fs);   // [관찰] (samples*200)/fs, 최소 1
    if (n < 1) n = 1;
    h.nCtrlPnt = n;
    it->ctrl.assign(n, CtrlPnt{});
    h.nTimeCtrl = 2;
    it->time = {{0.0, 0.0}, {(double)h.orgSample, (double)h.orgSample}};
    ana::AnalyzeItem(*it, h.analyzeMode, 0);   // [관찰] CreateItemAnalyze / CreateItemTerm
    UpdateRhythmTimeCtrl(*it);                  // [관찰] CreateItemTerm 끝
    DetectNote(*it);                            // [관찰] CreateItemTerm
    out = std::move(it);
    return kOk;
}

int32_t AddItem(Project& p, const char* path, int32_t track, double offsetSamples, int32_t* index) {
    if (!path || track < 0 || track >= p.hdr.nTrack) return kErrArg;
    const int idx = p.hdr.nItem;
    if (idx >= kMaxItems) return kErrLimit;
    std::unique_ptr<Item> it;
    int32_t r = createItem(it, path, p.hdr.sampFreq);
    if (r != kOk) return r;
    PrjItem& pi = p.prjItems[idx];
    pi = PrjItem{};
    std::snprintf(pi.path, sizeof(pi.path), "%s", path);
    // [관찰] AddPrjItemInit: id = FUN_1001af40 (빈 번호), freqA4 = 440
    int id = 1;
    for (bool used = true; used; ) {
        used = false;
        for (int k = 0; k < p.hdr.nItem; ++k) if (p.prjItems[k].id == id) { used = true; ++id; break; }
    }
    pi.id = id;
    pi.freqA4 = 440.0;
    pi.track = track;
    pi.offset = offsetSamples;
    p.items[idx] = std::move(it);
    p.hdr.nItem = idx + 1;
    if (index) *index = idx;
    return kOk;
}

// ---- 아이템 블록 --------------------------------------------------------------
std::vector<uint8_t> SaveItem(const Item& it) {     // [관찰] 0x100215c0
    std::vector<uint8_t> b;
    put32(b, kTagItmp); put32(b, 0x100); putBytes(b, &it.hdr, 0x100);
    for (const CtrlPnt& c : it.ctrl) { put32(b, kTagCtrp); put32(b, 0x60); putBytes(b, &c, 0x60); }
    for (const TimeCtrl& t : it.time) { put32(b, kTagTime); put32(b, 0x10); putBytes(b, &t, 0x10); }
    if (!it.spct.empty()) { put32(b, kTagSpct); put32(b, (uint32_t)it.spct.size()); putBytes(b, it.spct.data(), it.spct.size()); }
    if (it.hdr.nNote > 0) {
        const size_t n = (size_t)it.hdr.nNote * kNoteSize;
        put32(b, kTagNote); put32(b, (uint32_t)n); putBytes(b, it.notes.data(), n);
    }
    if (it.hdr.nLabel > 0) {
        const size_t n = (size_t)it.hdr.nLabel * kLabelSize;
        put32(b, kTagLabl); put32(b, (uint32_t)n); putBytes(b, it.labels.data(), n);
    }
    return b;
}

int32_t OpenItem(std::unique_ptr<Item>& out, const char* path, const uint8_t* data, size_t size) { // [관찰] 0x10020fe0
    if (!data || size < 8 + 0x100) return kErrFormat;
    auto it = std::make_unique<Item>();
    it->fileName = path ? path : "";
    std::memcpy(&it->hdr, data + 8, 0x100);
    if (it->hdr.synthMode < 0 || it->hdr.synthMode > 0x1f) it->hdr.synthMode = 1;
    size_t pos = 8 + get32(data + 4);
    const int nc = std::max(0, it->hdr.nCtrlPnt), nt = std::max(0, it->hdr.nTimeCtrl);
    it->ctrl.assign(nc, CtrlPnt{});
    for (int i = 0; i < nc; ++i) {          // 원본은 태그를 확인하지 않고 청크 크기만큼 건너뛴다
        if (pos + 8 + 0x60 > size) return kErrFormat;
        std::memcpy(&it->ctrl[i], data + pos + 8, 0x60);
        pos += 8 + get32(data + pos + 4);
    }
    it->time.assign(nt, TimeCtrl{});
    for (int i = 0; i < nt; ++i) {          // 원본은 0x18 고정 간격
        if (pos + 0x18 > size) return kErrFormat;
        std::memcpy(&it->time[i], data + pos + 8, 0x10);
        pos += 0x18;
    }
    while (pos + 8 <= size) {
        const uint32_t tag = get32(data + pos), len = get32(data + pos + 4);
        const uint8_t* c = data + pos + 8;
        if (pos + 8 + len > size) break;
        // [관찰] 0x10020fe0: 용량 = max(개수, 0x20)·max(개수, 0x100), 개수만큼 복사
        if (tag == kTagLabl) {
            const int n = std::max(0, it->hdr.nLabel);
            it->labels.assign((size_t)std::max(n, 0x20) * kLabelSize, 0);
            std::memcpy(it->labels.data(), c, std::min<size_t>(len, (size_t)n * kLabelSize));
        } else if (tag == kTagNote) {
            const int n = std::max(0, it->hdr.nNote);
            it->notes.assign((size_t)std::max(n, 0x100) * kNoteSize, 0);
            std::memcpy(it->notes.data(), c, std::min<size_t>(len, (size_t)n * kNoteSize));
        }
        else if (tag == kTagSpct) it->spct.assign(c, c + len);
        pos += 8 + len;
    }
    // 원음 다시 읽기 (원본: FUN_1000db70 파형 객체 생성)
    int fs = 0, ch = 0;
    if (path && *path && !ReadWave(path, it->wave, fs, ch)) return kErrOpen;
    UpdateRhythmTimeCtrl(*it);                  // [관찰] OpenItem 끝
    out = std::move(it);
    return kOk;
}

int32_t SaveProject(Project& p, const char* path) {   // [관찰] 0x1001cf10
    if (!path) return kErrArg;
    std::vector<uint8_t> body;
    p.hdr.key = kProjectKey;
    put32(body, kTagPRJP); put32(body, 0x100); putBytes(body, &p.hdr, 0x100);
    for (int t = 0; t < p.hdr.nTrack; ++t) { put32(body, kTagTRKP); put32(body, 0x100); putBytes(body, &p.tracks[t], 0x100); }
    for (int i = 0; i < p.hdr.nItem; ++i) {
        PrjItem pi = p.prjItems[i];
        if (p.hdr.flags & 1) {
            std::string rel = toRelative(pi.path, path);
            std::memset(pi.path, 0, sizeof(pi.path));
            std::snprintf(pi.path, sizeof(pi.path), "%s", rel.c_str());
        }
        put32(body, kTagITMP); put32(body, 0x200); putBytes(body, &pi, 0x200);
    }
    for (int i = 0; i < p.hdr.nItem; ++i) {
        std::vector<uint8_t> d = p.items[i] ? SaveItem(*p.items[i]) : std::vector<uint8_t>{};
        put32(body, kTagITMD); put32(body, (uint32_t)d.size()); putBytes(body, d.data(), d.size());
    }
    std::vector<uint8_t> file;
    put32(file, kTagVSPD); put32(file, 8);
    put32(file, kFileVersion); put32(file, (uint32_t)(body.size() + 16));   // [관찰] GetPrjSaveSize = 파일 전체 크기
    putBytes(file, body.data(), body.size());
    FILE* fp = std::fopen(path, "wb");
    if (!fp) return kErrOpen;
    const bool ok = std::fwrite(file.data(), 1, file.size(), fp) == file.size();
    std::fclose(fp);
    if (!ok) { std::remove(path); return kErrWrite; }
    return kOk;
}

int32_t OpenProject(std::unique_ptr<Project>& out, const char* path) {   // [관찰] 0x1001c790
    if (!path) return kErrArg;
    FILE* fp = std::fopen(path, "rb");
    if (!fp) return kErrOpen;
    std::vector<uint8_t> b;
    std::fseek(fp, 0, SEEK_END);
    long sz = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    b.resize(sz > 0 ? (size_t)sz : 0);
    size_t got = std::fread(b.data(), 1, b.size(), fp);
    std::fclose(fp);
    if (got != b.size() || b.size() < 16 || get32(&b[0]) != kTagVSPD) return kErrFormat;
    const int32_t ver = (int32_t)get32(&b[8]);
    if ((ver != 1 && ver != 2) || get32(&b[12]) != b.size()) return kErrFormat;

    auto p = std::make_unique<Project>();
    int nPrj = 0, nTrk = 0, nItm = 0;
    std::vector<std::pair<size_t, size_t>> itmd;
    for (size_t pos = 0; pos + 8 <= b.size();) {
        const uint32_t tag = get32(&b[pos]), len = get32(&b[pos + 4]);
        const uint8_t* c = &b[pos + 8];
        if (pos + 8 + len > b.size()) return kErrFormat;
        if (tag == kTagPRJP) { std::memcpy(&p->hdr, c, std::min<size_t>(len, 0x100)); ++nPrj; }
        else if (tag == kTagTRKP) { if (nTrk < kMaxTracks) std::memcpy(&p->tracks[nTrk], c, std::min<size_t>(len, 0x100)); ++nTrk; }
        else if (tag == kTagITMP) {
            if (nItm < kMaxItems) {
                PrjItem& pi = p->prjItems[nItm];
                std::memcpy(&pi, c, std::min<size_t>(len, 0x200));
                pi.path[sizeof(pi.path) - 1] = 0;
                std::string abs = fromRelative(pi.path, path);
                std::memset(pi.path, 0, sizeof(pi.path));
                std::snprintf(pi.path, sizeof(pi.path), "%s", abs.c_str());
            }
            ++nItm;
        }
        else if (tag == kTagITMD) itmd.emplace_back(pos + 8, len);
        pos += 8 + len;   // 첫 청크(VSPD, 길이 8)도 같은 방식으로 건너뛴다
    }
    if (nPrj != 1 || nTrk > kMaxTracks || nItm > kMaxItems || (int)itmd.size() != nItm) return kErrFormat;
    p->hdr.nTrack = nTrk;
    p->hdr.nItem = nItm;
    for (int i = 0; i < nItm; ++i) {
        int32_t r = OpenItem(p->items[i], p->prjItems[i].path, &b[itmd[i].first], itmd[i].second);
        if (r != kOk) return r;
    }
    out = std::move(p);
    return kOk;
}

void SetTempDir(const char* dir) { g_tempDir = dir ? dir : ""; }

void UpdateItemTable(Project& p) {
    for (int i = 0; i < p.hdr.nItem; ++i) openEngine(p, i);
}

// ---- 믹스다운 [관찰] 0x100182f0 (모드 0 = 일반 재생 경로) --------------------
const VSHostCallbacks* HostCallbacks() { return &kCallbacks; }

// ---- 모핑 (synthMode 8) [관찰] 0x100182f0 뒷부분 ----------------------------------
// 모핑 트랙(+0x64 != 0)의 synthMode 8 아이템마다 엔진 SynthesizeW로 프레임 파라미터(F0·스펙트럼·비주기성·가중치)를
// 받아 가중 평균(F0는 산술, 스펙트럼은 로그 영역)한 1프레임을 vslib 안의 WORLD 실시간 합성기에 넣는다.
// 합성기: InitializeSynthesizer(fs, 5ms, fft, 버퍼 64, 포인터 100) [관찰] 0x1001c330
struct MorphSynth {
    WorldSynthesizer synth{};
    int fs = 0, fft = 0;
    std::vector<double> spec, ap;      // project+0x85260 / +0x85264 (모든 프레임이 같은 버퍼를 가리킨다)
    double* specPtr = nullptr;
    double* apPtr = nullptr;
    double f0 = 0.0;                   // project+0x85268
    double leftover[0x80] = {};        // project+0x85250 블록 끝을 넘은 64샘플 조각 (게인 적용됨)
    int nLeft = 0;                     // +0x85254
    int nextPos = 0;                   // +0x85258
    ~MorphSynth() { if (fs) DestroySynthesizer(&synth); }
};

namespace {
// [관찰] 원본 WORLD(vslib에 정적 링크)의 randn 상태는 전역 하나이고 Refresh에서 다시 시드하지 않는다.
RandnState g_morphRng = [] { RandnState r; randn_reseed(&r); return r; }();

MorphSynth& morphSynth(Project& p) {
    if (!p.morph || p.morph->fs != p.hdr.sampFreq) {
        auto m = std::make_shared<MorphSynth>();
        m->fs = p.hdr.sampFreq;
        // [관찰] fft = (int)pow(2, 1 + (int)(log(3fs/71 + 1)/log 2))
        m->fft = (int)crt::pow(2.0, 1.0 + (int)(crt::log(3.0 * m->fs / 71.0 + 1.0) / crt::log(2.0)));
        InitializeSynthesizer(m->fs, 5.0, m->fft, 64, 100, &m->synth);
        m->spec.assign((size_t)m->fft, 0.0);
        m->ap.assign((size_t)m->fft, 0.0);
        m->specPtr = m->spec.data();
        m->apPtr = m->ap.data();
        p.morph = std::move(m);
    }
    return *p.morph;
}

void refreshMorph(MorphSynth& m) {
    RefreshSynthesizer(&m.synth);
    m.synth.randn_state = g_morphRng;
}

void trackGain(const Track& T, int mode, double& gl, double& gr) {
    gl = gr = 1.0;
    if (mode == 5) return;
    gl = gr = T.volume;
    if (T.pan > 0) gl = T.volume * (1.0 - T.pan);
    else if (T.pan < 0) gr = (T.pan + 1.0) * T.volume;
    if (T.invPhase) { gl = -gl; gr = -gr; }
}

void mixMorph(Project& p, double* out, std::vector<double>& trackBuf, int pos, int count,
              const MixMode& mm, bool anySolo) {
    MorphSynth& m = morphSynth(p);
    const int fft = m.fft, half = fft / 2;
    int cur = pos;
    if (pos == m.nextPos) {
        if (m.nLeft > 0) {
            const int k = std::min(m.nLeft, count);
            for (int s = 0; s < k; ++s) { out[2 * s] = m.leftover[2 * s]; out[2 * s + 1] = m.leftover[2 * s + 1]; }
            cur = pos + k;
            m.nLeft = 0;
        }
    } else {
        refreshMorph(m);
        m.nLeft = 0;
    }
    // [관찰] 프레임 결과는 호출 사이에서 이어 쓴다 (엔진이 안 채우면 앞 값). 초기 F0·가중치 71
    VSSynthFrame fr{};
    fr.f0 = 71.0;
    fr.gain3 = 71.0;
    double* spec = m.spec.data();
    double* ap = m.ap.data();
    do {
        int outTrack = 0x3f;
        for (int j = 0; j <= half; ++j) { spec[j] = 0.0; ap[j] = 0.0; }
        int nRest = 0;
        double f0Num = 0.0, f0Den = 0.0, wSum = 0.0, specW = 0.0, restW = 0.0;
        for (int pass = 0; pass < 2; ++pass) {
            if (pass == 1 && nRest > 0) {
                const double r = (1.0 - wSum) / (double)nRest;
                restW = 0.0 <= r ? r : 0.0;
            }
            for (int i = 0; i < p.hdr.nItem; ++i) {
                Item* it = p.items[i].get();
                const PrjItem& pi = p.prjItems[i];
                const int start = mm.mode == 5 ? 0 : (int)pi.offset;
                const int len = it ? it->editSample() : 0;
                if (cur < start || len + start <= cur) continue;
                const int tr = pi.track;
                const Track& T = p.tracks[tr];
                switch (mm.mode) {
                case 0: if ((anySolo && !T.solo) || T.mute) continue; break;
                case 1: if (!T.select) continue; break;
                case 2: if (!pi.selected) continue; break;
                case 3: if (tr != mm.track) continue; break;
                case 4: case 5: if (i != mm.item) continue; break;
                default: break;
                }
                if (T.morph == 0 || it->hdr.synthMode != 8) continue;
                const uint32_t opt = (uint32_t)pi.option;
                if (pass == 0 && (opt & 4)) { ++nRest; continue; }
                if (pass == 1 && !(opt & 4)) continue;
                openEngine(p, i);
                if (it->engine) W4VS_SynthesizeW(it->engine, &kCallbacks, &g_ctx[i], cur - start, &fr);
                double w = fr.gain3;
                if (pass == 0) wSum += w;
                else w = restW;
                if (fr.f0 > 0.0) {
                    double fw = 1.0;
                    if (opt & 1) fw = 0.0;
                    if (T.morphFlags & 1) fw = 0.0;
                    f0Num += w * fr.f0 * fw;
                    f0Den += fw * w;
                }
                double sw = 1.0;
                if (opt & 2) sw = 0.0;
                if (T.morphFlags & 2) sw = 0.0;
                sw *= w;
                specW += sw;
                if (fr.spectrum && fr.aperiodicity) {
                    if (sw == 1.0) {
                        for (int j = 0; j <= half; ++j) spec[j] = crt::log(fr.spectrum[j]) + spec[j];
                        for (int j = 0; j <= half; ++j) ap[j] = crt::log(fr.aperiodicity[j] * fr.spectrum[j]) + ap[j];
                    } else if (sw > 0.0) {
                        for (int j = 0; j <= half; ++j) spec[j] = crt::log(fr.spectrum[j]) * sw + spec[j];
                        for (int j = 0; j <= half; ++j) ap[j] = crt::log(fr.aperiodicity[j] * fr.spectrum[j]) * sw + ap[j];
                    }
                }
                if (tr < outTrack) outTrack = tr;
            }
        }
        if (f0Den == 0.0 || specW == 0.0) {
            cur += fft;   // [관찰] 모핑 프레임이 없으면 fft 크기만큼 건너뛴다
            continue;
        }
        m.f0 = f0Num / f0Den;
        if (m.f0 < 71.0) m.f0 = 71.0;
        const double inv = 1.0 / specW;
        for (int j = 0; j <= half; ++j) spec[j] = crt::exp(inv * spec[j]);
        for (int j = 0; j <= half; ++j) ap[j] = crt::exp(inv * ap[j]) / spec[j];
        AddParameters(&m.f0, 1, &m.specPtr, &m.apPtr, &m.synth);
        double gl, gr;
        trackGain(p.tracks[outTrack], mm.mode, gl, gr);
        bool done = false;
        m.synth.randn_state = g_morphRng;
        while (Synthesis2(&m.synth)) {
            g_morphRng = m.synth.randn_state;
            int n = 0x40;
            if (count < 0x40 - pos + cur) n = count - cur + pos;
            double* tb = &trackBuf[((size_t)outTrack * count + (cur - pos)) * 2];
            const double* b = m.synth.buffer;
            for (int s = 0; s < n; ++s) {
                tb[2 * s] = gl * b[s] + tb[2 * s];
                tb[2 * s + 1] = gr * b[s] + tb[2 * s + 1];
            }
            cur += n;
            if (cur - pos == count) {
                m.nextPos = pos + count;
                if (n < 0x40) {
                    m.nLeft = 0x40 - n;
                    for (int k = 0; k < m.nLeft; ++k) {
                        m.leftover[2 * k] = gl * b[n + k];
                        m.leftover[2 * k + 1] = gr * b[n + k];
                    }
                } else {
                    m.nLeft = 0;
                }
                done = true;
                break;
            }
        }
        g_morphRng = m.synth.randn_state;
        if (done || cur - pos == count) break;
        if (IsLocked(&m.synth)) break;
    } while (cur - pos < count);
}
} // namespace

namespace {
// [관찰] 0x100182f0 끝: fs/100 샘플 블록마다 |L|·|R| 최대. 블록 수 = count/(fs/100), 0이면 1
void blockLevels(const double* buf, int32_t count, int fs, double* dst) {
    const int blk = fs / 100;
    int nb = count / blk;
    if (nb == 0) nb = 1;
    else if (nb < 1) return;
    for (int b = 0, s0 = 0; b < nb; ++b, s0 += blk, dst += 0x82) {
        const int s1 = std::min(s0 + blk, count);
        double l = 0.0, r = 0.0;
        for (int s = s0; s < s1; ++s) {
            const double al = std::fabs(buf[2 * s]), ar = std::fabs(buf[2 * s + 1]);
            l = al <= l ? l : al;
            r = ar <= r ? r : ar;
        }
        dst[0] = l;
        dst[1] = r;
    }
}
} // namespace

void GetMixData(Project& p, double* out, int32_t pos, int32_t count, const MixMode& mm, double* peak, double* levels) {
    if (!out || count < 1) return;
    std::fill(out, out + 2 * (size_t)count, 0.0);
    if (peak) *peak = 0.0;
    bool anySolo = false;
    for (int t = 0; t < p.hdr.nTrack; ++t) if (p.tracks[t].solo) { anySolo = true; break; }

    std::vector<double> trackBuf((size_t)kMaxTracks * count * 2, 0.0);
    std::vector<double> itemBuf((size_t)count * 2), addBuf((size_t)count * 2);
    const int fs = p.hdr.sampFreq;
    for (int i = 0; i < p.hdr.nItem; ++i) {
        Item* it = p.items[i].get();
        const PrjItem& pi = p.prjItems[i];
        int start = mm.mode == 5 ? 0 : (int)pi.offset;
        int len = it ? it->editSample() : 0;
        if (mm.mode == 5 && mm.start < mm.end) { start = -mm.start; len = mm.end; }
        // [관찰] 범위 판정에 fs만큼 여유를 둔다
        if (pos + count + fs <= start || len + start + fs <= pos) continue;
        int local = pos - start, n = count, dst = 0;
        if (local < 0) { n += local; dst = -local; local = 0; }
        if (local + n > len) n = len - local;
        if (n < 0) dst = 0;
        if (n <= 0) continue;
        const int tr = pi.track;
        const Track& T = p.tracks[tr];
        switch (mm.mode) {
        case 0: if ((anySolo && !T.solo) || T.mute) continue; break;
        case 1: if (!T.select) continue; break;
        case 2: if (!pi.selected) continue; break;
        case 3: if (tr != mm.track) continue; break;
        case 4: case 5: if (i != mm.item) continue; break;
        default: break;
        }
        if (!it) continue;

        // [관찰] 내장 모드(0,1,2,4)는 GetSndData, 그 밖은 엔진(+engineFlags&4면 내장 출력을 더함).
        // 모핑 트랙의 엔진 아이템은 여기서는 내장 출력만 더한다 (모핑 합성은 따로).
        if (IsBuiltinSynthMode(it->hdr.synthMode)) {
            GetSndData(*it, itemBuf.data(), local, n);
        } else {
            std::fill(itemBuf.begin(), itemBuf.end(), 0.0);
            if (T.morph == 0) {
                openEngine(p, i);
                if (it->engine) W4VS_Synthesize(it->engine, &kCallbacks, &g_ctx[i], local, n, itemBuf.data());
            } else if (!(it->hdr.engineFlags & 4)) {
                continue;
            }
            if (it->hdr.engineFlags & 4) {
                GetSndData(*it, addBuf.data(), local, n);
                for (int s = 0; s < 2 * n; ++s) itemBuf[s] += addBuf[s];
            }
        }

        double gl = 1.0, gr = 1.0;
        if (mm.mode != 5) {   // [관찰] 팬: 양수면 왼쪽, 음수면 오른쪽을 줄임. 위상 반전은 부호
            gl = gr = T.volume;
            if (T.pan > 0) gl = T.volume * (1.0 - T.pan);
            else if (T.pan < 0) gr = (T.pan + 1.0) * T.volume;
            if (T.invPhase) { gl = -gl; gr = -gr; }
        }
        double* tb = &trackBuf[((size_t)tr * count + dst) * 2];
        for (int s = 0; s < n; ++s) {
            tb[2 * s] = gl * itemBuf[2 * s] + tb[2 * s];
            tb[2 * s + 1] = gr * itemBuf[2 * s + 1] + tb[2 * s + 1];
        }
    }
    mixMorph(p, out, trackBuf, pos, count, mm, anySolo);
    for (int t = 0; t < kMaxTracks; ++t) {
        const double* tb = &trackBuf[(size_t)t * count * 2];
        if (levels) blockLevels(tb, count, fs, levels + 2 * t);
        for (int s = 0; s < 2 * count; ++s) out[s] += tb[s];
    }
    const double mv = p.hdr.masterVolume;
    if (!peak) {
        if (mm.mode != 5) for (int s = 0; s < 2 * count; ++s) out[s] *= mv;
    } else {
        double pk = 0.0;
        for (int s = 0; s < count; ++s) {
            if (mm.mode != 5) { out[2 * s] *= mv; out[2 * s + 1] = mv * out[2 * s + 1]; }
            const double al = std::fabs(out[2 * s]), ar = std::fabs(out[2 * s + 1]);
            const double m1 = al <= pk ? pk : al;
            pk = ar <= m1 ? m1 : ar;
        }
        *peak = pk;
    }
    if (levels) blockLevels(out, count, fs, levels + 0x80);
}

// [관찰] 0x10019840 메트로놈: 박마다 fs*18/880 샘플 클릭, 첫 박 1760Hz, 나머지 880Hz
void AddMetronome(const Project& p, double* out, int32_t pos, int32_t count, int32_t type, double volume) {
    if (!(volume > 0) || !(p.hdr.tempo > 0)) return;
    const double fs = p.hdr.sampFreq;
    const double beat = fs * 60.0 / p.hdr.tempo;
    const int clickLen = type == 2 ? 4 : p.hdr.sampFreq * 18 / 880;
    int k = (int)(pos / beat);
    for (int b0 = (int)(k * beat); b0 < pos + count; b0 = (int)(++k * beat)) {
        const double period = fs / ((p.hdr.beatNum > 0 && k % p.hdr.beatNum == 0) ? 1760.0 : 880.0);
        for (int s = b0, j = 0; s < b0 + clickLen; ++s, ++j) {
            if (s < pos || s >= pos + count) continue;
            double v;
            if (type == 2) v = (j & 1) ? -volume : volume;
            else if (type == 1) { double x = j / period; v = 2.0 * ((x - (int)x) - 0.5) * volume; }
            else v = crt::sin(j * 6.283185307179586 / period) * volume;
            out[2 * (s - pos)] += v;
            out[2 * (s - pos) + 1] += v;
        }
    }
}

} // namespace vslib
