# VocalShifter LE 3.47 → macOS (Apple Silicon M4) 네이티브 포팅 계획

> 개인 사용 목적의 상호운용 포팅. readme상 저작권은 원작자(あっきー)에게 있으며, 결과물 재배포는 원작자 허락 없이는 하지 않는다.

## 1. 바이너리 구성 (REA 정적 분석 결과)

| 파일 | 형식 | 역할 | OS 의존성 | Evidence |
|---|---|---|---|---|
| `vocalshifter_le.exe` | PE32 x86 | GUI 본체 | USER32/GDI32/COMCTL32/COMDLG32/WINMM/OLE 등 11개 DLL, import 229개. **vslib.dll을 정적 import하지 않음** → 런타임 동적 로드 | ev_0f97cab9… |
| `vslib.dll` | PE32 x86, stdcall | 프로젝트/트랙/아이템 모델, 분석, 믹스, 파일 I/O. export 287개 | **KERNEL32만** (CRT·파일·스레드·LoadLibrary) → GUI 없음, 순수 연산 | ev_97d0c353…, ev_d36c19f6… |
| `world4vs3.dll` | PE32 x86 | WORLD 기반 분석·합성 엔진 (vslib이 `LoadEngineDll`로 로드) | KERNEL32 + `timeGetTime` | ev_b84f4f53…, ev_c3f2e7af… |
| `vsvst.dll` | PE32 x86 (내부명 vsbridge.dll) | VST2 브리지 플러그인 (`VSTPluginMain`) | — | ev_db011e15… |
| `vsrcv.exe` | PE32 x86 | 프로젝트 복구 도구 | — | 미분석 |

### 관찰된 사실
- `vslib!LoadEngineDll(slot, path)` (0x10017590): 슬롯 32개, `LoadLibraryA` 후 `_OpenWaveFile@12`, `_CloseWaveFile@4`, `_Synthesize@24`, `_SynthesizeW@20`, `_Initialize@4`를 GetProcAddress. `Initialize`에는 `{8, 0x78c2f615}` 구조체를 넘김. (ev_80b85a34…)
- `world4vs3!Initialize` 는 최대 8바이트 설정 블록을 전역에 복사만 함.
- `world4vs3!SynthesizeW` 는 vslib이 넘기는 **콜백 테이블**(함수 포인터 구조체)을 호출해 프레임 파라미터를 받아오고, 스펙트럼(+0x1a8)/비주기성(+0x1ac) 프레임 배열을 복사한 뒤 내부 합성 함수 3개를 호출. breathiness/brightness/clearness로 보이는 값을 `(v+10000)*0.0001` 배율로 변환. (ev_ff9229b8…)
- 즉 world4vs3는 **원본 WORLD를 수정·래핑한 것**이라 upstream WORLD로 바로 바꿀 수는 없음. 다만 내부의 F0 추정, CheapTrick, D4C, 합성 코어는 upstream WORLD(BSD-3, C++) 코드로 다시 짤 수 있을 것으로 보임 (추정, 대조 검증 필요).
- vslib 내 문자열 `"%s%s_%d.wav"`: 임시 WAV 캐시 파일 이름 패턴.

## 2. 포팅 전략

Win32 GUI는 기계적으로 옮길 수 없다. 그래서 **엔진은 디컴파일해서 C/C++로 다시 짜고, GUI는 새로 만든다.**

```
┌────────────── macOS 앱 (새로 작성) ──────────────┐
│ GUI: SwiftUI/AppKit  또는  JUCE(C++)              │
│ 오디오: CoreAudio / AVAudioEngine                 │
└───────────────┬──────────────────────────────────┘
                │ C ABI (vslib.h — 원본 export 시그니처 유지)
┌───────────────▼──────────────────────────────────┐
│ libvslib (arm64, 디컴파일 기반으로 다시 짠 것)    │
│  - 프로젝트(.vshp) 읽기/쓰기, 트랙/아이템 모델    │
│  - 분석, 믹스, 타임스트레치, 노트 검출            │
└───────────────┬──────────────────────────────────┘
                │ 엔진 인터페이스 5개 함수
┌───────────────▼──────────────────────────────────┐
│ libworld4vs (arm64): upstream WORLD + 래퍼 재구현 │
└──────────────────────────────────────────────────┘
```

