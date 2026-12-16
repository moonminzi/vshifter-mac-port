// 모핑(synthMode 8) 믹스 원본/포트 비교. 엔진은 world4vs3.dll(원본)·world4vs(포트)를 슬롯 8에.
//   원본(32비트, -DVSLIB_ORIG): morph_orig <original-dir/> <wavA> <wavB> <outdir/>
//     → <outdir>/morph.vshp, orig_m<N>.bin. 엔진 캐시는 작업 폴더에 생긴다.
//   포트: morph_port <outdir/>  (같은 작업 폴더에서 실행하면 원본 엔진 캐시를 그대로 쓴다)
// 구성: 트랙0·1 모핑 그룹 1 (아이템 A·B, synthMode 8), 트랙2 일반 (아이템 A, 내장 모드 1)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {
const int kBlocks[] = {4410, 1024, 333, 8192, 64, 2205};
const int kModes[][5] = {{0, 0, 0, 0, 0}, {3, 0, 0, 0, 0}, {4, 0, 1, 0, 0}, {0, 0, 0, 0, 0}};

void writeBin(const std::string& path, const std::vector<double>& d) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fwrite(d.data(), sizeof(double), d.size(), f);
    std::fclose(f);
}

template <class F>
void runModes(const std::string& prefix, int samples, F mix, void (*before)(int)) {
    for (int c = 0; c < (int)(sizeof(kModes) / sizeof(kModes[0])); ++c) {
        before(c);
        std::vector<double> out((size_t)samples * 2, 0.0);
        for (int pos = 0, b = 0; pos < samples; ++b) {
            const int n = std::min(kBlocks[b % 6], samples - pos);
            mix(out.data() + (size_t)pos * 2, pos, n, kModes[c]);
            pos += n;
        }
        writeBin(prefix + "_m" + std::to_string(c) + ".bin", out);
    }
}
}

#ifdef VSLIB_ORIG
#include <windows.h>

static int* g_p;
// 경우 3: 트랙1 옵션 bit0(피치 제외), 아이템1 옵션 bit2(남은 가중치)
static void origBefore(int c) {
    if (c != 3) return;
    *reinterpret_cast<int*>(reinterpret_cast<char*>(g_p) + 0x100 + 1 * 0x100 + 0x68) = 1;
    *reinterpret_cast<int*>(reinterpret_cast<char*>(g_p) + 0x4100 + 1 * 0x200 + 0x14c) = 4;
}

