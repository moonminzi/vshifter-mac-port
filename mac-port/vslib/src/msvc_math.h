// 원본 vslib.dll(MSVC, x86 SSE2)에 정적 링크된 CRT 수학 함수의 비트 단위 재현.
// 플랫폼 libm은 마지막 1ulp가 달라 합성 결과가 원본과 어긋나므로, 원본 asm을 그대로 옮겼다.
// 정상 입력 범위만 옮겼고, 특수 입력(음수·0·무한대·NaN·아주 큰 값)은 표준 libm으로 넘긴다.
// -ffp-contract=off 로 빌드해야 한다 (FMA로 합쳐지면 비트가 달라진다).
#pragma once

namespace vslib::crt {

double cos(double x);           // [관찰] 0x100498f0
double sin(double x);           // [관찰] 0x1004ab70
double exp(double x);           // [관찰] 0x10049ab0
double log(double x);           // [관찰] 0x10049d90
double pow(double x, double y); // [관찰] 0x1004a020
inline double atan1() { return 0.78539816339744828; }  // atan(1.0) (Ooura makewt/makect)

} // namespace vslib::crt