### 단계
1. **엔진 인터페이스 확정**: world4vs3 export 5개의 인자 구조체, 콜백 테이블 레이아웃, 내부 상태 구조체(≥0x1d4 바이트)를 복원 → `world4vs.h`
2. **world4vs 재구현**: upstream WORLD 소스를 기준으로 수정된 부분만 diff 분석 (`match_native_functions`로 함수 매칭)
3. **vslib 재구현**: export 287개를 다음 그룹으로 나눠 차례로 진행
   - 단위 변환 (`AS_Cent2Freq` 등): 작음, 먼저
   - 프로젝트 파일 I/O (`OpenProjectEx`, `SaveProject`): 포맷 문서화를 겸함
   - 트랙/아이템 getter/setter (`GetICP_*`, `SetIP_*` …): 대부분 구조체 필드 접근
   - 분석 (`AS_AnalyzeWaveData*`, `CreateItemAnalyze`, `DetectNote`)
   - 믹스·합성 (`GetMixDataEx`, `ExportMixFile*`): 핵심 DSP
4. **검증 하니스**: Windows(x86)에서 원본 DLL을, Mac에서 포팅본을 같은 입력으로 돌려 출력 샘플 비교(허용 오차 내). 64bit double 연산이라 x87 vs NEON 미세 오차는 감안
5. **GUI**: exe의 리소스(메뉴, 다이얼로그, 문자열)와 manual PDF를 기준으로 기능 목록을 만들고 새로 구현
6. (선택) VST 브리지 → AU/VST3 플러그인

## 3. 진행 상황
- [x] GUI 프레임워크: **JUCE 8** 결정
- [x] 엔진 인터페이스 1차 복원 → `engine/include/world4vs.h`
  - 호스트 콜백 테이블 11개 항목, Query 코드 5개, 프레임 레코드(0x50), 스트레치 레코드(0x10), 캐시 파일 포맷
- [x] CMake 프로젝트 뼈대 (WORLD + JUCE를 FetchContent로 받음, arm64 전용)
- [x] `W4VS_OpenWaveFile` 분석 경로 구현 — Windows x64(zig clang)에서 컴파일·실행 확인, 테스트 `engine/tests/test_engine.cpp`
  - 합성 WAV(200/220Hz, 비브라토)에서 F0 중앙값 오차 0.1%, 40초 파일은 2구간 분할 후 경계에서 F0 급변 없음, 캐시 재로드 동작
  - **원본 비교 완료** (`tools/compare/`: 32bit 러너로 원본 DLL, 64bit 러너로 포팅본, 같은 입력 6종)
    - st 헤더·구간 분할·유무성: 전부 일치 (Harvest / mono 24bit / 좁은 범위 / DIO mode2 / 호스트 피치 / 40초 2구간)
    - f0 상대오차 ≤ 7e-15, sp ≤ 5e-9 dB: 부동소수점 반올림 수준
    - ap 최대 1.3e-3 (0.012 dB). 난수 시드는 동일 → D4C 버전 차이로 추정, 청감상 무의미
    - 이 과정에서 고친 것: 피치 범위 = MIDI 노트(하한, 폭), D4C threshold 0.3, DIO 인자(40/800/ch2/speed1), 헤더 프레임 수 규칙, 분할 시 bestVal 갱신 규칙
  - WAV 읽기(PCM 8/16/24/32, float 32/64, 스테레오→평균), CRC32 캐시명, 구간 분할, Harvest/DIO/호스트 피치, CheapTrick, D4C, 캐시 쓰기·로드, 실시간 합성기 초기화
  - 원본 비교로 확정된 값: D4C threshold 0.3, number_of_pointers = f0Length, 호스트 피치 플래그 0x8, cent→Hz(A4=6900)
