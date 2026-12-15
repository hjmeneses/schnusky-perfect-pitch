# Standalone build of the DSP tests and the offline renderer (no OBS needed):
#   cmake -S tests -B build_tests && cmake --build build_tests --config Release
#   ctest --test-dir build_tests -C Release
cmake_minimum_required(VERSION 3.28...3.30)

project(schnusky-perfect-pitch-dsp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(DSP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src/audio")

add_library(
  spp-dsp
  STATIC
  "${DSP_DIR}/correction-engine.cpp"
  "${DSP_DIR}/note-quantizer.cpp"
  "${DSP_DIR}/pitch-detector-yin.cpp"
  "${DSP_DIR}/retro-shifter.cpp"
  "${DSP_DIR}/voicing-detector.cpp"
)
target_include_directories(spp-dsp PUBLIC "${DSP_DIR}")
if(MSVC)
  target_compile_options(spp-dsp PUBLIC /W4)
else()
  target_compile_options(spp-dsp PUBLIC -Wall -Wextra)
endif()

add_executable(dsp-tests dsp/dsp-tests.cpp)
target_link_libraries(dsp-tests PRIVATE spp-dsp)

add_executable(offline-render ../tools/offline-render/main.cpp)
target_link_libraries(offline-render PRIVATE spp-dsp)
if(MSVC)
  target_compile_definitions(offline-render PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

enable_testing()
add_test(NAME dsp COMMAND dsp-tests)
