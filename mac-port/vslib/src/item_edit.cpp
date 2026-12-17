// item_edit.cpp — 아이템 편집 보조: 노트·라벨 표, 노트 검출, 어택 검출, time 제어점 추가, 아이템 복사
// 근거: vslib.dll 디컴파일 + 어셈블리 대조 (주소는 함수마다 주석). 구조 메모: docs/vslib_layout.md
//
// 노트(0x20)·라벨(0x60) 표는 원본처럼 "용량" 단위로 잡는다. 원본은 지운 칸을 비우지 않고
// 개수만 줄이며, 추가할 때 기록하지 않는 바이트(노트 +0x0a 이후 등)는 그 칸에 남아 있던 값을 그대로
// 쓴다. 저장 파일까지 원본과 같게 하려고 이 동작을 그대로 따른다.
#include "vslib.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "builtin_synth.h"
#include "msvc_math.h"

namespace vslib {

namespace {

inline int32_t rd32(const uint8_t* p) { int32_t v; std::memcpy(&v, p, 4); return v; }
inline void wr32(uint8_t* p, int32_t v) { std::memcpy(p, &v, 4); }
inline void wr16(uint8_t* p, int16_t v) { std::memcpy(p, &v, 2); }

inline int noteCap(const Item& it) { return (int)(it.notes.size() / kNoteSize); }
inline int labelCap(const Item& it) { return (int)(it.labels.size() / kLabelSize); }
inline uint8_t* noteAt(Item& it, int i) { return it.notes.data() + (size_t)i * kNoteSize; }
inline uint8_t* labelAt(Item& it, int i) { return it.labels.data() + (size_t)i * kLabelSize; }

inline int noteStart(Item& it, int i) { return rd32(noteAt(it, i)); }
inline int noteLen(Item& it, int i) { return rd32(noteAt(it, i) + 4); }

// [관찰] 0x100224e0 / 0x100226e0 이 노트를 둘로 나눌 때 앞쪽 노트에 쓰는 값
void setNoteHead(Item& it, int k, int start, int len) {
    if (k < it.hdr.nNote) {
        uint8_t* n = noteAt(it, k);
        wr32(n, start);
        wr32(n + 4, len);
        wr16(n + 8, 6000);
        n[10] = 0;
    }
}

inline int iabs(int v) { return v < 0 ? -v : v; }

// [관찰] 0x1000e060 정수 출력: (int)((R + L) * 16384.0), 범위 밖 0
inline int waveInt(const Item& it, long long i) {
    if (i < 0 || (size_t)(i * 2 + 1) >= it.wave.size()) return 0;
    return (int)((it.wave[(size_t)i * 2 + 1] + it.wave[(size_t)i * 2]) * 16384.0);
}

// ---- 노트 검출 보조 --------------------------------------------------------
// [관찰] 0x100224e0: 노트 안에서 다이내믹스가 크게 다시 올라가는 곳(어택)에서 노트를 나눈다.
void splitNotesByDynamics(Item& it) {
    if (it.hdr.nNote == 0) return;
    const CtrlPnt* c = it.ctrl.data();
    int k = 0;
    while (k != it.hdr.nNote) {
        bool split = false;
        if (k >= 0 && k < it.hdr.nNote) {
            const int start = noteStart(it, k), len = noteLen(it, k);
            if (len > 0x28) {
                for (int j = 0x14, i0 = start + 0x14; j < len - 0x14; ++j, ++i0) {
                    double mn = c[i0].dynOrg, mx = mn;
                    int mnIdx = i0, mxIdx = i0;
                    for (int t = 0; t < 0x14; ++t) {
                        const double d = c[i0 + t].dynOrg;
                        if (mn > d) { mn = d; mnIdx = i0 + t; }
                        if (d > mx) { mx = d; mxIdx = i0 + t; }
                    }
                    if (!(mx > mn + mn) || !(mxIdx > mnIdx)) continue;
                    // 가장 가파르게 오르는 프레임
                    int n = 0x28;
                    if (i0 + 0x28 > start + len) n = len - i0 + start;
                    double best = 0.0;
                    int pos = i0;
                    for (int t = 0; t < n; ++t) {
                        const int idx = i0 + t;
                        const double d = c[idx].dynOrg - c[idx - 1].dynOrg;
                        if (d > best) { best = d; pos = idx; }
                    }
                    if (pos > start + len - 10) break;   // 다음 노트로
                    setNoteHead(it, k, start, pos - start);
                    AddNoteData(it, pos, len - pos + start, 6000);
                    split = true;                      // 같은 노트(앞쪽)를 다시 본다
                    break;
                }
            }
        }
        if (!split) ++k;
    }
}

// [관찰] 0x100226e0: 노트 안 피치가 다른 음으로 옮겨 가는 곳에서 노트를 나눈다.
void splitNotesByPitch(Item& it) {
    if (it.hdr.nNote == 0) return;
    static const int kThr[5]  = {30, 20, 15, 10, 7};    // [관찰] 0x10053200 + 7
    static const int kNeed[5] = {80, 56, 40, 28, 20};   // [관찰] 0x10053210 + 20
    int k = 0;
    while (k != it.hdr.nNote) {
        if (k < 0 || k >= it.hdr.nNote) { ++k; continue; }
        const int start = noteStart(it, k), len = noteLen(it, k);
        if (len <= 0x28) { ++k; continue; }
        const CtrlPnt* c = it.ctrl.data();
        std::vector<int> ip((size_t)len);
        std::vector<double> a((size_t)len), b((size_t)len);
        for (int i = 0; i < len; ++i) a[(size_t)i] = (double)c[start + i].pitOrg;
        // 가중 이동 평균 10회 (창 ±5, 가중치 max(0.1, 1 - |차|/100), 가운데 값은 두 번 들어간다)
        for (int rep = 0; rep < 10; ++rep) {
            for (int j = 0; j < len; ++j) {
                const double cv = a[(size_t)j];
                double wsum = 1.0, s = cv;
                for (int m = j - 5; m <= j + 5; ++m) {
                    if (m < 0 || m >= len) continue;
                    const double d = a[(size_t)m];
                    double w = 1.0 - std::fabs(cv - d) / 100.0;
                    w = 0.1 > w ? 0.1 : w;                 // MAXSD(0.1, w)
                    wsum += w;
                    s += d * w;
                }
                b[(size_t)j] = s / wsum;
            }
            a = b;
        }
        for (int i = 0; i < len; ++i) ip[(size_t)i] = (int)(a[(size_t)i] + 0.5);
        const int L = len - 0x14;
        int mn = ip[0x14], mx = mn;
        for (int i = 0x14; i < L; ++i) {
            const int v = ip[(size_t)i];
            mn = v >= mn ? mn : v;
            mx = v <= mx ? mx : v;
        }
        auto maxJumpSmoothed = [&]() {      // 0x10022b6e / 0x10022e28
            int best = 0, pos = start + 0x14;
            for (int i = 0x14; i < L; ++i) {
                const int d = iabs(ip[(size_t)i] - ip[(size_t)i - 1]);
                const int old = best;
                if (d > best) best = d;
                if (!(d <= old)) pos = start + i;
            }
            return pos;
        };
        int pos = -1;
        if (mx > mn + 0x96) {
            pos = maxJumpSmoothed();
        } else {
            // 원래 피치에서 가장 큰 프레임 간 점프 (80 cent 이상이면 그곳에서 나눔)
            const int lim = len - 10;
            if (lim > 10) {
                int best = 0, p = start + 10;
                for (int i = 10; i < lim; ++i) {
                    const int d = iabs((int)c[start + i].pitOrg - (int)c[start + i - 1].pitOrg);
                    const int old = best;
                    if (d > best) best = d;
                    if (!(d <= old)) p = start + i;
                }
                if (best >= 0x50) pos = p;
            }
            if (pos < 0 && lim > 10) {
                // 반음 격자 근처에 일정 시간 머무는 음이 둘 이상이면 나눔
                int note[5] = {-1, -1, -1, -1, -1}, cnt[5] = {0, 0, 0, 0, 0};
                int prev = -1, flag = 0;
                for (int i = 10; i < len - 10; ++i) {
                    const int pit = c[start + i].pitOrg;
                    const int nn = (pit + 50) / 100;
                    const int r = iabs(pit - nn * 100);
                    for (int m = 0; m < 5; ++m) {
                        if (r > kThr[m]) { note[m] = -1; cnt[m] = 0; }
                        else if (nn != note[m]) { note[m] = nn; cnt[m] = 0; }
                        else {
                            ++cnt[m];
                            if (cnt[m] >= kNeed[m]) {
                                if (prev == -1) prev = nn;
                                else if (nn != prev) flag = 1;
                            }
                        }
                    }
                }
                if (flag == 1) pos = maxJumpSmoothed();
            }
        }
        if (pos < 0) { ++k; continue; }
        setNoteHead(it, k, start, pos - start);
        AddNoteData(it, pos, len - pos + start, 6000);
        // 같은 k를 다시 본다
    }
}

} // namespace

// ---- 노트 표 -----------------------------------------------------------------
int32_t AddNoteData(Item& it, int32_t start, int32_t len, int16_t pitch) {   // [관찰] 0x10024a40
    int n = it.hdr.nNote;
    if (n == noteCap(it)) {
        std::vector<uint8_t> nb((size_t)(noteCap(it) + 0x100) * kNoteSize, 0);
        if (n > 0) std::memcpy(nb.data(), it.notes.data(), (size_t)n * kNoteSize);
        it.notes.swap(nb);
    }
    int at = n;
    while (at > 0 && !(noteStart(it, at - 1) <= start)) --at;
    it.hdr.nNote = n + 1;
    for (int i = n; i > at; --i) std::memcpy(noteAt(it, i), noteAt(it, i - 1), kNoteSize);
    uint8_t* r = noteAt(it, at);     // +0x0a 이후는 그 칸에 있던 값이 남는다
    wr32(r, start);
    wr32(r + 4, len);
    wr16(r + 8, pitch);
    return kOk;
}

int32_t DelNoteData(Item& it, int32_t idx) {     // [관찰] 0x10024b50
    if (idx < 0 || idx >= it.hdr.nNote) return 1;
    const int n = --it.hdr.nNote;
    for (int i = idx; i < n; ++i) std::memcpy(noteAt(it, i), noteAt(it, i + 1), kNoteSize);
    return kOk;
}

int32_t GetNoteData(const Item& it, int32_t idx, NoteData* out) {   // [관찰] 0x10024960
    if (!out || idx < 0 || idx >= it.hdr.nNote) return 1;
    const uint8_t* r = it.notes.data() + (size_t)idx * kNoteSize;
    out->start = rd32(r);
    out->length = rd32(r + 4);
    uint16_t p; std::memcpy(&p, r + 8, 2);
    out->pitch = p;
    out->flag = r[10];
    return kOk;
}

int32_t SetNoteData(Item& it, int32_t idx, const NoteData& d) {   // [관찰] 0x100249d0
    if (idx < 0 || idx >= it.hdr.nNote) return 1;
    uint8_t* r = noteAt(it, idx);
    wr32(r, d.start);
    wr32(r + 4, d.length);
    wr16(r + 8, (int16_t)d.pitch);
    r[10] = (uint8_t)d.flag;
    return kOk;
}

// [관찰] SetNotePitch 0x10022eb0: 노트 구간의 유성 프레임 편집 피치를 편집 다이내믹스로 가중 평균
void SetNotePitch(Item& it) {
    const int nf = it.hdr.nCtrlPnt;
    for (int k = 0; k < it.hdr.nNote; ++k) {
        uint8_t* r = noteAt(it, k);
        const int s = rd32(r);
        if (nf <= s) return;
        int n = nf - s;
        if (rd32(r + 4) + s <= nf) n = rd32(r + 4);
        if (s < n + s) {
            double sw = 0.0, sp = 0.0;
            for (int i = s; i < s + n; ++i) {
                const CtrlPnt& c = it.ctrl[(size_t)i];
                if (c.fixEdit == 0) {
                    sw += c.dynEdit;
                    sp += (double)(int)c.pitEdit * c.dynEdit;
                }
            }
            if (sw > 0.0) wr16(r + 8, (int16_t)(int)(sp / sw));
        }
    }
}

// [관찰] DetectNote 0x10022400: 편집 유성 구간마다 노트 → 다이내믹스 어택·피치 이동으로 나눔 → 피치
void DetectNote(Item& it) {
    for (int n = it.hdr.nNote, i = n - 1; n > 0; --n, --i) DelNoteData(it, i);
    const int nf = it.hdr.nCtrlPnt;
    int start = 0, prev = 0, cur = 0;
    for (int i = 0; i < nf; ++i) {
        cur = 1 - it.ctrl[(size_t)i].fixEdit;
        if (prev == 0) { if (cur == 1) start = i; }
        else if (prev == 1 && cur == 0) AddNoteData(it, start, i - start, 6000);
        prev = cur;
    }
    if (nf > 0 && cur == 1) AddNoteData(it, start, nf - start, 6000);
    splitNotesByDynamics(it);
    splitNotesByPitch(it);
    SetNotePitch(it);
}

// ---- 라벨 표 -----------------------------------------------------------------
int32_t AddLabel(Item& it, int32_t pos, int32_t len, const char text[0x40]) {   // [관찰] 0x10024d70
    int n = it.hdr.nLabel;
    if (n == labelCap(it)) {
        std::vector<uint8_t> nb((size_t)(labelCap(it) + 0x20) * kLabelSize, 0);
        if (n > 0) std::memcpy(nb.data(), it.labels.data(), (size_t)n * kLabelSize);
        it.labels.swap(nb);
    }
    int at = n;
    while (at > 0 && !(rd32(labelAt(it, at - 1)) <= pos)) --at;
    it.hdr.nLabel = n + 1;
    for (int i = n; i > at; --i) std::memcpy(labelAt(it, i), labelAt(it, i - 1), kLabelSize);
    uint8_t* r = labelAt(it, at);
    wr32(r, pos);
    wr32(r + 4, len);
    r[8] = 0;
    if (text) std::memcpy(r + 0x20, text, 0x40);
    else std::memset(r + 0x20, 0, 0x40);    // 원본은 memcpy_s 실패 경로(0으로 채움)
    return kOk;
}

int32_t DelLabel(Item& it, int32_t idx) {    // [관찰] 0x10024f20
    if (idx < 0 || idx >= it.hdr.nLabel) return 1;
    const int n = --it.hdr.nLabel;
    for (int i = idx; i < n; ++i) std::memcpy(labelAt(it, i), labelAt(it, i + 1), kLabelSize);
    return kOk;
}

int32_t GetLabel(const Item& it, int32_t idx, LabelData* out) {   // [관찰] 0x10024be0
    if (!out || idx < 0 || idx >= it.hdr.nLabel) return 1;
    const uint8_t* r = it.labels.data() + (size_t)idx * kLabelSize;
    out->pos = rd32(r);
    out->length = rd32(r + 4);
    out->flag = (int8_t)r[8];
    std::memcpy(out->text, r + 0x20, 0x40);
    return kOk;
}

int32_t SetLabel(Item& it, int32_t idx, const LabelData& d) {   // [관찰] 0x10024cb0
    if (idx < 0 || idx >= it.hdr.nLabel) return 1;
    uint8_t* r = labelAt(it, idx);
    wr32(r, d.pos);
    wr32(r + 4, d.length);
    r[8] = (uint8_t)d.flag;
    std::memcpy(r + 0x20, d.text, 0x40);
    return kOk;
}

// [관찰] SortIP_label 0x10024fb0: 시작 위치로 안정 정렬 (원본 MergeSort_int)
int32_t SortLabels(Item& it) {
    const int n = it.hdr.nLabel;
    if (n < 2) return kOk;
    std::vector<int> idx((size_t)n);
    for (int i = 0; i < n; ++i) idx[(size_t)i] = i;
    std::stable_sort(idx.begin(), idx.end(),
                     [&](int a, int b) { return rd32(labelAt(it, a)) < rd32(labelAt(it, b)); });
    std::vector<uint8_t> copy(it.labels.begin(), it.labels.begin() + (size_t)n * kLabelSize);
    for (int i = 0; i < n; ++i)
        std::memcpy(labelAt(it, i), copy.data() + (size_t)idx[(size_t)i] * kLabelSize, kLabelSize);
    return kOk;
}

// ---- time 제어점 ---------------------------------------------------------------
// [관찰] AddIP_tctrlTime 0x10023fc0: org가 들어갈 구간(앞 org < org < 뒤 org) 뒤에 끼워 넣는다
int32_t AddTimeCtrl(Item& it, double org, double edt) {
    const int n = it.hdr.nTimeCtrl;
    if (n < 2) return 1;
    int i = 1;
    while (org < it.time[(size_t)i - 1].org || org == it.time[(size_t)i - 1].org || it.time[(size_t)i].org <= org) {
        if (++i >= n) return 1;
    }
    it.time.insert(it.time.begin() + i, TimeCtrl{org, edt});
    it.hdr.nTimeCtrl = n + 1;
    return kOk;
}

// [관찰] DetectAttackTctrl 0x10024140: 편집 다이내믹스의 어택마다 파형으로 정확한 위치를 찾아
// time 제어점을 넣는다 (편집 위치는 현재 시간 대응 그대로). clear면 처음·끝 제어점만 남기고 지운다.
int32_t DetectAttackTctrl(Item& it, bool clear) {
    const int thr = it.hdr._136;     // [관찰] GetIP_attackThr
    if (clear) {
        for (int i = it.hdr.nTimeCtrl - 2; i >= 1; --i) {
            const int n = it.hdr.nTimeCtrl - 1;
            if (i < n) {
                it.hdr.nTimeCtrl = n;
                it.time.erase(it.time.begin() + i);
            }
        }
    }
    const int nf = it.hdr.nCtrlPnt;
    std::vector<double> dyn((size_t)std::max(nf, 0), 0.0), peak((size_t)std::max(nf, 0), 0.0);
    for (int i = 0; i < nf; ++i) dyn[(size_t)i] = it.ctrl[(size_t)i].dynEdit;
    // 1) 극대점 중 앞쪽 W프레임 최솟값의 factor배를 넘는 것
    const double factor = crt::pow(10.0, ((double)thr * 0.1 + 1.0) / 20.0);
    const int W = (100 - thr) / 10 + 1;
    for (int i = 0; i < nf - 2; ++i) {
        const double a = dyn[(size_t)i], b = dyn[(size_t)i + 1];
        if (!(b > a) || b < dyn[(size_t)i + 2]) continue;
        double m = a;
        for (int k = 1; k <= W; ++k)
            if (i >= k) { const double v = dyn[(size_t)(i - k)]; m = v < m ? v : m; }   // MINSD
        if (b > m * factor) peak[(size_t)i + 1] = b;
    }
    // 2) 50ms 안에서 더 큰 것만 남긴다
    const int rate = it.hdr.ctrlPntPs;
    const int d = rate * 50 / 1000;
    int last = -d;
    double lastV = 0.0;
    for (int j = 1; j < nf - 1; ++j) {
        const double v = peak[(size_t)j];
        if (!(v > 0.0)) continue;
        if (j >= last + d) { last = j; lastV = v; }
        else if (v > lastV) { peak[(size_t)last] = 0.0; last = j; lastV = peak[(size_t)j]; }
        else peak[(size_t)j] = 0.0;
    }
    // 3) 최댓값의 0.1배 미만 제거
    double mx = 0.0;
    for (int j = 1; j < nf - 1; ++j) { const double v = peak[(size_t)j]; mx = v > mx ? v : mx; }  // MAXSD
    const double lim = mx * 0.1;
    for (int j = 1; j < nf - 1; ++j) if (lim > peak[(size_t)j]) peak[(size_t)j] = 0.0;
    // 4) 파형에서 10ms 창 에너지 차가 가장 큰 곳
    const int fs = it.hdr.sampFreq;
    int seg = 0;
    for (int j = 1; j < nf - 1; ++j) {
        if (!(peak[(size_t)j] > 0.0)) continue;
        const int h = fs / 100;
        const double pos = ((double)fs * (double)j) / (double)rate;
        const int s0 = (int)pos - 2 * h;
        std::vector<int> buf((size_t)std::max(4 * h, 0));
        for (int i = 0; i < 4 * h; ++i) buf[(size_t)i] = waveInt(it, (long long)s0 + i);
        int sa = 0, sb = 0;
        for (int i = 0; i < h; ++i) sa += iabs(buf[(size_t)i]);
        for (int i = h; i < 2 * h; ++i) sb += iabs(buf[(size_t)i]);
        double best = 0.0, at = pos;
        for (int c = 0; c < 2 * h; ++c) {
            const double diff = (double)(sb - sa);
            if (diff > best || c == 0) { best = diff; at = ((double)c + pos) - (double)h; }
            sa -= iabs(buf[(size_t)c]);
            const int e = iabs(buf[(size_t)(c + h)]);
            sb -= e;
            if (c < 2 * h - 1) { sa += e; sb += iabs(buf[(size_t)(c + 2 * h)]); }
        }
        AddTimeCtrl(it, at, it.orgToEdit(at, &seg));
    }
    UpdateRhythmTimeCtrl(it);
    return 1;
}

// ---- 아이템 복사 ---------------------------------------------------------------
// [관찰] CopyItem 0x10021380: 헤더·제어점·time·노트·라벨 복사, 스펙트럼 정보(+0x184~+0x18f)는 비운다
int32_t CopyItem(std::unique_ptr<Item>& out, const Item& src) {
    out.reset();
    auto it = std::make_unique<Item>();
    it->fileName = src.fileName;
    it->wave = src.wave;            // 원본: 같은 파일로 파형 객체를 새로 연다
    it->hdr = src.hdr;
    std::memset(reinterpret_cast<uint8_t*>(&it->hdr) + (0x184 - 0x104), 0, 0x0c);
    it->ctrl.assign(src.ctrl.begin(), src.ctrl.begin() + std::max(0, src.hdr.nCtrlPnt));
    it->time.assign(src.time.begin(), src.time.begin() + std::max(0, src.hdr.nTimeCtrl));
    const int nn = std::max(0, src.hdr.nNote), nl = std::max(0, src.hdr.nLabel);
    it->notes.assign((size_t)std::max(nn, 0x100) * kNoteSize, 0);
    if (nn) std::memcpy(it->notes.data(), src.notes.data(), (size_t)nn * kNoteSize);
    it->labels.assign((size_t)std::max(nl, 0x20) * kLabelSize, 0);
    if (nl) std::memcpy(it->labels.data(), src.labels.data(), (size_t)nl * kLabelSize);
    UpdateRhythmTimeCtrl(*it);
    out = std::move(it);
    return kOk;
}

// [관찰] CopyItemEditPrm 0x100250f0: 편집 값만 dst로 복사 (같은 원음의 다른 아이템에 적용할 때)
int32_t CopyItemEditPrm(Item& dst, const Item& src) {
    ItemHeader& d = dst.hdr;
    const ItemHeader& s = src.hdr;
    d.synthMode = s.synthMode;
    d._136 = s._136;
    d._13a = s._13a;
    d._13c = s._13c;
    d._13e = s._13e;
    d.engineFlags = s.engineFlags;
    d.fadeInSamples = s.fadeInSamples;
    d.fadeOutSamples = s.fadeOutSamples;
    std::memcpy(d.brightCurve, s.brightCurve, sizeof d.brightCurve);
    std::memcpy(d.clearCurve, s.clearCurve, sizeof d.clearCurve);
    std::memcpy(d.heqCurve, s.heqCurve, sizeof d.heqCurve);
    const int n = std::min(d.nCtrlPnt, s.nCtrlPnt);
    for (int i = 0; i < n; ++i) {
        CtrlPnt& a = dst.ctrl[(size_t)i];
        const CtrlPnt& b = src.ctrl[(size_t)i];
        a.pitEdit = b.pitEdit;
        a.frm = b.frm;
        a.breathiness = b.breathiness;
        a.brightness = b.brightness;
        a.clearness = b.clearness;
        a.dynEdit = b.dynEdit;
        a.vol = b.vol;
        a.pan = b.pan;
        a.heq = b.heq;
    }
    // time: dst의 끝 제어점 edt를 src 끝 edt로, src 중간 제어점을 차례로 추가 (dst의 중간 제어점은 그대로)
    const int last = s.nTimeCtrl - 1;
    double lastEdt = 0.0;
    if (last >= 0 && last < s.nTimeCtrl) lastEdt = src.time[(size_t)last].edt;
    if (d.nTimeCtrl > 1) dst.time[1].edt = lastEdt;
    for (int i = 1; i < last; ++i) AddTimeCtrl(dst, src.time[(size_t)i].org, src.time[(size_t)i].edt);
    const int nn = std::max(0, s.nNote), nl = std::max(0, s.nLabel);
    d.nNote = s.nNote;
    dst.notes.assign((size_t)std::max(nn, 0x100) * kNoteSize, 0);
    if (nn) std::memcpy(dst.notes.data(), src.notes.data(), (size_t)nn * kNoteSize);
    d.nLabel = s.nLabel;
    dst.labels.assign((size_t)std::max(nl, 0x20) * kLabelSize, 0);
    if (nl) std::memcpy(dst.labels.data(), src.labels.data(), (size_t)nl * kLabelSize);
    return kOk;
}

// ---- 노트 가중치 [관찰] CreateNoteWeight 0x10022fa0 (어셈블리 대조) ----------------------------
namespace {
// 경계 구간의 *PIT 최대·최소. 원본은 내림/오름이 3번 넘게 나오면 그 뒤로는 갱신하지 않는다.
struct MaxMin { int mx = 0, mn = 0x3200; };

MaxMin scanPit(const std::vector<int>& pit, int from, int count, int step, int lo, int hi) {
    MaxMin r;
    int down = 0, up = 0, prev = -1;
    for (int k = 0, i = from; k < count; ++k, i += step) {
        if (i < lo || i >= hi) continue;
        const int v = pit[(size_t)i];
        if (v > r.mx && down < 3) r.mx = v;
        if (v < r.mn && up < 3) r.mn = v;
        if (prev != -1) {
            if (v < prev) ++down;
            if (v > prev) ++up;
        }
        prev = v;
    }
    return r;
}
inline double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }
inline double smooth01(double t) { t = clamp01(t); return (3.0 - (t + t)) * t * t; }
} // namespace