- [x] `W4VS_SynthesizeW` / `W4VS_Synthesize` 구현
  - SynthesizeW: 출력 위치 → 프레임, 피치 배율 2^((편집-원래)/1200), 포먼트 이동(log 스펙트럼 interp1), 비주기성 조정, 음량
  - Synthesize: 위치마다 프레임 1개를 WORLD 실시간 합성기에 넣고 64샘플씩 꺼내 스테레오로 씀. 무성 프레임은 앞뒤 9프레임의 유성 레코드로 피치 편집량 결정, 이어지는 호출은 남은 출력 재사용, 점프하면 Refresh. 끝에 1/200초 단위 좌우 음량(팬) 보간
  - 원본 특이 동작 재현: 합성 잡음 난수는 전역 상태 하나를 이어 씀(Refresh 때 재시드 안 함)
  - **원본 비교** (`tools/compare/compare_synth.py`, 편집값을 프레임마다 바꾸고 0.9배 타임스트레치, 블록 크기 불규칙 + 중간 점프)
    - 각자 분석한 캐시로: SynthesizeW f0 ≤ 7e-15, sp ≤ 2e-3 dB / Synthesize 파형 SNR 86~97 dB
    - 원본 캐시를 포팅본에 넣으면: SynthesizeW 완전 일치, Synthesize SNR 240~271 dB (double 반올림 수준) → 남은 차이는 전부 분석 단계 D4C 차이
  - 알려진 차이: 원본은 분석(CheapTrick/D4C)도 같은 전역 난수를 재시드·소비하므로, 같은 프로세스에서 새로 분석한 직후의 합성 잡음 위상은 다르다 (청감 차이 없음)
- [x] vslib 재구현 1차 → `vslib/` (구조·포맷은 `docs/vslib_layout.md`)
  - 프로젝트/트랙/아이템, `.vshp` 저장·열기(상대 경로), 스트레치 표 변환, 엔진 콜백 11개, UpdateItemTable, 믹스(모드 0), 메트로놈
  - **원본 비교**: 원본이 저장한 .vshp를 열어 재저장하면 바이트 일치. 같은 엔진 캐시로 믹스 SNR 273 dB
- [x] vslib 내장 분석기 이식 → `vslib/src/analyzer.cpp` (CreateItemAnalyze/Term, 0x100056c0 계열, DIO 유무성, 후처리)
  - **원본 비교** (`tools/compare/ana_compare.cpp`): 6개 파일(다중 청크·48kHz·무음·초단편 포함) 제어점 0x60바이트가 전 프레임 일치 (48kHz 1프레임 sdyn 1ulp 제외)
  - 남은 것: analyzeMode 0(Harvest 계열 0x10035520)·1, 재분석 시 피치 힌트
- [x] vslib 내장 합성기 이식 → `vslib/src/builtin_synth.cpp` (synthMode 0·1·2·4, 구조는 `docs/vslib_layout.md`)
  - GetSndData 0x10029a20 → 프레임 구동 0x10029340 → 시간 영역 PSOLA/OLA/리듬 0x10026490 → 포락 보정 0x100274c0 → 밝기·명료도·배음 EQ 0x10028740 → 게인/팬/페이드 0x10026050
  - FFT는 Ooura fftsg.c, 삼각·지수·로그·거듭제곱은 원본에 정적 링크된 MSVC SSE2 CRT를 표째로 옮김 (`vslib/src/msvc_math.cpp`)
  - 리듬 모드용 UpdateRhythmTimeCtrl·모드 4 시간 변환, VslibSetPitchArray 피치 배열, EQ 곡선(VslibSetEQGain/HEQGain) 필드 포함
  - **원본 비교**: 편집 종류 19가지(피치·포먼트·브레시니스·밝기·명료도·배음 EQ·홀수 배음 제거·게인/팬/페이드·time 늘이기·피치 배열 × 모드) 출력이 전 샘플 비트 일치
- [x] 아이템 편집 → `vslib/src/item_edit.cpp`
  - DetectNote(유성 구간 → 다이내믹스 어택·피치 이동으로 분할 → SetNotePitch), 아이템을 만들 때 자동 실행
  - DetectAttackTctrl(편집 다이내믹스 어택 → 파형 10ms 에너지 차로 위치 → time 제어점), AddTimeCtrl(AddIP_tctrlTime)
  - 노트·라벨 표 Add/Del/Get/Set/Sort (원본처럼 용량 단위, 지운 칸의 바이트가 남는 동작까지), CopyItem, CopyItemEditPrm
  - **원본 비교** (`tools/compare/item_edit_runner.cpp`): 음원 5개 × 11단계(생성·재검출·어택 검출 2회·라벨/노트 조작·복사)의 SaveItem 바이트가 전부 일치 (노트 최대 84개, time 제어점 최대 442개)
