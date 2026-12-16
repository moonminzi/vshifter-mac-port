# vslib.dll 구조 메모 (REA 정적 분석)

vslib.dll sha256 a2bcce5d…1f2f, 32bit, stdcall. 오프셋은 32bit 원본 기준.
[관찰] = 디컴파일에서 직접 확인, [추정] = 사용 맥락으로 추론.

## export 계열
- 내부 API (exe가 사용): `CreateProject`, `AddTrack`, `AddPrjItem*`, `CreateItem*`, `OpenItem`,
  `Get/SetICP_*` (아이템 제어점), `Get/SetIP_*` (아이템 파라미터), `GetII_*` (아이템 정보),
  `Get/SetPrj*`, `Get/SetTrack*`, `GetMixDataEx`, `ExportMixFile*`, `Open/SaveProject`, `AS_*` (분석 보조)
- 공개 SDK API: `Vslib*` (내부 구조체를 고정 레이아웃 구조체로 복사하는 래퍼)

## 프로젝트 (calloc 0x85270) [관찰] CreateProject 0x1001c6f0
| 오프셋 | 형 | 의미 | 기본값 |
|---|---|---|---|
| +0x00 | int | 트랙 수 (최대 0x40) | 1 (AddTrack) |
| +0x04 | int | 아이템 수 (최대 0x400) | 0 |
| +0x10 | int | 샘플레이트 | 44100 |
| +0x14 | int | 박자 분자 [추정] | 4 |
| +0x18 | int | 박자 분모 [추정] | 4 |
| +0x20 | double | 템포 | 120.0 |
| +0x28 | double | 마스터 볼륨 | 1.0 |
| +0x34 | int | [미확인] (MeasBase?) | 16 |
| +0x38 | int | [미확인] | 2 |
| +0x158 | int | [미확인] | 1 |
| +0x100 + t*0x100 | Track | 트랙 64개 | |
| +0x4100 + i*0x200 | PrjItem | 프로젝트 내 아이템 배치 정보 1024개 | |
| +0x84100 + i*4 | Item* | 아이템 객체 | |

### Track (0x100) [관찰] AddTrack 0x1001bb80, VslibGetTrackInfo
| 오프셋 | 형 | 의미 |
|---|---|---|
| +0x00 | char[0x40] | 이름 "Track%03d" |
| +0x40 | double | 볼륨 (1.0) |
| +0x48 | double | 팬 (0) |
| +0x50 | int | 뮤트 |
| +0x54 | int | 솔로 |
| +0x5c..+0x68 | int | [미확인] 0으로 초기화 (invert, morphing group, color, option 후보) |

### PrjItem (0x200) [관찰] VslibGetItemInfo
| +0x000 | char[0x100] | 파일 경로 |
| +0x100 | int | 아이템 고유 번호(1부터, 빈 번호 재사용). 엔진 인스턴스 표 0x100a28f4(12바이트 단위) 인덱스, 캐시 접두어에 들어감 |
| +0x104 | int | 선택 플래그 |
| +0x108 | int | 트랙 번호 |
| +0x110 | double | 오프셋(샘플) |
| +0x120 | double | 440.0 [관찰] AddPrjItemInit 0x1001aff0 |

## Item 객체 [관찰] GetII_*
| 오프셋 | 형 | 의미 |
|---|---|---|
| +0x000 | char[0x100] | 파일 이름 |
| +0x100 | ptr | 파형 캐시 객체 (+0x304 format, +0x30c, +0x310, +0x314) |
| +0x104 | int | 원본 샘플 수 |
| +0x108 | int | 샘플레이트 |
| +0x10c | int | 채널 수 |
| +0x110 | char | SMF 플래그 |
| +0x114 | int | 제어점 간격(샘플) |
| +0x118 | int | 제어점 수 |
| +0x11c | int | 타임스트레치 제어점 수 |
| +0x120 | uint | 플래그 (bit1 = 분석 파라미터 지정됨) |
| +0x124 | u16 | 피치 범위 하한 (MIDI 노트) → 엔진 VSQ_PITCH_RANGE[0] |
| +0x126 | u16 | 피치 범위 폭 → VSQ_PITCH_RANGE[1] |
| +0x128 | u16 | 분석 모드 → VSQ_ANALYZE_MODE |
| +0x134 | short | [미확인] |
| +0x140 | uint | 엔진 플래그 → VSQ_ANALYZE_FLAGS |
| +0x204 | CtrlPnt* | 제어점 배열 |
| +0x208 | TimeCtrl* | 타임스트레치 제어점 배열 (16바이트: double org, double edt). 편집 후 길이 = 마지막 edt |

