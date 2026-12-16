// 믹스 모드 0~5 (트랙 선택·아이템 선택·트랙 지정·아이템 지정·아이템 구간) 원본/포트 비교.
//   원본(32비트, -DVSLIB_ORIG): mix_mode_orig <original-dir/> <wav> <outdir/>
//     → <outdir>/mix.vshp 와 orig_c<N>.bin (믹스), orig_c<N>_lv.bin (레벨), orig_c<N>_pk.bin (블록별 peak)
//   포트: mix_mode_port <outdir/>  → mix.vshp를 열어 같은 순서로 port_c<N>*.bin
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {
const int kBlocks[] = {4410, 1024, 333, 8192, 64, 2205};

struct Case { int mode[5]; bool peak; bool levels; bool solo; };
const Case kCases[] = {
    {{0, 0, 0, 0, 0}, false, false, false},
    {{1, 0, 0, 0, 0}, true, false, false},
    {{2, 0, 0, 0, 0}, false, true, false},
    {{3, 1, 0, 0, 0}, true, true, false},
    {{4, 0, 2, 0, 0}, false, false, false},
    {{5, 0, 1, 3000, 50000}, true, true, false},
    {{5, 0, 1, 0, 0}, false, false, false},
    {{0, 0, 0, 0, 0}, true, true, true},   // 트랙 1 솔로
};

void writeBin(const std::string& path, const std::vector<double>& d) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fwrite(d.data(), sizeof(double), d.size(), f);
    std::fclose(f);
}

// 블록마다 mix(out, pos, n, mode, peak*, levels*) 호출, 결과 저장
template <class F>
void runCases(const std::string& prefix, int samples, int fs, F mix, void (*setSolo)(bool)) {
    int ci = 0;
    for (const Case& c : kCases) {
        setSolo(c.solo);
        std::vector<double> out((size_t)samples * 2, 0.0), lv, pk;
        for (int pos = 0, b = 0; pos < samples; ++b) {
            const int n = std::min(kBlocks[b % 6], samples - pos);
            double peak = -1.0;
            int nb = n / (fs / 100);
            if (nb == 0) nb = 1;
            std::vector<double> levels((size_t)nb * 0x82 + 0x82, -1.0);
            mix(out.data() + (size_t)pos * 2, pos, n, c.mode, c.peak ? &peak : nullptr,
                c.levels ? levels.data() : nullptr);
            if (c.peak) pk.push_back(peak);
            if (c.levels) lv.insert(lv.end(), levels.begin(), levels.begin() + (size_t)nb * 0x82);
            pos += n;
        }
        const std::string base = prefix + "_c" + std::to_string(ci++);
        writeBin(base + ".bin", out);
        if (c.levels) writeBin(base + "_lv.bin", lv);
        if (c.peak) writeBin(base + "_pk.bin", pk);
    }
}
}

#ifdef VSLIB_ORIG
#include <windows.h>

static int* g_project;
static int(__stdcall* g_setSolo)(int*, int, int);
static void origSolo(bool on) { g_setSolo(g_project, 1, on ? 1 : 0); }