int main(int argc, char** argv) {
    if (argc < 5) { std::printf("usage: morph_orig <original-dir/> <wavA> <wavB> <outdir/>\n"); return 2; }
    const std::string od = argv[1], out = argv[4];
    HMODULE m = LoadLibraryA((od + "vslib.dll").c_str());
    if (!m) return 1;
    auto P = [&](const char* n) { void* p = (void*)GetProcAddress(m, n); if (!p) std::printf("missing %s\n", n); return p; };
    auto createProject = (int(__stdcall*)(int**))P("_CreateProject@4");
    auto addTrack = (int(__stdcall*)(int*))P("_AddTrack@4");
    auto addItem = (int(__stdcall*)(int*, const char*, int*))P("_AddPrjItem@12");
    auto setTrackNum = (int(__stdcall*)(int*, int, int))P("_SetPrjItemTrackNum@12");
    auto setOffset = (int(__stdcall*)(int*, int, double))P("_SetPrjItemOffset@16");
    auto setVol = (int(__stdcall*)(int*, int, double))P("_SetTrackVolume@16");
    auto setPan = (int(__stdcall*)(int*, int, double))P("_SetTrackPan@16");
    auto setMorph = (int(__stdcall*)(int*, int, int))P("_SetTrackMorphingGroup@12");
    auto saveProject = (int(__stdcall*)(int*, const char*))P("_SaveProject@8");
    auto loadEngine = (int(__stdcall*)(int, const char*))P("_LoadEngineDll@8");
    auto updateTable = (HANDLE(__stdcall*)(int*))P("_UpdateItemTable@4");
    auto waitTable = (unsigned(__stdcall*)(HANDLE, char*))P("_WaitUpdateItemTable@8");
    auto getMix = (void(__stdcall*)(int*, void*, int, int, int, int, int, int*, double*, double*, int, double))
        P("_GetMixDataEx@52");
    if (!createProject || !addTrack || !addItem || !setTrackNum || !setOffset || !setVol || !setPan ||
        !setMorph || !saveProject || !loadEngine || !updateTable || !waitTable || !getMix) return 1;
    std::printf("LoadEngineDll -> %d\n", loadEngine(8, (od + "world4vs3.dll").c_str()));
    if (createProject(&g_p) != 0) return 1;
    int* p = g_p;
    addTrack(p); addTrack(p);
    int idx;
    if (addItem(p, argv[2], &idx) || addItem(p, argv[3], &idx) || addItem(p, argv[2], &idx)) return 1;
    setTrackNum(p, 1, 1); setTrackNum(p, 2, 2);
    setOffset(p, 1, 6000.0); setOffset(p, 2, 3000.0);
    setMorph(p, 0, 1); setMorph(p, 1, 1);
    setVol(p, 0, 0.9); setPan(p, 0, 0.25);
    setVol(p, 2, 0.3);
    *reinterpret_cast<double*>(reinterpret_cast<char*>(p) + 0x28) = 0.8;
    for (int i = 0; i < 2; ++i) {
        char* it = *reinterpret_cast<char**>(reinterpret_cast<char*>(p) + 0x84100 + i * 4);
        *reinterpret_cast<short*>(it + 0x134) = 8;
        const int nf = *reinterpret_cast<int*>(it + 0x118);
        char* cp = *reinterpret_cast<char**>(it + 0x204);
        for (int k = 0; k < nf; ++k) {   // 가중치(+0x52)를 아이템마다 다르게
            *reinterpret_cast<short*>(cp + (size_t)k * 0x60 + 0x52) = (short)(i == 0 ? 3000 * std::sin(k * 0.01) : -2000);
            if (i == 0 && *reinterpret_cast<short*>(cp + (size_t)k * 0x60 + 0x12) == 0)
                *reinterpret_cast<short*>(cp + (size_t)k * 0x60 + 0x16) += 150;
        }
    }
    if (saveProject(p, (out + "morph.vshp").c_str()) != 0) return 1;
    HANDLE h = updateTable(p);
    char msg[0x104];
    while (waitTable(h, msg) & 0x10000) Sleep(20);
    int samples = 0;
    for (int i = 0; i < 3; ++i) {
        char* it = *reinterpret_cast<char**>(reinterpret_cast<char*>(p) + 0x84100 + i * 4);
        const int nT = *reinterpret_cast<int*>(it + 0x11c);
        const double len = *reinterpret_cast<double*>(*reinterpret_cast<char**>(it + 0x208) + (nT - 1) * 16 + 8);
        const double off = *reinterpret_cast<double*>(reinterpret_cast<char*>(p) + 0x4100 + i * 0x200 + 0x110);
        samples = std::max(samples, (int)(len + off));
    }
    samples += 2000;
    runModes(out + "orig", samples, [&](double* o, int pos, int n, const int* md) {
        int mm[5] = {md[0], md[1], md[2], md[3], md[4]};
        getMix(p, o, pos, n, 0x101, 0x40, 2, mm, nullptr, nullptr, 0, 0.0);
    }, origBefore);
    std::printf("samples=%d\n", samples);
    return 0;
}

#else
#include <memory>
#include "vslib.h"

static vslib::Project* g_p;
static void portBefore(int c) {
    if (c != 3) return;
    g_p->tracks[1].morphFlags = 1;
    g_p->prjItems[1].option = 4;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: morph_port <outdir/>\n"); return 2; }
    const std::string out = argv[1];
    std::unique_ptr<vslib::Project> project;
    if (vslib::OpenProject(project, (out + "morph.vshp").c_str()) != vslib::kOk) return 1;
    g_p = project.get();
    vslib::Project& p = *project;
    vslib::UpdateItemTable(p);
    int samples = 0;
    for (int i = 0; i < p.hdr.nItem; ++i)
        samples = std::max(samples, (int)(p.items[i]->time.back().edt + p.prjItems[i].offset));
    samples += 2000;
    runModes(out + "port", samples, [&](double* o, int pos, int n, const int* md) {
        vslib::MixMode mm{md[0], md[1], md[2], md[3], md[4]};
        vslib::GetMixData(p, o, pos, n, mm);
    }, portBefore);
    std::printf("samples=%d\n", samples);
    return 0;
}
#endif