- [x] 믹스 모드 1~5 (선택 트랙·선택 아이템·트랙 지정·아이템 지정·아이템 구간), peak, 10ms 레벨 미터
  - **원본 비교** (`tools/compare/mix_mode_runner.cpp`): 8가지 경우의 믹스·peak·레벨이 전 샘플 비트 일치
- [x] 모핑 (모핑 그룹 트랙의 synthMode 8 아이템): 엔진 SynthesizeW 프레임을 가중 평균해 vslib 안 WORLD 실시간 합성기로 합성
  - **원본 비교** (`tools/compare/morph_runner.cpp`, world4vs3.dll 슬롯 8, 같은 엔진 캐시): 4가지 경우 SNR 266~277 dB (double 반올림 수준)
- [ ] 남은 vslib 기능: analyzeMode 0·1, CreateNoteWeight(0x10022fa0), CopyTrack/CopyPrjItem 같은 프로젝트 편집 래퍼, ExportMixFile
- [ ] JUCE GUI

### Mac에서 빌드
```sh
cd mac-port
cmake -B build -G Xcode     # 또는 -G Ninja
cmake --build build --config Release
open build/VocalShifterMac_artefacts/Release/"VocalShifter Mac.app"
```
엔진만 빌드하려면 `-DVSM_BUILD_APP=OFF`.

### Mac(arm64) 이식성 점검 (Windows에서 미리 확인한 것)
- zig로 `aarch64-macos` 크로스 컴파일: vslib·엔진·WORLD·Ooura와 시험 프로그램 7개가 오류·경고 없이 Mach-O arm64로 빌드·링크됨 (Mac에서 실행은 아직)
- 시스템 수학 라이브러리(libm)는 OS마다 마지막 비트가 다를 수 있다 → 원본과 비트 단위로 맞춰야 하는 곳은 모두 원본 CRT를 옮긴 `crt::` 사용 (분석기의 pow/log, 메트로놈 sin까지). 남은 `std::`는 sqrt·fabs뿐(IEEE 정확 반올림이라 OS 무관)
- 실수→정수 변환이 범위를 넘으면 x86과 ARM 결과가 다르다 (NaN → x86 −2³¹, ARM 0). float-cast-overflow 검사를 켠 빌드로 모든 비교 시험을 돌려 해당 변환이 한 번도 없음을 확인
- FMA 합치기는 `-ffp-contract=off`로 끔. WORLD는 비교한 커밋(c794856)으로 고정
- 엔진(WORLD) 경로는 시스템 libm을 쓰므로 Mac에서는 Windows와 비트까지 같지 않을 수 있다 (원래도 원본과 SNR 비교 대상)

### Mac에서 원본 비교
원본 DLL은 Mac에서 못 돌리므로, Windows에서 원본으로 만든 기준 데이터(`../mac-refpack`, 133MB)를 Mac에 복사해 포팅본 결과와 비교한다.
```sh
cmake -B build -DVSM_BUILD_APP=OFF -DVSM_BUILD_COMPARE=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
sh tools/compare/check_mac.sh build ../mac-refpack
```
분석기(4개 음원) · 내장 합성기 19가지 · 아이템 편집 6음원×11단계 · 믹스 모드 8가지는 비트 일치, 모핑 4가지는 SNR 120 dB 이상이면 통과. Windows에서 같은 스크립트 결과: 통과 108, 실패 0

## 4. 미확인 사항
- exe가 vslib를 로드하는 경로와 호출 순서 (exe 미디컴파일, world4vs3.dll을 어느 슬롯에 올리는지 포함)
- 엔진 캐시 접두어 첫 숫자(`eetmp_0_…`)의 의미
- D4C ap 차이(최대 1.3e-3)의 정확한 원인 (원본이 쓴 WORLD 버전)
- VSFrameParam의 +0x00, +0x08, +0x3C/+0x40/+0x44 필드의 GUI상 의미
- vslib 1185개 함수 중 CRT를 뺀 실제 사용자 함수 수
- Mac(Apple libm)의 pow/log가 MSVC CRT와 마지막 비트까지 같은지 (분석기 정수 결과에 드물게 영향 가능, 아직 Mac에서 미검증)
