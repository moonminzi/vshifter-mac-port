// 아이템 편집 기능(노트 검출·어택 검출·라벨·노트 표·아이템 복사)을 원본 DLL과 포트에서 같은 순서로 실행하고
// 단계마다 SaveItem 바이트를 파일로 남긴다. 두 쪽 출력을 바이트 비교한다.
//   원본(32비트, -DVSLIB_ORIG): item_edit_orig <original-dir/> <wav> <outdir/>
//   포트:                       item_edit_port <wav> <outdir/>
//   결과: <outdir>/{orig,port}_i<N>.bin
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
// 편집 입력값. sin은 OS·CRT마다 마지막 비트가 달라서, 실수 입력은 1/4096 격자로 반올림해
// 어느 기계에서 만들어도 같은 값이 되게 한다 (기준 데이터는 Windows, 비교는 Mac에서도 돌린다).
inline double q(double x) { return std::floor(x * 4096.0 + 0.5) / 4096.0; }
void writeBytes(const std::string& path, const void* p, size_t n) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fwrite(p, 1, n, f);
    std::fclose(f);
}

// 단계 2의 편집: 무성 구간 일부를 유성으로/반대로, 피치·다이내믹스 변화
inline short pitchEdit(int k) { return (short)(300 * std::sin(k * 0.013)); }
inline double dynScale(int k) { return q(0.6 + 0.5 * std::fabs(std::sin(k * 0.031))); }
inline bool flipFix(int k) { return (k % 97) < 5; }

// 단계 8: 어택이 뚜렷한 다이내믹스 (60프레임마다 3프레임 거의 0, 처음·끝 근처 포함)
inline double attackDyn(int k) { return (k % 60 < 3) ? 0.001 : q(0.5 + 0.3 * std::sin(k * 0.05) + ((k % 60) == 3 ? 0.2 : 0.0)); }

void label(char out[0x40], const char* s) { std::memset(out, 0, 0x40); std::snprintf(out, 0x40, "%s", s); }
}

#ifdef VSLIB_ORIG
#include <windows.h>

int main(int argc, char** argv) {
    if (argc < 4) { std::printf("usage: item_edit_orig <original-dir/> <wav> <outdir/>\n"); return 2; }
    const std::string out = argv[3];
    HMODULE m = LoadLibraryA((std::string(argv[1]) + "vslib.dll").c_str());
    if (!m) return 1;
    auto P = [&](const char* n) { void* p = (void*)GetProcAddress(m, n); if (!p) std::printf("missing %s\n", n); return p; };
    auto createProject = (int(__stdcall*)(int**))P("_CreateProject@4");
    auto addItem = (int(__stdcall*)(int*, const char*, int*))P("_AddPrjItem@12");
    auto saveSize = (int(__stdcall*)(void*))P("_GetSaveItemSize@4");
    auto saveItem = (int(__stdcall*)(void*, void*))P("_SaveItem@8");
    auto detectNote = (int(__stdcall*)(void*))P("_DetectNote@4");
    auto detectAttack = (int(__stdcall*)(void*, int))P("_DetectAttackTctrl@8");
    auto addLabel = (int(__stdcall*)(void*, int, int, const char*))P("_AddIP_label@16");
    auto delLabel = (int(__stdcall*)(void*, int))P("_DelIP_label@8");
    auto setLabel = (int(__stdcall*)(void*, int, int, int, const char*, int))P("_SetIP_label@24");
    auto sortLabel = (int(__stdcall*)(void*))P("_SortIP_label@4");
    auto addNote = (int(__stdcall*)(void*, int, int, int))P("_AddIP_noteData@16");
    auto delNote = (int(__stdcall*)(void*, int))P("_DelIP_noteData@8");
    auto setNote = (int(__stdcall*)(void*, int, int, int, int, int))P("_SetIP_noteData@24");
    auto setNotePitch = (int(__stdcall*)(void*))P("_SetNotePitch@4");
    auto copyItem = (int(__stdcall*)(void**, void*))P("_CopyItem@8");
    auto copyEdit = (int(__stdcall*)(void*, void*))P("_CopyItemEditPrm@8");
    if (!createProject || !addItem || !saveSize || !saveItem || !detectNote || !detectAttack || !addLabel ||
        !delLabel || !setLabel || !sortLabel || !addNote || !delNote || !setNote || !setNotePitch ||
        !copyItem || !copyEdit) return 1;

    int* project = nullptr;
    if (createProject(&project) != 0) return 1;
    int idx = -1, idx2 = -1;
    if (addItem(project, argv[2], &idx) != 0 || addItem(project, argv[2], &idx2) != 0) return 1;
    char* item = *reinterpret_cast<char**>(reinterpret_cast<char*>(project) + 0x84100 + idx * 4);
    char* item2 = *reinterpret_cast<char**>(reinterpret_cast<char*>(project) + 0x84100 + idx2 * 4);
    int step = 0;
    auto dump = [&](void* it) {
        std::vector<char> b((size_t)saveSize(it));
        saveItem(it, b.data());
        writeBytes(out + "orig_i" + std::to_string(step) + ".bin", b.data(), b.size());
        std::printf("step %d: %zu bytes, notes=%d labels=%d tctrl=%d\n", step, b.size(),
                    *reinterpret_cast<int*>((char*)it + 0x194), *reinterpret_cast<int*>((char*)it + 0x198),
                    *reinterpret_cast<int*>((char*)it + 0x11c));
        ++step;
    };
    dump(item);                                     // 0: 만들 때 노트 검출 포함
    const int nf = *reinterpret_cast<int*>(item + 0x118);
    char* cp = *reinterpret_cast<char**>(item + 0x204);
    for (int k = 0; k < nf; ++k) {
        char* c = cp + (size_t)k * 0x60;
        if (flipFix(k)) *reinterpret_cast<short*>(c + 0x12) = (short)(1 - *reinterpret_cast<short*>(c + 0x12));
        *reinterpret_cast<short*>(c + 0x16) += pitchEdit(k);
        *reinterpret_cast<double*>(c + 0x28) *= dynScale(k);
    }
    detectNote(item); dump(item);                   // 1
    detectAttack(item, 1); dump(item);              // 2
    *reinterpret_cast<short*>(item + 0x136) = 35;
    detectAttack(item, 0); dump(item);              // 3: 기존 제어점 위에 더함
    char t[0x40];
    label(t, "first"); addLabel(item, 5000, 300, t);
    label(t, "zero"); addLabel(item, 100, 50, t);
    label(t, "mid"); addLabel(item, 2500, 10, t);
    label(t, "dup"); addLabel(item, 2500, 20, t);
    delLabel(item, 1);
    label(t, "moved"); setLabel(item, 0, 9000, 7, t, 3);
    sortLabel(item);
    delNote(item, 0);
    addNote(item, 10, 30, 6100);
    addNote(item, 1 << 20, 5, 6200);
    setNote(item, 1, 12, 34, 5500, 0x5a);
    delNote(item, 2);
    addNote(item, 15, 40, 6300);                    // 지워진 칸의 플래그가 남는지
    setNotePitch(item);
    dump(item);                                     // 4
    detectNote(item); dump(item);                   // 5: 이전 내용 위에 다시 검출
    void* cpy = nullptr;
    if (copyItem(&cpy, item) != 0 || !cpy) return 1;
    dump(cpy);                                      // 6
    copyEdit(item2, item); dump(item2);             // 7
    for (int k = 0; k < nf; ++k) *reinterpret_cast<double*>(cp + (size_t)k * 0x60 + 0x28) = attackDyn(k);
    *reinterpret_cast<short*>(item + 0x136) = 60;
    detectAttack(item, 1); dump(item);              // 8
    *reinterpret_cast<short*>(item + 0x136) = 20;
    for (int k = 0; k < nf; k += 7) *reinterpret_cast<double*>(cp + (size_t)k * 0x60 + 0x28) *= 3.0;
    detectAttack(item, 0); dump(item);              // 9
    copyEdit(item2, item); dump(item2);             // 10: time 제어점 여러 개 복사
    return 0;
}

