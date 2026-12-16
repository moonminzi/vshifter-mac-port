#pragma once
// WORLD 소스를 컴파일할 때 강제로 넣는 헤더 (-include). 원본 vslib.dll / world4vs3.dll은 WORLD를
// MSVC CRT와 함께 정적 링크했으므로 log·exp·pow·sin·cos를 그 CRT를 옮긴 vslib::crt로 돌린다.
// 시스템 libm은 OS마다 마지막 비트가 달라 (Mac 검증에서 DIO 피치가 최대 17 cent 달라짐) 원본과 어긋난다.
// sqrt·fabs·floor는 IEEE 정확 연산이라 그대로, atan은 atan(1.0)만 쓰이고 정확 반올림 값이 같다.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

#include "msvc_math.h"

#define log(x) ::vslib::crt::log(x)
#define exp(x) ::vslib::crt::exp(x)
#define pow(x, y) ::vslib::crt::pow((x), (y))
#define sin(x) ::vslib::crt::sin(x)
#define cos(x) ::vslib::crt::cos(x)