### CtrlPnt (0x60) [관찰] GetICP_*
| 오프셋 | 형 | ICP 이름 | 엔진 VSFrameParam |
|---|---|---|---|
| +0x00 | s16[4] | pit_analyze (분석 후보 4개) | |
| +0x08 | s16[4] | wave (표시용 L최소/L최대/R최소/R최대) | |
| +0x10 | s16 | fix_org (원래 무성 플래그) | invFlag10 = 1 - 값 |
| +0x12 | s16 | fix_edit (편집 무성 플래그) | invFlag12 = 1 - 값 |
| +0x14 | s16 | pit_org (cent) | pitch |
| +0x16 | s16 | pit_edit (cent) | rec16 |
| +0x18 | s16 | frm (포먼트, cent) | rec18 |
| +0x1a | s16 | breathiness | rec1a (비주기성 조정) |
| +0x1c | s16 | brightness | rec1c |
| +0x1e | s16 | clearness | rec1e |
| +0x20 | double | dyn_org | rec20 |
| +0x28 | double | dyn_edit | rec28 |
| +0x30 | double | vol | rec30 |
| +0x38 | double | pan | rec38 |
| +0x40 | double | sdyn (amp × 상관, 무성이면 0) | |
| +0x48 | double | dsdyn (스펙트럼 플럭스, 아이템 최대값으로 정규화) | |
| +0x50 | s16 | 분석 신뢰도 ×10000 (무성이면 0) | |
| +0x52 | s16 | Heq | rec52 |

## `.vshp` 저장 포맷 [관찰] SaveProject / OpenProject
- `"VSPD"` 길이 8: 버전(2), 파일 전체 크기. 열 때 버전 1·2만, 크기가 실제 길이와 같아야 함
- `"PRJP"` 0x100 → `"TRKP"` 0x100 × nTrack → `"ITMP"` 0x200 × nItem (flags&1이면 `./`, `../` 상대 경로) → `"ITMD"` × nItem
- ITMD 안: `"Itmp"` 0x100 헤더, `"Ctrp"` 0x60 × n, `"Time"` 0x10 × n, 선택적으로 `"Spct"`, `"Note"`(0x20씩), `"Labl"`(0x60씩)
- 포팅본은 원본이 저장한 파일을 열어 다시 저장하면 **바이트 단위로 같다** (tools/compare/vslib_runner.cpp)

## 엔진 슬롯과 합성 경로 [관찰]
- `LoadEngineDll(slot 0..31, path)`: `_OpenWaveFile@12`, `_CloseWaveFile@4`, `_Synthesize@24`, `_SynthesizeW@20`, `_Initialize@4`({8, 0x78c2f615}) → 표 0x100a58f8
- 아이템 헤더 synthMode(+0x134) = 엔진 슬롯 번호. 0·1·2·4는 vslib 내장 합성기(GetSndData 0x10029a20, Ooura FFT), 나머지는 그 슬롯의 엔진
- `UpdateItemTable@4` → 스레드 0x10017770: 엔진 모드 아이템마다 OpenWaveFile. `WaitUpdateItemTable@8`이 진행 상태 반환(0x10000 = 아직 실행 중)
- 엔진 캐시 접두어 `eetmp_0_<synthMode>_<아이템 id>_`, 폴더는 전역 문자열(기본 빈 값 → 작업 폴더)
- engineFlags(+0x140) & 4면 엔진 출력에 내장 합성 출력을 더함