int32_t CreateNoteWeight(const Item& it, double* w, int32_t a, int32_t b, int32_t range[2]) {
    const int nNote = it.hdr.nNote, n = it.hdr.nCtrlPnt;
    if (a < 0 || a >= nNote || b < 0 || b >= nNote) return -1;
    auto ns = [&](int i) { return rd32(it.notes.data() + (size_t)i * kNoteSize); };
    auto nl = [&](int i) { return rd32(it.notes.data() + (size_t)i * kNoteSize + 4); };
    const int st = ns(a), end = ns(b) + nl(b);
    const int h = it.hdr.ctrlPntPs / 2;
    int lo = st - h;
    lo = lo < 0 ? 0 : (lo > n ? n : lo);
    int hi = h + end;
    hi = hi < 0 ? 0 : (hi > n ? n : hi);
    for (int i = 0; i < n; ++i) w[i] = 0.0;
    for (int i = st; i < end; ++i) w[i] = 1.0;
    std::vector<int> pit((size_t)std::max(n, 0));
    for (int i = 0; i < n && i < (int)it.ctrl.size(); ++i) pit[(size_t)i] = it.ctrl[(size_t)i].pitOrg;
    auto in = [&](int i) { return i >= lo && i < hi; };

    if (a >= 1) {
        const int ps = ns(a - 1), pl = nl(a - 1), cs = ns(a), cl = nl(a);
        const int A = pl / 2 + ps, B = cl / 2 + cs;
        const int last = ps + pl - 1;
        const MaxMin m1 = scanPit(pit, last, last - A + 1, -1, lo, hi);
        const MaxMin m2 = scanPit(pit, cs, B - cs + 1, 1, lo, hi);
        int base = m1.mx, to = m2.mn;
        if (std::abs(m1.mx - m2.mn) <= std::abs(m2.mx - m1.mn)) { base = m1.mn; to = m2.mx; }
        const int diff = to - base;
        if (std::abs(diff) >= 50) {
            for (int i = A; i < B; ++i)
                if (in(i)) w[i] = clamp01((double)(pit[(size_t)i] - base) / (double)diff);
        } else {
            for (int i = A; i < B; ++i)
                if (in(i)) w[i] = smooth01((double)(i - st) / 20.0 + 0.5);
        }
        double m = 1.0;
        for (int i = st - 1; i >= A; --i)
            if (in(i)) { m = std::min(w[i], m); if (w[i] > m) w[i] = m; }
        m = 0.0;
        for (int i = st; i < B; ++i)
            if (in(i)) { m = std::max(w[i], m); if (m > w[i]) w[i] = m; }
    }
    if (b < nNote - 1) {
        const int cs = ns(b), cl = nl(b), xs = ns(b + 1), xl = nl(b + 1);
        const int C = cl / 2 + cs, D = xl / 2 + xs;
        const int last = cs + cl - 1;
        const MaxMin m3 = scanPit(pit, last, last - C + 1, -1, lo, hi);
        const MaxMin m4 = scanPit(pit, xs, D - xs + 1, 1, lo, hi);
        int top = m3.mx, bot = m4.mn;   // top 에서 1, bot 에서 0
        if (std::abs(m3.mx - m4.mn) <= std::abs(m4.mx - m3.mn)) { bot = m4.mx; top = m3.mn; }
        if (std::abs(bot - top) >= 50) {
            for (int i = C; i < D; ++i)
                if (in(i)) w[i] = clamp01((double)(pit[(size_t)i] - bot) / (double)(top - bot));
        } else {
            for (int i = C; i < D; ++i)
                if (in(i)) w[i] = smooth01((double)(end - i) / 20.0 + 0.5);
        }
        double m = 0.0;
        for (int i = end - 1; i >= C; --i)
            if (in(i)) { m = std::max(w[i], m); if (m > w[i]) w[i] = m; }
        m = 1.0;
        for (int i = end; i < D; ++i)
            if (in(i)) { m = std::min(w[i], m); if (w[i] > m) w[i] = m; }
    }
    range[0] = lo;
    range[1] = hi;
    return 0;
}

