// Isolated original/port output capture for vslib built-in synth modes.
// Build original: 32-bit Windows with -DVSLIB_ORIG.
//   runner_orig <original-dir/> <wav> <outdir/> <mode:0|1|2|4>
// Build port: link vslib.
//   runner_port <outdir/>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>

namespace {
const int kBlocks[] = {4410, 1024, 333, 8192, 64, 2205};

void writeBin(const std::string& path, const std::vector<double>& data) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fwrite(data.data(), sizeof(double), data.size(), f);
    std::fclose(f);
}
}

// 피치 배열 시험값 (VslibSetPitchArray): 37칸, 한 칸 4410 샘플
static int g_pitchArray[37];
static void fillPitchArray() { for (int k = 0; k < 37; ++k) g_pitchArray[k] = (int)(400 * std::sin(k * 0.5)) - 100; }

#ifdef VSLIB_ORIG
#include <windows.h>

using PCreateProject = int(__stdcall*)(int**);
using PAddPrjItem = int(__stdcall*)(int*, const char*, int*);
using PSaveProject = int(__stdcall*)(int*, const char*);
using PGetMixDataEx = void(__stdcall*)(int*, void*, int, int, int, int, int,
                                       int*, double*, double*, int, double);

static char* bytes(int* p) { return reinterpret_cast<char*>(p); }