## 믹서 0x100182f0 (모드 0) [관찰]
- 다른 트랙이 솔로면 건너뜀, 뮤트면 건너뜀
- 팬: pan>0이면 L = vol·(1−pan), pan<0이면 R = vol·(1+pan). 위상 반전이면 양쪽 부호 반전
- 트랙 합 × 마스터 볼륨. GetMixDataEx(bits 0x40, flag 0x100이면 클리핑 안 함), 16bit는 rand() 디더
- 메트로놈 0x10019840: 박 길이 fs·60/tempo, 클릭 fs·18/880 샘플, 강박 1760Hz / 약박 880Hz, 종류 0 사인 1 톱니 2 임펄스
- 믹스 모드 (GetMixDataEx 8번째 인자 int[5] = {mode, track, item, start, end}). 모드 1~5는 뮤트·솔로를 보지 않는다
  - 1 트랙 +0x58(select)  2 prjItem +0x104(selected)  3 트랙 번호  4 아이템 번호
  - 5 아이템 번호, 위치는 아이템 안 기준 (start<end면 [start,end)를 0부터), 게인 1.0, 마스터 볼륨 없음
- 레벨(10번째 인자): fs/100 샘플 블록마다 levels[b*130 + t*2 + {L,R}] = 트랙별 |x| 최대, +128 = 마스터
- 모핑: 트랙 +0x64 모핑 그룹(0이 아니면 모두 한 합성기), +0x68 트랙 옵션, prjItem +0x14c 아이템 옵션
  - 1차 루프: 모핑 트랙의 엔진 아이템은 engineFlags&4일 때 내장 출력만 더한다
  - 2차 루프: 위치마다 synthMode 8 아이템의 SynthesizeW 프레임 → 가중치 = 프레임 gain3(heq 필드). 옵션 bit2 아이템은 2차 패스에서 (1−가중치 합)/개수
  - F0 = Σw·f0 / Σw (옵션·트랙 bit0이면 제외, 최소 71), 스펙트럼 = exp(Σ sw·log sp / Σ sw), 비주기성 = exp(Σ sw·log(ap·sp)/Σ sw) / sp (bit1이면 제외)
  - project+0x85108 WORLD 실시간 합성기(fs, 5ms, fft, 버퍼 64, 포인터 100)에 1프레임씩 넣고 64샘플씩 꺼내 기여 아이템 중 가장 작은 트랙에 더함. 블록 끝을 넘은 조각은 다음 호출에 이어 씀, 위치가 이어지지 않으면 Refresh. 모핑 프레임이 없으면 fft 샘플 건너뜀

## 원본과 비교 (tools/compare/vslib_runner.cpp)
- 원본 vslib.dll로 프로젝트 생성·편집(+200 cent, 팬 0.5, 마스터 0.5), world4vs3.dll을 슬롯 3에 올려 믹스 → 포팅본이 그 .vshp를 열어 같은 블록으로 믹스
- 재저장 바이트 일치, 엔진 캐시 파일 이름 일치
- 같은 엔진 캐시를 쓰면 믹스 SNR 273 dB (최대 차이 6e-14) → 프로젝트 로드·콜백·스트레치·팬·마스터 경로가 원본과 같음
- 내장 분석기: 아래 절 참고. 원본이 분석해 저장한 .vshp와 제어점이 비트 단위로 같다

## 내장 아이템 분석기 [관찰] → `vslib/src/analyzer.cpp`
호출: AddPrjItemEx → CreateItemInit 0x10020120 → CreateItemAnalyze 0x100202e0 (반복) → CreateItemTerm 0x10020be0

