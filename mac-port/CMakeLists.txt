cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Apple Silicon only")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "")
endif()

project(VocalShifterMac VERSION 0.2.4 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(VSM_BUILD_APP "Build the JUCE GUI app" ON)

# 원본(MSVC x86 SSE2)은 곱셈·덧셈을 따로 반올림한다. Apple clang(arm64)은 기본으로 FMA로 합쳐
# 분석 결과가 비트 단위로 달라지므로 끈다. (vslib 분석기 비교: 끄면 원본과 일치, 켜면 1e-15 차이)
if(NOT MSVC)
    add_compile_options(-ffp-contract=off)
endif()
# 윈도우(MSVC): 한글 문자열 리터럴은 UTF-8, 런타임은 정적 링크 (VC++ 재배포 패키지 없이 실행)
if(MSVC)
    add_compile_options(/utf-8 /bigobj /fp:precise)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

include(FetchContent)

# WORLD (BSD-3-Clause, M. Morise) — world4vs3.dll 내부 코어의 원본
FetchContent_Declare(world
    GIT_REPOSITORY https://github.com/mmorise/World.git
    GIT_TAG        c794856b537758a3d300757db2e5e31685a822c2   # Windows에서 원본과 비교한 커밋
    GIT_SHALLOW    FALSE
    SOURCE_SUBDIR  _no_cmake_)   # 업스트림 CMakeLists는 쓰지 않고 소스만 받는다
FetchContent_MakeAvailable(world)

file(GLOB WORLD_SOURCES ${world_SOURCE_DIR}/src/*.cpp)
add_library(world_core STATIC ${WORLD_SOURCES})
target_include_directories(world_core PUBLIC ${world_SOURCE_DIR}/src)
# 원본은 WORLD를 MSVC CRT와 정적 링크했다 → log·exp·pow·sin·cos를 그 CRT 이식본으로 (vslib/src/world_crt_math.h)
# 이렇게 하면 Mac에서도 분석기(DIO)가 원본과 비트 일치하고, 엔진 합성까지 원본과 같아진다.
# (MSVC는 -include를 모르는 옵션으로 무시했었다 → 윈도우 빌드는 /FI로 같은 헤더를 넣는다)
if(MSVC)
    target_compile_options(world_core PRIVATE /FI${CMAKE_CURRENT_SOURCE_DIR}/vslib/src/world_crt_math.h)
else()
    target_compile_options(world_core PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/vslib/src/world_crt_math.h)
endif()

# Ooura FFT 2006/12/28 (fftsg.c, 원본과 같은 변형). cos/sin은 msvc_math로 돌린다.
# 원본 DLL에 정적 링크된 MSVC CRT 수학 함수(cos/sin/exp/log/pow) 비트 단위 재현
add_library(vslib_crt_math STATIC vslib/src/msvc_math.cpp)
target_include_directories(vslib_crt_math PUBLIC vslib/src)
target_link_libraries(world_core PUBLIC vslib_crt_math)
add_library(ooura_fft STATIC third_party/ooura/fftsg.c)
target_link_libraries(ooura_fft PUBLIC vslib_crt_math)

# 엔진: world4vs3.dll 재구현
add_library(world4vs STATIC engine/src/world4vs.cpp)
target_include_directories(world4vs PUBLIC engine/include)
target_link_libraries(world4vs PUBLIC world_core)

# 엔진 분석 경로 테스트: build/world4vs_test <캐시 출력 폴더/>
add_executable(world4vs_test engine/tests/test_engine.cpp)
target_link_libraries(world4vs_test PRIVATE world4vs)

# vslib.dll 재구현 (프로젝트·포맷·믹서)
add_library(vslib STATIC
    vslib/src/vslib.cpp
    vslib/src/analyzer.cpp
    vslib/src/builtin_synth.cpp
    vslib/src/item_edit.cpp)
target_include_directories(vslib PUBLIC vslib/include)
target_link_libraries(vslib PUBLIC world4vs ooura_fft)

# vslib 테스트: build/vslib_test <wav1> <wav2> <출력 폴더/>
add_executable(vslib_test vslib/tests/test_vslib.cpp)
target_link_libraries(vslib_test PRIVATE vslib)

# 원본 비교 도구 (포팅 쪽). Mac 검증: sh tools/compare/check_mac.sh build <mac-refpack>
option(VSM_BUILD_COMPARE "Build original-vs-port comparison runners" OFF)
if(VSM_BUILD_COMPARE)
    foreach(t ana_compare vslib_builtin_runner item_edit_runner mix_mode_runner morph_runner)
        add_executable(${t} tools/compare/${t}.cpp)
        target_link_libraries(${t} PRIVATE vslib)
    endforeach()
    add_executable(bincmp tools/compare/bincmp.cpp)
endif()

if(VSM_BUILD_APP)
    FetchContent_Declare(juce
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.4
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(juce)

    juce_add_gui_app(VocalShifterMac
        PRODUCT_NAME "VocalShifter Mac"
        COMPANY_NAME "personal-port"
        BUNDLE_ID    "local.personal.vocalshiftermac")

    target_sources(VocalShifterMac PRIVATE
        app/Main.cpp
        app/MainComponent.cpp
        app/AppMenu.cpp
        app/MainTimeline.cpp
        app/MainSettings.cpp
        app/TimelineView.cpp
        app/EditOps.cpp
        app/PitchEditor.cpp
        app/Session.cpp
        app/Theme.cpp)

    target_compile_definitions(VocalShifterMac PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:VocalShifterMac,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:VocalShifterMac,JUCE_VERSION>")

    target_link_libraries(VocalShifterMac PRIVATE
        vslib
        juce::juce_gui_extra
        juce::juce_audio_utils
        juce::juce_audio_devices
        juce::juce_audio_formats
        PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
endif()
