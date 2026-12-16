// ana_compare.cpp — 원본이 분석해 저장한 .vshp의 제어점과, 포트 분석기 결과를 비교한다.
//   ana_compare <orig.vshp>
// 각 아이템의 원본 파일을 포트로 다시 분석해 필드별 일치율과 최대 차이를 출력한다.
#include "vslib.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace vslib;

static void cmpShort(const char* name, const std::vector<CtrlPnt>& a, const std::vector<CtrlPnt>& b,
                     int16_t (*get)(const CtrlPnt&)) {
    const size_t n = std::min(a.size(), b.size());
    size_t same = 0; int maxd = 0; size_t at = 0;
    for (size_t i = 0; i < n; ++i) {
        const int d = std::abs(get(a[i]) - get(b[i]));
        if (d == 0) ++same;
        if (d > maxd) { maxd = d; at = i; }
    }
    std::printf("  %-8s 일치 %zu/%zu  최대차 %d (프레임 %zu: 원본 %d, 포트 %d)\n", name, same, n, maxd, at,
                n ? get(a[at]) : 0, n ? get(b[at]) : 0);
}

static void cmpDouble(const char* name, const std::vector<CtrlPnt>& a, const std::vector<CtrlPnt>& b,
                      double (*get)(const CtrlPnt&)) {
    const size_t n = std::min(a.size(), b.size());
    size_t same = 0; double maxd = 0; size_t at = 0;
    for (size_t i = 0; i < n; ++i) {
        const double x = get(a[i]), y = get(b[i]);
        if (x == y || (std::isnan(x) && std::isnan(y))) { ++same; continue; }
        const double d = std::fabs(x - y);
        if (!(d <= maxd)) { maxd = d; at = i; }
    }
    std::printf("  %-8s 일치 %zu/%zu  최대차 %.3g (프레임 %zu: 원본 %.9g, 포트 %.9g)\n", name, same, n, maxd, at,
                n ? get(a[at]) : 0.0, n ? get(b[at]) : 0.0);
}

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: ana_compare <orig.vshp>\n"); return 2; }
    std::unique_ptr<Project> po;
    int r = OpenProject(po, argv[1]);
    if (r) { std::printf("OpenProject -> %d\n", r); return 1; }
    int mismatch = 0;
    for (int k = 0; k < kMaxItems; ++k) {
        Item* io = po->items[k].get();
        if (!io) continue;
        std::unique_ptr<Project> pp;
        CreateProject(pp);
        pp->hdr.sampFreq = io->hdr.sampFreq;
        int idx = -1;
        r = AddItem(*pp, io->fileName.c_str(), 0, 0.0, &idx);
        if (r || idx < 0) { std::printf("item %d: AddItem(%s) -> %d\n", k, io->fileName.c_str(), r); ++mismatch; continue; }
        Item* ip = pp->items[idx].get();
        std::printf("item %d: %s  프레임 원본 %zu / 포트 %zu\n", k, io->fileName.c_str(), io->ctrl.size(), ip->ctrl.size());
        const auto& A = io->ctrl;
        const auto& B = ip->ctrl;
        cmpShort("pa0", A, B, [](const CtrlPnt& c) { return c.pitAnalyze[0]; });
        cmpShort("pa1", A, B, [](const CtrlPnt& c) { return c.pitAnalyze[1]; });
        cmpShort("pa2", A, B, [](const CtrlPnt& c) { return c.pitAnalyze[2]; });
        cmpShort("pa3", A, B, [](const CtrlPnt& c) { return c.pitAnalyze[3]; });
        cmpShort("waveLmax", A, B, [](const CtrlPnt& c) { return c.wave[0]; });
        cmpShort("waveRmin", A, B, [](const CtrlPnt& c) { return c.wave[3]; });
        cmpShort("fixOrg", A, B, [](const CtrlPnt& c) { return c.fixOrg; });
        cmpShort("pitOrg", A, B, [](const CtrlPnt& c) { return c.pitOrg; });
        cmpShort("_50", A, B, [](const CtrlPnt& c) { return c._50; });
        cmpDouble("dynOrg", A, B, [](const CtrlPnt& c) { return c.dynOrg; });
        cmpDouble("sdyn", A, B, [](const CtrlPnt& c) { return c.sdyn; });
        cmpDouble("dsdyn", A, B, [](const CtrlPnt& c) { return c.dsdyn; });
        cmpDouble("vol", A, B, [](const CtrlPnt& c) { return c.vol; });
        {
            size_t same = 0, n = std::min(A.size(), B.size());
            for (size_t i = 0; i < n; ++i) same += std::memcmp(&A[i], &B[i], sizeof(CtrlPnt)) == 0;
            std::printf("  제어점 0x60바이트 전체 일치 %zu/%zu\n", same, n);
            if (same != n || A.size() != B.size()) ++mismatch;
        }
        if (argc > 2) {   // 프레임별 덤프 (pa0..3, 원본/포트)
            FILE* fp = std::fopen(argv[2], "a");
            for (size_t i = 0; i < std::min(A.size(), B.size()); ++i)
                std::fprintf(fp, "%d %zu  %d %d %d %d | %d %d %d %d  %d %d  %.6g %.6g\n", k, i,
                             A[i].pitAnalyze[0], A[i].pitAnalyze[1], A[i].pitAnalyze[2], A[i].pitAnalyze[3],
                             B[i].pitAnalyze[0], B[i].pitAnalyze[1], B[i].pitAnalyze[2], B[i].pitAnalyze[3],
                             A[i]._50, B[i]._50, A[i].dynOrg, B[i].dynOrg);
            std::fclose(fp);
        }
    }
    return mismatch ? 1 : 0;   // 모든 아이템의 제어점이 바이트 단위로 같으면 0
}