**청크 구동 (CreateItemAnalyze)**
- 800프레임(4초)씩. 파형은 [청크 시작 − fs, 청크 끝 + fs)를 읽고 범위 밖은 0 (0x1000e060)
- 0x100056c0으로 프레임별 레코드(0x28)·스펙트럼(width+12개) 계산. 레코드 +0 피치(cent), +4/+8/+0xc 같은 값, +0x10 amp×conf, +0x18 amp, +0x20 conf
- 레코드 amp가 하나라도 0.001을 넘으면 유무성 스레드: analyzeMode 2 → 0x10035a50 (DIO + StoneMask), 0 → 0x10035520 (Harvest 계열)
  - 스레드 수 min(8, CPU 수), 스레드당 ceil(프레임/스레드)씩 각자 DIO를 돌린다 → **결과가 CPU 수에 따라 조금 달라진다** (원본 동작)
  - DIO: floor = max(71, 440·2^((low−69)/12)), ceil = 440·2^((low+width−69)/12), 5ms, channels 2, allowed_range 0.2, 앞뒤 100ms 여유. cent 변환의 log(2)는 float로 반올림
- 제어점: pit_analyze[0..3] = 레코드 피치 (모드 0/2면 [0]은 유무성 스레드 결과), dyn_org = amp, sdyn = amp×conf, dsdyn = 이전 프레임 대비 스펙트럼 양의 차 합, +0x50 = conf×10000, wave = 프레임 구간 L/R 최대·최소 ×16384

**프레임 분석 (0x100056c0 → 0x10005320 → 워커 0x10005110)**
- 설정 int[15]: 샘플 수, fs, 0x40(double), 2ch, flags 1, 피치 1, 32, low, width+12, width, 1, 프레임 수, 200, 여백 fs, 생략 플래그
- 전처리 0x10002680: L/R 분리 후 (0.25,0.5,0.25) 1/2 데시메이션 7단, 단마다 합 (L+R)/2
- 빈 i의 주파수 = 440·2^((low+i−69)·(1/12)). 옥타브 k = 32f > fs>>k 인 최소 k (최대 7)
- 서브프레임 수 = (2·(fs/200)) / round(17fs/f) + 1, 1..8. 단일 주파수 DFT 0x10003830: 길이 round(34·fs_k/f), 해밍 창 표, 위상 2^26 고정소수점, sin 표 1024
- 스펙트럼 0x10003b70: 서브프레임 평균 크기, 1로 자름. [0] = (|L|+|R|)/2
- 피치 0x10004c70: 고조파 빗 커널 0x10004020(d=1..8 부배음 빼기, n=1..32 배음 더하기)으로 후보 점수 → 안정 정렬 → 배음 판정(×4/×4/×8) → DFT 크기로 25/5/1 cent 보정 → AMDF(5주기 지연) ±2 cent → 정규화 상관 conf (0x100047b0)
- amp 0x10004ae0: 1.25주기(최소 1프레임) 구간 (최대−최소)/2, L·R 중 큰 값
- sin(1280)·창(1025) 표는 코드에 박힌 상수라 다시 계산하면 비트가 다르다 → 덤프한 비트열을 그대로 씀 (`analyzer_tables.inc`)
- 지수는 ×(1/12), ×(1/1200) 곱으로 계산한다 (나눗셈 아님)

**후처리 (CreateItemTerm)**
- 0x1001eb70: dsdyn ÷ 최대값 (역수 곱)
- 0x1001ed50: dyn_org 5점 평활 2회. 가중치 |j−i|/2 (가운데 0), 결과를 [원래 값, 1.5배]로 묶음. sdyn은 같은 비율로 보정 후 1로 자름
- 0x1001fc10 (모드 0/2): fix_org = (pit_analyze[0] == 0). 최대 dyn M에 대해 10^−2·M 위로 올라가면 유성 시작, 10^−2.4·M 아래로 내려가면 끝(히스테리시스). 유성 구간이 6프레임 미만이거나 구간 최대가 10^−1.6·M 미만이면 무성
- 마지막: fix_edit = fix_org, pit_org = pit_edit = pit_analyze[0], dyn_edit = dyn_org, vol 1, pan 0, frm 0
- 그다음 DetectNote (→ `vslib/src/item_edit.cpp`, 아래 절)

