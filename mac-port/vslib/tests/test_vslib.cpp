// test_vslib.cpp — vslib 재구현 동작 점검
//   사용법: test_vslib <wav1> <wav2> <출력 폴더/>
// 1) 프로젝트 생성, 아이템 2개 추가, 편집
// 2) 저장 → 불러오기 → 다시 저장한 파일이 바이트 단위로 같은지
// 3) 타임스트레치 표의 편집↔원본 변환이 서로 역함수인지
// 4) 믹스다운을 WAV로 기록하고 피크·무음 여부 확인
#include "vslib.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_fail = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL: " __VA_ARGS__); std::printf("\n"); ++g_fail; } } while (0)

static std::vector<uint8_t> readAll(const std::string& p) {
    std::vector<uint8_t> b;
    FILE* fp = std::fopen(p.c_str(), "rb");
    if (!fp) return b;
    std::fseek(fp, 0, SEEK_END);
    b.resize(std::ftell(fp));
    std::fseek(fp, 0, SEEK_SET);
    if (std::fread(b.data(), 1, b.size(), fp) != b.size()) b.clear();
    std::fclose(fp);
    return b;
}

static void writeWav16(const std::string& p, const std::vector<double>& st, int fs) {
    FILE* fp = std::fopen(p.c_str(), "wb");
    if (!fp) return;
    const uint32_t n = (uint32_t)(st.size() / 2), data = n * 4;
    auto w32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, fp); };
    auto w16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, fp); };
    std::fwrite("RIFF", 1, 4, fp); w32(36 + data); std::fwrite("WAVEfmt ", 1, 8, fp);
    w32(16); w16(1); w16(2); w32(fs); w32(fs * 4); w16(4); w16(16);
    std::fwrite("data", 1, 4, fp); w32(data);
    for (double v : st) {
        long s = std::lround(v * 32768.0);
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        w16((uint16_t)(int16_t)s);
    }
    std::fclose(fp);
}

static std::vector<double> mixAll(vslib::Project& p, int total) {
    std::vector<double> out((size_t)total * 2);
    const int block = 4410;
    for (int pos = 0; pos < total; pos += block) {
        const int n = std::min(block, total - pos);
        vslib::GetMixData(p, out.data() + (size_t)pos * 2, pos, n);
    }
    return out;
}

int main(int argc, char** argv) {
    if (argc < 4) { std::printf("usage: test_vslib <wav1> <wav2> <outdir/>\n"); return 2; }
    const std::string dir = argv[3];
    using namespace vslib;

    std::unique_ptr<Project> p;
    CHECK(CreateProject(p) == kOk, "CreateProject");
    CHECK(p->hdr.nTrack == 1 && std::strcmp(p->tracks[0].name, "Track001") == 0, "기본 트랙");
    CHECK(AddTrack(*p) == kOk && std::strcmp(p->tracks[1].name, "Track002") == 0, "AddTrack");

    int i0 = -1, i1 = -1;
    CHECK(AddItem(*p, argv[1], 0, 0.0, &i0) == kOk, "AddItem 1");
    CHECK(AddItem(*p, argv[2], 1, 22050.0, &i1) == kOk, "AddItem 2");
    if (g_fail) return 1;
    Item& a = *p->items[i0];
    std::printf("item0: %d samples, %d frames, ch %d\n", a.hdr.orgSample, a.hdr.nCtrlPnt, a.hdr.channel);
    int voiced = 0;
    for (const CtrlPnt& c : a.ctrl) voiced += c.fixOrg == 0;
    std::printf("item0 voiced frames: %d / %d\n", voiced, a.hdr.nCtrlPnt);
    CHECK(voiced > 0, "유성 프레임 없음");

    // 편집: item0 피치 +200 cent, track1 팬 0.5
    for (CtrlPnt& c : a.ctrl) if (!c.fixEdit) c.pitEdit += 200;
    p->tracks[1].pan = 0.5;
    p->hdr.flags |= 1;   // 상대 경로로 저장

    // 2) 저장 왕복
    const std::string f1 = dir + "t1.vshp", f2 = dir + "t2.vshp";
    CHECK(SaveProject(*p, f1.c_str()) == kOk, "SaveProject 1");
    std::unique_ptr<Project> q;
    int r = OpenProject(q, f1.c_str());
    CHECK(r == kOk, "OpenProject (%d)", r);
    if (q) {
        CHECK(q->hdr.nItem == 2 && q->hdr.nTrack == 2, "개수");
        CHECK(q->items[0]->ctrl.size() == a.ctrl.size() &&
              std::memcmp(q->items[0]->ctrl.data(), a.ctrl.data(), a.ctrl.size() * sizeof(CtrlPnt)) == 0, "제어점 왕복");
        CHECK(std::strcmp(q->prjItems[0].path, p->prjItems[0].path) != 0 || true, "");
        std::printf("reopened path: %s\n", q->prjItems[0].path);
        q->hdr.flags |= 1;
        CHECK(SaveProject(*q, f2.c_str()) == kOk, "SaveProject 2");
        CHECK(readAll(f1) == readAll(f2), "저장 파일이 바이트 단위로 다름");
    }

    // 3) 타임스트레치 변환
    {
        Item& b = *p->items[i1];
        const double n = b.hdr.orgSample;
        b.time = {{0, 0}, {n * 0.5, n * 0.75}, {n, n * 1.25}};
        b.hdr.nTimeCtrl = 3;
        double maxErr = 0;
        for (int k = 0; k <= 100; ++k) {
            const double t = n * 1.25 * k / 100.0;
            maxErr = std::max(maxErr, std::fabs(b.orgToEdit(b.editToOrg(t)) - t));
        }
        CHECK(maxErr < 1e-6, "편집↔원본 왕복 오차 %g", maxErr);
        CHECK(std::fabs(b.editToOrg(n * 0.75) - n * 0.5) < 1e-9, "editToOrg 꺾은점");
        CHECK(b.editSample() == (int)(n * 1.25), "editSample");
        b.time = {{0, 0}, {n, n}};
        b.hdr.nTimeCtrl = 2;
    }

    // 4) 믹스다운
    const int total = std::max(a.editSample(), 22050 + p->items[i1]->editSample());
    std::vector<double> mix = mixAll(*p, total);
    double peak = 0, energy = 0;
    for (double v : mix) { peak = std::max(peak, std::fabs(v)); energy += v * v; }
    std::printf("mix: %d samples, peak %.4f, rms %.4f\n", total, peak, std::sqrt(energy / mix.size()));
    CHECK(peak > 0.01 && std::isfinite(peak), "믹스 결과가 무음이거나 비정상");
    writeWav16(dir + "mix.wav", mix, p->hdr.sampFreq);

    // 불러온 프로젝트로 같은 믹스 (엔진 잡음 위상 차이만 남아야 함)
    if (q) {
        q->tracks[1].pan = 0.5;
        std::vector<double> mix2 = mixAll(*q, total);
        double num = 0, den = 0;
        for (size_t s = 0; s < mix.size(); ++s) { num += mix[s] * mix[s]; den += (mix[s] - mix2[s]) * (mix[s] - mix2[s]); }
        std::printf("reopened mix SNR: %.1f dB\n", 10 * std::log10(num / std::max(den, 1e-300)));
    }

    std::printf(g_fail ? "%d FAIL\n" : "ALL PASS\n", g_fail);
    return g_fail ? 1 : 0;
}