int main(int argc, char** argv) {
    if (argc < 5) {
        std::printf("usage: runner_orig <original-dir/> <wav> <outdir/> <mode:0|1|2|4> [gain|pitch|fx|eff|rhythm]\n");
        return 2;
    }
    const std::string originalDir = argv[1];
    const std::string outDir = argv[3];
    const int synthMode = std::atoi(argv[4]);
    if (synthMode != 0 && synthMode != 1 && synthMode != 2 && synthMode != 4) return 2;

    HMODULE module = LoadLibraryA((originalDir + "vslib.dll").c_str());
    if (!module) return 1;
    auto proc = [&](const char* name) { return GetProcAddress(module, name); };
    auto createProject = reinterpret_cast<PCreateProject>(proc("_CreateProject@4"));
    auto addItem = reinterpret_cast<PAddPrjItem>(proc("_AddPrjItem@12"));
    auto saveProject = reinterpret_cast<PSaveProject>(proc("_SaveProject@8"));
    auto getMix = reinterpret_cast<PGetMixDataEx>(proc("_GetMixDataEx@52"));
    if (!createProject || !addItem || !saveProject || !getMix) return 1;

    int* project = nullptr;
    if (createProject(&project) != 0 || !project) return 1;
    int itemIndex = -1;
    if (addItem(project, argv[2], &itemIndex) != 0 || itemIndex < 0) return 1;
    char* item = *reinterpret_cast<char**>(bytes(project) + 0x84100 + itemIndex * 4);
    *reinterpret_cast<short*>(item + 0x134) = (short)synthMode;
    *reinterpret_cast<double*>(bytes(project) + 0x28) = 0.75;
    if (argc >= 6 && std::string(argv[5]) == "gain") {
        const int frames = *reinterpret_cast<int*>(item + 0x118);
        char* controls = *reinterpret_cast<char**>(item + 0x204);
        *reinterpret_cast<int*>(item + 0x144) = 4410;
        *reinterpret_cast<int*>(item + 0x148) = 2205;
        for (int k = 0; k < frames; ++k) {
            char* cp = controls + (size_t)k * 0x60;
            const double dyn = *reinterpret_cast<double*>(cp + 0x20);
            *reinterpret_cast<double*>(cp + 0x28) = dyn * (0.85 + 0.3 * std::sin(k * 0.021));
            *reinterpret_cast<double*>(cp + 0x30) = 0.7 + 0.2 * std::sin(k * 0.017);
            *reinterpret_cast<double*>(cp + 0x38) = 0.8 * std::sin(k * 0.013);
        }
    } else if (argc >= 6 && std::string(argv[5]) == "pitch") {
        const int frames = *reinterpret_cast<int*>(item + 0x118);
        char* controls = *reinterpret_cast<char**>(item + 0x204);
        for (int k = 0; k < frames; ++k) {
            char* cp = controls + (size_t)k * 0x60;
            if (*reinterpret_cast<short*>(cp + 0x12) == 0)
                *reinterpret_cast<short*>(cp + 0x16) += 200;
        }
    } else if (argc >= 6 && std::string(argv[5]) == "rhythm") {
        // time 제어점 추가(늘이기·줄이기 교대) + 피치 편집, 그 뒤 리듬 경계 갱신
        using PAddT = int(__stdcall*)(void*, double, double);
        using PUpd = void(__stdcall*)(void*);
        auto addT = reinterpret_cast<PAddT>(proc("_AddIP_tctrlTime@20"));
        auto upd = reinterpret_cast<PUpd>(proc("_UpdateRhythmTimeCtrl@4"));
        if (!addT || !upd) return 1;
        const int orgLen = *reinterpret_cast<int*>(item + 0x104);
        double e = 0.0, o = 0.0;
        for (int k = 1; o + 9000 < orgLen; ++k) {
            const double seg = 7000.0 + 2500.0 * (k % 3);
            e += seg * ((k & 1) ? 1.35 : 0.7);
            o += seg;
            if (o >= orgLen) break;
            addT(item, o, e);
        }
        const int nT = *reinterpret_cast<int*>(item + 0x11c);
        double* tc = *reinterpret_cast<double**>(item + 0x208);
        tc[(nT - 1) * 2 + 1] = e + ((double)orgLen - o) * 1.1;
        upd(item);
        const int frames = *reinterpret_cast<int*>(item + 0x118);
        char* controls = *reinterpret_cast<char**>(item + 0x204);
        for (int k = 0; k < frames; ++k) {
            char* cp = controls + (size_t)k * 0x60;
            if (*reinterpret_cast<short*>(cp + 0x12) == 0)
                *reinterpret_cast<short*>(cp + 0x16) += (short)(300 * std::sin(k * 0.02));
        }
        std::printf("tctrl=%d\n", nT);
    } else if (argc >= 6 && std::string(argv[5]) == "eff") {
        // 밝기(0x1c)·명료도(0x1e, flags&4)·배음 EQ(0x52)·홀수 배음 제거(flags&2) + 피치
        const int frames = *reinterpret_cast<int*>(item + 0x118);
        char* controls = *reinterpret_cast<char**>(item + 0x204);
        *reinterpret_cast<unsigned*>(item + 0x140) |= 6;
        // VslibSetEQGain(…,0/1,…)·VslibSetHEQGain 과 같은 효과: 곡선 15점 직접 기록
        for (int k = 0; k < 15; ++k) {
            *reinterpret_cast<short*>(item + 0x1a4 + 2 * k) = (short)(k * 90 - 400);
            *reinterpret_cast<short*>(item + 0x1c4 + 2 * k) = (short)(500 - (k - 7) * (k - 7) * 15);
            *reinterpret_cast<short*>(item + 0x1e4 + 2 * k) = (short)((k & 1) ? 300 : -200);
        }
        for (int k = 0; k < frames; ++k) {
            char* cp = controls + (size_t)k * 0x60;
            if (*reinterpret_cast<short*>(cp + 0x12) == 0)
                *reinterpret_cast<short*>(cp + 0x16) += 150;
            *reinterpret_cast<short*>(cp + 0x1c) = (short)(6000 * std::sin(k * 0.009));
            *reinterpret_cast<short*>(cp + 0x1e) = (short)(5000 * std::cos(k * 0.011));
            *reinterpret_cast<short*>(cp + 0x52) = (short)(7000 * std::sin(k * 0.006));
        }
    } else if (argc >= 6 && std::string(argv[5]) == "fx") {
        // 피치 + 포먼트(frm 0x18) + 브레시니스(0x1a) 동시 편집
        const int frames = *reinterpret_cast<int*>(item + 0x118);
        char* controls = *reinterpret_cast<char**>(item + 0x204);
        for (int k = 0; k < frames; ++k) {
            char* cp = controls + (size_t)k * 0x60;
            if (*reinterpret_cast<short*>(cp + 0x12) == 0)
                *reinterpret_cast<short*>(cp + 0x16) -= 300;
            *reinterpret_cast<short*>(cp + 0x18) = (short)(250 * std::sin(k * 0.01));
            *reinterpret_cast<short*>(cp + 0x1a) = (short)(4000 * std::sin(k * 0.007));
        }
    }
    if (saveProject(project, (outDir + "builtin.vshp").c_str()) != 0) return 1;
    if (argc >= 7 && std::string(argv[6]) == "parray") {
        using PSetPA = int(__stdcall*)(int*, int, int*, int, double);
        auto setPA = reinterpret_cast<PSetPA>(proc("_VslibSetPitchArray@24"));
        if (!setPA) return 1;
        fillPitchArray();
        setPA(project, itemIndex, g_pitchArray, 37, 4410.0);
    }

    const int nTime = *reinterpret_cast<int*>(item + 0x11c);
    const double length = *reinterpret_cast<double*>(
        *reinterpret_cast<char**>(item + 0x208) + (nTime - 1) * 16 + 8);
    const int samples = (int)length;
    std::vector<double> mix((size_t)samples * 2, 0.0);
    int mode[5] = {};
    for (int pos = 0, block = 0; pos < samples; ++block) {
        const int n = std::min(kBlocks[block % 6], samples - pos);
        getMix(project, mix.data() + (size_t)pos * 2, pos, n, 0x101, 0x40, 2,
               mode, nullptr, nullptr, 0, 0.0);
        pos += n;
    }
    writeBin(outDir + "builtin_orig.bin", mix);
    std::printf("mode=%d frames=%d samples=%d captured original built-in output\n",
                synthMode, *reinterpret_cast<int*>(item + 0x118), samples);
    return 0;
}

