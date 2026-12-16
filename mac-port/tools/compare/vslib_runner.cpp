// vslib_runner.cpp — 원본 vslib.dll과 포팅 vslib 비교
//
// 원본 모드 (32bit, -DVSLIB_ORIG):
//   vslib_runner_orig <원본 폴더/> <wav1> <wav2> <출력 폴더/>
//   원본 vslib으로 프로젝트를 만들고(원본 분석기 사용) 편집한 뒤
//   orig.vshp 저장, world4vs3.dll을 슬롯 3에 올려 synthMode 3으로 믹스 → orig_mix.bin
// 포팅 모드:
//   vslib_runner_port <출력 폴더/>
//   원본이 만든 orig.vshp를 포팅 vslib으로 열고 → port_resave.vshp 저장(바이트 비교용)
//   같은 블록 크기로 믹스 → port_mix.bin
// 엔진 캐시는 작업 폴더(cwd)에 생긴다. 원본·포팅을 각각 빈 폴더에서 실행할 것.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static const int kBlocks[] = {4410, 1024, 333, 8192, 64, 2205};
static const int kSlot = 3;

static void writeBin(const std::string& p, const std::vector<double>& v) {
    FILE* fp = std::fopen(p.c_str(), "wb");
    if (!fp) return;
    std::fwrite(v.data(), sizeof(double), v.size(), fp);
    std::fclose(fp);
}

#ifdef VSLIB_ORIG
#include <windows.h>

typedef int(__stdcall* PCreateProject)(int**);
typedef int(__stdcall* PAddTrack)(int*);
typedef int(__stdcall* PAddPrjItem)(int*, const char*, int*);
typedef int(__stdcall* PSaveProject)(int*, const char*);
typedef int(__stdcall* PLoadEngineDll)(int, const char*);
typedef HANDLE(__stdcall* PUpdateItemTable)(int*);
typedef unsigned(__stdcall* PWaitUpdateItemTable)(HANDLE, char*);
typedef void(__stdcall* PGetMixDataEx)(int*, void*, int, int, int, int, int, int*, double*, double*, int, double);

static char* B(int* p) { return (char*)p; }