#else
#include <memory>
#include "vslib.h"

int main(int argc, char** argv) {
    if (argc < 3) { std::printf("usage: item_edit_port <wav> <outdir/>\n"); return 2; }
    const std::string out = argv[2];
    using namespace vslib;
    std::unique_ptr<Project> project;
    if (CreateProject(project) != kOk) return 1;
    int idx = -1, idx2 = -1;
    if (AddItem(*project, argv[1], 0, 0.0, &idx) != kOk || AddItem(*project, argv[1], 0, 0.0, &idx2) != kOk) return 1;
    Item& item = *project->items[idx];
    Item& item2 = *project->items[idx2];
    int step = 0;
    auto dump = [&](const Item& it) {
        std::vector<uint8_t> b = SaveItem(it);
        writeBytes(out + "port_i" + std::to_string(step) + ".bin", b.data(), b.size());
        std::printf("step %d: %zu bytes, notes=%d labels=%d tctrl=%d\n", step, b.size(),
                    it.hdr.nNote, it.hdr.nLabel, it.hdr.nTimeCtrl);
        ++step;
    };
    dump(item);
    const int nf = item.hdr.nCtrlPnt;
    for (int k = 0; k < nf; ++k) {
        CtrlPnt& c = item.ctrl[(size_t)k];
        if (flipFix(k)) c.fixEdit = (int16_t)(1 - c.fixEdit);
        c.pitEdit = (int16_t)(c.pitEdit + pitchEdit(k));
        c.dynEdit *= dynScale(k);
    }
    DetectNote(item); dump(item);
    DetectAttackTctrl(item, true); dump(item);
    item.hdr._136 = 35;
    DetectAttackTctrl(item, false); dump(item);
    char t[0x40];
    label(t, "first"); AddLabel(item, 5000, 300, t);
    label(t, "zero"); AddLabel(item, 100, 50, t);
    label(t, "mid"); AddLabel(item, 2500, 10, t);
    label(t, "dup"); AddLabel(item, 2500, 20, t);
    DelLabel(item, 1);
    LabelData ld{9000, 7, 3, {}};
    label(ld.text, "moved");
    SetLabel(item, 0, ld);
    SortLabels(item);
    DelNoteData(item, 0);
    AddNoteData(item, 10, 30, 6100);
    AddNoteData(item, 1 << 20, 5, 6200);
    SetNoteData(item, 1, NoteData{12, 34, 5500, 0x5a});
    DelNoteData(item, 2);
    AddNoteData(item, 15, 40, 6300);
    SetNotePitch(item);
    dump(item);
    DetectNote(item); dump(item);
    std::unique_ptr<Item> cpy;
    if (CopyItem(cpy, item) != kOk) return 1;
    dump(*cpy);
    CopyItemEditPrm(item2, item); dump(item2);
    for (int k = 0; k < nf; ++k) item.ctrl[(size_t)k].dynEdit = attackDyn(k);
    item.hdr._136 = 60;
    DetectAttackTctrl(item, true); dump(item);
    item.hdr._136 = 20;
    for (int k = 0; k < nf; k += 7) item.ctrl[(size_t)k].dynEdit *= 3.0;
    DetectAttackTctrl(item, false); dump(item);
    CopyItemEditPrm(item2, item); dump(item2);
    return 0;
}
#endif