#else
#include "vslib.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: runner_port <outdir/> [parray]\n");
        return 2;
    }
    const std::string outDir = argv[1];
    std::unique_ptr<vslib::Project> project;
    const int opened = vslib::OpenProject(project, (outDir + "builtin.vshp").c_str());
    if (opened != vslib::kOk) return opened;
    for (int i = 0; i < project->hdr.nItem; ++i) {
        const auto& item = *project->items[i];
        std::printf("item %d mode=%d engineFlags=%u frames=%zu time=%zu builtin=%d\n",
                    i, item.hdr.synthMode, item.hdr.engineFlags, item.ctrl.size(), item.time.size(),
                    vslib::BuiltinSynthSupported(item));
        if (!item.ctrl.empty()) {
            const auto& c = item.ctrl.front();
            std::printf("first cp: pit=%d/%d frm=%d fix=%d/%d breath=%d bright=%d clear=%d heq=%d dyn=%.9g/%.9g\n",
                        c.pitOrg, c.pitEdit, c.frm, c.fixOrg, c.fixEdit, c.breathiness,
                        c.brightness, c.clearness, c.heq, c.dynOrg, c.dynEdit);
        }
    }
    vslib::UpdateItemTable(*project);
    if (argc >= 3 && std::string(argv[2]) == "parray") {
        fillPitchArray();
        vslib::SetPitchArray(*project->items[0], g_pitchArray, 37, 4410.0);
    }

    int samples = 0;
    for (int i = 0; i < project->hdr.nItem; ++i)
        samples = std::max(samples, (int)project->prjItems[i].offset + project->items[i]->editSample());
    std::vector<double> mix((size_t)samples * 2, 0.0);
    for (int pos = 0, block = 0; pos < samples; ++block) {
        const int n = std::min(kBlocks[block % 6], samples - pos);
        vslib::GetMixData(*project, mix.data() + (size_t)pos * 2, pos, n);
        pos += n;
    }
    writeBin(outDir + "builtin_port.bin", mix);
    std::printf("samples=%d captured port output\n", samples);
    return 0;
}
#endif