int main(int argc, char** argv) {
    if (argc < 5) { std::printf("usage: vslib_runner_orig <origdir/> <wav1> <wav2> <outdir/>\n"); return 2; }
    const std::string od = argv[1], out = argv[4];
    HMODULE m = LoadLibraryA((od + "vslib.dll").c_str());
    if (!m) { std::printf("LoadLibrary vslib failed %lu\n", GetLastError()); return 1; }
    auto get = [&](const char* n) { FARPROC f = GetProcAddress(m, n); if (!f) std::printf("missing %s\n", n); return f; };
    auto CreateProject = (PCreateProject)get("_CreateProject@4");
    auto AddTrack = (PAddTrack)get("_AddTrack@4");
    auto AddPrjItem = (PAddPrjItem)get("_AddPrjItem@12");
    auto SaveProject = (PSaveProject)get("_SaveProject@8");
    auto LoadEngineDll = (PLoadEngineDll)get("_LoadEngineDll@8");
    auto UpdateItemTable = (PUpdateItemTable)get("_UpdateItemTable@4");
    auto WaitUpdateItemTable = (PWaitUpdateItemTable)get("_WaitUpdateItemTable@8");
    auto GetMixDataEx = (PGetMixDataEx)get("_GetMixDataEx@52");
    if (!CreateProject || !AddTrack || !AddPrjItem || !SaveProject || !LoadEngineDll || !UpdateItemTable ||
        !WaitUpdateItemTable || !GetMixDataEx) return 1;

    int r = LoadEngineDll(kSlot, (od + "world4vs3.dll").c_str());
    std::printf("LoadEngineDll -> %d\n", r);
    int* p = nullptr;
    CreateProject(&p);
    AddTrack(p);
    int i0 = -1, i1 = -1;
    r = AddPrjItem(p, argv[2], &i0); std::printf("AddPrjItem 1 -> %d (idx %d)\n", r, i0);
    r = AddPrjItem(p, argv[3], &i1); std::printf("AddPrjItem 2 -> %d (idx %d)\n", r, i1);
    if (i0 < 0 || i1 < 0) return 1;

    // 편집 (오프셋은 docs/vslib_layout.md)
    *(int*)(B(p) + 0x4100 + i1 * 0x200 + 0x108) = 1;          // 트랙
    *(double*)(B(p) + 0x4100 + i1 * 0x200 + 0x110) = 22050.0; // 오프셋
    *(double*)(B(p) + 0x100 + 1 * 0x100 + 0x48) = 0.5;        // 트랙1 팬
    *(double*)(B(p) + 0x28) = 0.5;                            // 마스터 볼륨
    for (int idx : {i0, i1}) {
        char* it = *(char**)(B(p) + 0x84100 + idx * 4);
        *(short*)(it + 0x134) = kSlot;                        // synthMode → 엔진 슬롯
        const int n = *(int*)(it + 0x118);
        char* cp = *(char**)(it + 0x204);
        std::printf("item %d: frames %d, synthMode %d, analyzeMode %d\n", idx, n, *(short*)(it + 0x134), *(unsigned short*)(it + 0x128));
        if (idx == i0)
            for (int k = 0; k < n; ++k) if (*(short*)(cp + k * 0x60 + 0x12) == 0) *(short*)(cp + k * 0x60 + 0x16) += 200;
    }
    r = SaveProject(p, (out + "orig.vshp").c_str());
    std::printf("SaveProject -> %d\n", r);

    HANDLE h = UpdateItemTable(p);
    char msg[0x104];
    unsigned st;
    while ((st = WaitUpdateItemTable(h, msg)) & 0x10000) Sleep(20);
    std::printf("UpdateItemTable done (%u)\n", st);

    const int fs = *(int*)(B(p) + 0x10);
    int total = 0;
    for (int idx : {i0, i1}) {
        char* it = *(char**)(B(p) + 0x84100 + idx * 4);
        const int nt = *(int*)(it + 0x11c);
        const double edt = *(double*)(*(char**)(it + 0x208) + (nt - 1) * 16 + 8);
        const int end = (int)*(double*)(B(p) + 0x4100 + idx * 0x200 + 0x110) + (int)edt;
        if (end > total) total = end;
    }
    (void)fs;
    std::vector<double> mix((size_t)total * 2);
    int mode[5] = {0, 0, 0, 0, 0};
    for (int pos = 0, b = 0; pos < total; ++b) {
        const int n = std::min(kBlocks[b % 6], total - pos);
        GetMixDataEx(p, mix.data() + (size_t)pos * 2, pos, n, 0x101, 0x40, 2, mode, nullptr, nullptr, 0, 0.0);
        pos += n;
    }
    writeBin(out + "orig_mix.bin", mix);
    std::printf("mixed %d samples\n", total);
    return 0;
}

#else
#include "vslib.h"

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: vslib_runner_port <outdir/>\n"); return 2; }
    const std::string out = argv[1];
    std::unique_ptr<vslib::Project> p;
    int r = vslib::OpenProject(p, (out + "orig.vshp").c_str());
    std::printf("OpenProject -> %d\n", r);
    if (r) return 1;
    r = vslib::SaveProject(*p, (out + "port_resave.vshp").c_str());
    std::printf("SaveProject -> %d\n", r);
    vslib::UpdateItemTable(*p);
    int total = 0;
    for (int i = 0; i < p->hdr.nItem; ++i)
        total = std::max(total, (int)p->prjItems[i].offset + p->items[i]->editSample());
    std::vector<double> mix((size_t)total * 2);
    for (int pos = 0, b = 0; pos < total; ++b) {
        const int n = std::min(kBlocks[b % 6], total - pos);
        vslib::GetMixData(*p, mix.data() + (size_t)pos * 2, pos, n);
        pos += n;
    }
    writeBin(out + "port_mix.bin", mix);
    std::printf("mixed %d samples\n", total);
    return 0;
}
#endif