int main(int argc, char** argv) {
    if (argc < 4) { std::printf("usage: mix_mode_orig <original-dir/> <wav> <outdir/>\n"); return 2; }
    const std::string out = argv[3];
    HMODULE m = LoadLibraryA((std::string(argv[1]) + "vslib.dll").c_str());
    if (!m) return 1;
    auto P = [&](const char* n) { void* p = (void*)GetProcAddress(m, n); if (!p) std::printf("missing %s\n", n); return p; };
    auto createProject = (int(__stdcall*)(int**))P("_CreateProject@4");
    auto addTrack = (int(__stdcall*)(int*))P("_AddTrack@4");
    auto addItem = (int(__stdcall*)(int*, const char*, int*))P("_AddPrjItem@12");
    auto setTrackNum = (int(__stdcall*)(int*, int, int))P("_SetPrjItemTrackNum@12");
    auto setOffset = (int(__stdcall*)(int*, int, double))P("_SetPrjItemOffset@16");
    auto setItemSel = (int(__stdcall*)(int*, int, int))P("_SetPrjItemSelFlg@12");
    auto setVol = (int(__stdcall*)(int*, int, double))P("_SetTrackVolume@16");
    auto setPan = (int(__stdcall*)(int*, int, double))P("_SetTrackPan@16");
    auto setInv = (int(__stdcall*)(int*, int, int))P("_SetTrackInvertFlg@12");
    auto setMute = (int(__stdcall*)(int*, int, int))P("_SetTrackMuteFlg@12");
    auto setSel = (int(__stdcall*)(int*, int, int))P("_SetTrackSelFlg@12");
    g_setSolo = (int(__stdcall*)(int*, int, int))P("_SetTrackSoloFlg@12");
    auto saveProject = (int(__stdcall*)(int*, const char*))P("_SaveProject@8");
    auto getMix = (void(__stdcall*)(int*, void*, int, int, int, int, int, int*, double*, double*, int, double))
        P("_GetMixDataEx@52");
    if (!createProject || !addTrack || !addItem || !setTrackNum || !setOffset || !setItemSel || !setVol ||
        !setPan || !setInv || !setMute || !setSel || !g_setSolo || !saveProject || !getMix) return 1;

    if (createProject(&g_project) != 0) return 1;
    int* p = g_project;
    addTrack(p); addTrack(p);
    int idx;
    for (int i = 0; i < 4; ++i) if (addItem(p, argv[2], &idx) != 0) return 1;
    setTrackNum(p, 1, 1); setTrackNum(p, 2, 2); setTrackNum(p, 3, 1);
    setOffset(p, 0, 0.0); setOffset(p, 1, 20000.0); setOffset(p, 2, 51234.0); setOffset(p, 3, 90000.0);
    setItemSel(p, 0, 1); setItemSel(p, 2, 1);
    setVol(p, 0, 0.8); setPan(p, 0, 0.3);
    setVol(p, 1, 1.2); setPan(p, 1, -0.6); setInv(p, 1, 1);
    setVol(p, 2, 0.5); setMute(p, 2, 1);
    setSel(p, 0, 1); setSel(p, 2, 1);
    *reinterpret_cast<double*>(reinterpret_cast<char*>(p) + 0x28) = 0.7;
    char* item1 = *reinterpret_cast<char**>(reinterpret_cast<char*>(p) + 0x84100 + 4);
    *reinterpret_cast<short*>(item1 + 0x134) = 2;
    const int nf = *reinterpret_cast<int*>(item1 + 0x118);
    char* cp = *reinterpret_cast<char**>(item1 + 0x204);
    for (int k = 0; k < nf; ++k)
        if (*reinterpret_cast<short*>(cp + (size_t)k * 0x60 + 0x12) == 0)
            *reinterpret_cast<short*>(cp + (size_t)k * 0x60 + 0x16) += 250;
    if (saveProject(p, (out + "mix.vshp").c_str()) != 0) return 1;

    int samples = 0;
    for (int i = 0; i < 4; ++i) {
        char* it = *reinterpret_cast<char**>(reinterpret_cast<char*>(p) + 0x84100 + i * 4);
        const int nT = *reinterpret_cast<int*>(it + 0x11c);
        const double len = *reinterpret_cast<double*>(*reinterpret_cast<char**>(it + 0x208) + (nT - 1) * 16 + 8);
        const double off = *reinterpret_cast<double*>(reinterpret_cast<char*>(p) + 0x4100 + i * 0x200 + 0x110);
        samples = std::max(samples, (int)(len + off));
    }
    samples += 3000;
    const int fs = p[4];
    runCases(out + "orig", samples, fs, [&](double* o, int pos, int n, const int* mode, double* pk, double* lv) {
        int md[5] = {mode[0], mode[1], mode[2], mode[3], mode[4]};
        getMix(p, o, pos, n, 0x101, 0x40, 2, md, pk, lv, 0, 0.0);
    }, origSolo);
    std::printf("samples=%d fs=%d\n", samples, fs);
    return 0;
}

#else
#include <memory>
#include "vslib.h"

static vslib::Project* g_project;
static void portSolo(bool on) { g_project->tracks[1].solo = on ? 1 : 0; }

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: mix_mode_port <outdir/>\n"); return 2; }
    const std::string out = argv[1];
    std::unique_ptr<vslib::Project> project;
    if (vslib::OpenProject(project, (out + "mix.vshp").c_str()) != vslib::kOk) return 1;
    g_project = project.get();
    vslib::Project& p = *project;
    int samples = 0;
    for (int i = 0; i < p.hdr.nItem; ++i)
        samples = std::max(samples, (int)(p.items[i]->time.back().edt + p.prjItems[i].offset));
    samples += 3000;
    runCases(out + "port", samples, p.hdr.sampFreq, [&](double* o, int pos, int n, const int* mode, double* pk, double* lv) {
        vslib::MixMode mm{mode[0], mode[1], mode[2], mode[3], mode[4]};
        vslib::GetMixData(p, o, pos, n, mm, pk, lv);
    }, portSolo);
    std::printf("samples=%d fs=%d\n", samples, p.hdr.sampFreq);
    return 0;
}
#endif