**원본 비교** (`tools/compare/ana_compare.cpp`, 원본 쪽은 AddPrjItem → SaveProject)
- 3초 스테레오 16bit / 3초 모노 24bit / 9.3초 스테레오(3청크, 무음 구간, 좌우 다른 신호) / 6초 48kHz 모노 / 무음 / 4프레임
- 제어점 0x60바이트 전체 일치: 모든 파일에서 전 프레임, 단 48kHz 파일 1프레임만 sdyn 1ulp(2.2e-16) 차이
- `-ffp-contract=off`가 필요하다 (FMA로 합치면 sdyn·dsdyn이 1e-15 어긋남)
- 미이식: analyzeMode 0의 Harvest 계열 유무성(0x10035520, 지금은 DIO로 대신), analyzeMode 1(AnalyzeFixFlg), 기존 아이템 피치 힌트(재분석), SMF 입력

## 내장 합성기 [관찰] → `vslib/src/builtin_synth.cpp` (원본과 비트 단위 일치)

호출 사슬 (모두 asm으로 확인):

| 주소 | 역할 | 포트 |
|---|---|---|
| 0x10029a20 `GetSndData@28` | 편집 범위로 자르고 0 채움, 프레임 구동 후 게인 | `GetSndData` |
| 0x1001feb0 | 상태 초기화: N=1024·2^k(N≥fs/16, k<5), 누적 위상 해닝 창, bark 표, fftsg ip/w, +0x254 리듬 표(0x100개 0) | `initState` |
| 0x10029340 | N 프레임 50% 중첩. 원음 창(org 위치)과 합성 창을 만들고 0x100274c0(모드 0/1/8)·0x10028740(전 모드) 뒤 링 버퍼에 가산 | `frameCore` |
| 0x100273f0 / 0x10026490 | 시간 영역 피치 변환. 모드 0/1/8 PSOLA(에포크 추적, ±0.1 보정 또는 AMDF 0x10025df0, 3그레인 0x10025c60), 모드 2 OLA, 모드 4 리듬(fs/25마다 time 구간별 리듬 경계 [lo,hi) 원음 재생) | `timeDomain` |
| 0x100274c0 | 64배음 포락 보정: 원음/합성음 배음 최대 크기 비를 0.1~4로 잘라 곱하고(모드 1/8), breathiness(10^(b·0.0001·12/20), 배음 사이 ((1-t)t·4)² 가중), 끝으로 원음 피크에 맞춤(늘릴 땐 √) | `spectralCorrect` |
| 0x10028740 | bark 곡선(+0x1a4 밝기, +0x1c4 명료도[engineFlags&4]) × 제어점 brightness/clearness, 배음 곡선(+0x1e4) × heq, engineFlags&2면 홀수 배음 제거. 곡선 보간은 smoothstep (3-2t)t² | `spectralEffects` |
| 0x10026050 | 200 Hz 제어점에서 dynEdit/dynOrg·vol·pan 보간, org 위치 기준 페이드(+0x144/+0x148), 모드 8은 clearness 배율 | `ApplyBuiltinControlGain` |
| 0x10025890 / 0x100259f0 | edt↔org 변환. 모드 4는 늘이지 않고 리듬 경계 앞뒤를 통째로 이동 | `Item::editToOrg` / `orgToEdit` |
| 0x10021a20 `UpdateRhythmTimeCtrl` | time 구간 가운데~끝에서 dynOrg 최소 프레임 → 리듬 경계. CreateItemTerm·OpenItem·CopyItem·DetectAttackTctrl 끝에서 호출 | `UpdateRhythmTimeCtrl` |
| `VslibSetEQGain`/`VslibSetHEQGain` | 15점 곡선을 +0x1a4/+0x1c4/+0x1e4에 기록(int 배열 하위 16비트) | `ItemHeader::*Curve` 직접 |
| `VslibSetPitchArray` 0x1001e910 | +0x27c 배열(cent), +0x280 개수, +0x288 한 칸 샘플. 개수≠0이면 피치 변화량을 제어점 대신 이 배열에서 보간 | `SetPitchArray` |