// ---- 유무성 재판정 [관찰] AnalyzeFixFlg 0x1001f7c0 (어셈블리 대조) --------------------------
void AnalyzeFixFlg(Item& it, int32_t s, int32_t e) {
    if ((it.hdr.flags & 1) == 0) return;
    const int n = it.hdr.nCtrlPnt;
    if (n <= 0 || (int)it.ctrl.size() < n) return;
    auto& c = it.ctrl;
    const double thr = std::pow(10.0, (double)it.hdr._13a / 20.0);
    const double thrV = (double)(uint16_t)it.hdr._13e;
    double mx = 0.0;
    for (int i = 0; i < n; ++i) mx = std::max(c[(size_t)i].dynOrg, mx);
    const double th = mx * thr;
    s = s < 0 ? 0 : (s > n ? n : s);
    e = e < 0 ? 0 : (e > n ? n : e);
    auto in = [&](int i) { return i >= s && i < e; };
    int prev = s > 0 ? c[(size_t)s - 1].fixOrg : 1;
    for (int i = s; i < e; ++i) {
        const double d = c[(size_t)i].dynOrg;
        const double v = (double)(uint16_t)c[(size_t)i]._50;
        int fix;
        if (prev == 0) fix = (th * 0.3981 > d) || (thrV * 0.9 > v);
        else fix = (th > d) || (thrV * 1.1 > v);
        c[(size_t)i].fixOrg = (int16_t)fix;
        prev = fix;
    }
    // 피치 후보가 800 cent 넘게 튀는 곳은 앞뒤 둘 다 무성
    for (int i = 0; i < n - 1; ++i) {
        if (std::abs(c[(size_t)i].pitAnalyze[0] - c[(size_t)i + 1].pitAnalyze[0]) >= 800) {
            if (in(i)) c[(size_t)i].fixOrg = 1;
            if (in(i + 1)) c[(size_t)i + 1].fixOrg = 1;
        }
    }
    // 짧은 구멍 메우기: 길이 L(1..10)의 무성 구간이 유성 사이에 있고 피치가 매끄러우면 유성으로,
    // 유성 구간이 무성 사이에 있으면 무성으로
    for (int L = 1; L <= 10; ++L) {
        const int count = n - (L + 1);
        if (count <= 0) continue;
        for (int k = 0; k < count; ++k) {
            if (c[(size_t)k].fixOrg != 0 || c[(size_t)k + L + 1].fixOrg != 0) continue;
            bool smooth = true;
            for (int j = k; j < k + L + 1; ++j)
                if (std::abs(c[(size_t)j].pitAnalyze[0] - c[(size_t)j + 1].pitAnalyze[0]) > 200) { smooth = false; break; }
            if (!smooth) continue;
            for (int j = k + 1; j < k + L + 1; ++j)
                if (in(j)) c[(size_t)j].fixOrg = 0;
        }
        for (int k = 0; k < count; ++k) {
            if (c[(size_t)k].fixOrg != 1 || c[(size_t)k + L + 1].fixOrg != 1) continue;
            for (int j = k + 1; j < k + 1 + L; ++j)
                if (in(j)) c[(size_t)j].fixOrg = 1;
        }
    }
    for (int i = s; i < e; ++i) c[(size_t)i].fixEdit = c[(size_t)i].fixOrg;
}

} // namespace vslib