비트 일치에 필요했던 것:
- FFT는 Ooura **fftsg.c** (fft4g 아님: `cftfsub(n,a,ip,nw,w)`·makeipt 형태). `third_party/ooura/fftsg.c`의 cos/sin을 MSVC CRT 이식본으로 바꿔 씀.
- 원본은 MSVC SSE2 CRT 수학을 정적 링크한다(cos 0x100498f0, sin 0x1004ab70, exp 0x10049ab0, log 0x10049d90, pow 0x1004a020). 플랫폼 libm과 1ulp씩 달라 2%쯤의 샘플이 어긋났으므로 표(0x10054d00~0x1005b640)와 함께 명령 단위로 옮겼다 → `vslib/src/msvc_math.cpp` (`vslib::crt::*`). 무작위 2,000,000회 호출 비트 일치.
- 연산 순서·MINSD/MAXSD 의미·`x*w + 0.0` 같은 무의미해 보이는 덧셈까지 asm 그대로. `-ffp-contract=off` 필수.

원본 비교 (`tools/compare/vslib_builtin_runner.cpp`, 44.1 kHz 스테레오, GetMixDataEx 블록 크기 섞어 호출) — 19개 경우 전부 비트 일치:
무편집 mode 1·2, 게인/팬/페이드(mode 0/1), 피치(mode 0/1/2), 피치+포먼트+브레시니스(mode 0/1), 밝기·명료도·배음 EQ·홀수 배음 제거(mode 0/1/2), time 제어점 15개 늘이기/줄이기+피치(mode 0/1/2/4), 피치 배열(mode 1/2/4).

## 아이템 편집 [관찰] → `vslib/src/item_edit.cpp` (원본과 SaveItem 바이트 일치)
- 노트 0x20: +0 시작 프레임, +4 길이, +8 피치(cent, u16), +0x0a 플래그. 표 용량 최소 0x100, 0x100씩 늘림 (item+0x21c)
- 라벨 0x60: +0 위치, +4 길이, +8 플래그, +0x20 문자열 0x40. 용량 최소 0x20, 0x20씩 (item+0x220)
- AddIP_noteData는 +0/+4/+8만 쓰고, DelIP는 칸을 당기기만 한다 → 앞서 쓰던 칸의 나머지 바이트가 남는다 (저장 파일에도)
- DetectNote 0x10022400: 편집 유성(fixEdit==0) 구간마다 노트(피치 6000) → 0x100224e0 다이내믹스 분할(20프레임 창에서 최대 > 2×최소, 최대가 뒤면 40프레임 안 최대 상승 지점) → 0x100226e0 피치 분할(가중 이동 평균 10회 뒤 150 cent 넘게 벌어지거나, 원래 피치 점프 ≥ 80, 또는 반음 격자에 머무는 음이 둘 이상) → SetNotePitch(유성 프레임의 편집 피치를 편집 다이내믹스로 가중 평균)
- DetectAttackTctrl 0x10024140: thr = hdr+0x136. 편집 다이내믹스 극대점 중 앞 W=(100−thr)/10+1 프레임 최소의 10^((thr/10+1)/20)배를 넘는 것 → 50ms 안 최대만 → 최대의 0.1배 미만 제거 → 파형 ±2·fs/100 범위에서 10ms 창 에너지 차가 가장 큰 위치에 time 제어점 (편집 위치 = 현재 대응)
- CopyItem 0x10021380: 스펙트럼 정보(+0x184~0x18f) 비움, 노트·라벨 용량 재설정. CopyItemEditPrm 0x100250f0: 편집 값만 복사, dst time[1].edt = src 끝 edt, src 중간 제어점 추가
