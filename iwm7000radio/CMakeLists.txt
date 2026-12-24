# SPDX-License-Identifier: GPL-2.0-only
# Intel 7000-series (Wireless-AC 3168, 8086:24FB) experimental On-Demand radio.
cmake_minimum_required(VERSION 3.20)
project(iwm7000radio CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../radiocommon ${CMAKE_CURRENT_BINARY_DIR}/radiocommon)

set(IWM7000_DEFS UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  set(IWM7000_OPTS /W3 /EHsc -Wno-address-of-packed-member -Wno-gnu-variable-sized-type-not-at-end
      -Wno-zero-length-array -Wno-unused-function -Wno-microsoft-anon-tag)
else()
  set(IWM7000_OPTS /W3 /EHsc /wd4005 /utf-8)
endif()

add_executable(iwm7000_probe
  src/iwm7000_probe.cpp
  src/iwm7000.cpp
  src/iwm7000_fw.cpp
)
target_compile_definitions(iwm7000_probe PRIVATE ${IWM7000_DEFS})
target_compile_options(iwm7000_probe PRIVATE ${IWM7000_OPTS})
target_link_libraries(iwm7000_probe PRIVATE radiocommon winmm advapi32 bcrypt)

add_executable(nekodrop-radio-iwm7000radio
  src/iwm7000_radio_main.cpp
  src/iwm7000.cpp
  src/iwm7000_fw.cpp
)
target_compile_definitions(nekodrop-radio-iwm7000radio PRIVATE ${IWM7000_DEFS})
target_compile_options(nekodrop-radio-iwm7000radio PRIVATE ${IWM7000_OPTS})
target_link_libraries(nekodrop-radio-iwm7000radio PRIVATE radiocommon winmm advapi32 bcrypt)

add_executable(iwm7000_selftest
  src/iwm7000_selftest.cpp
  src/iwm7000_fw.cpp
)
target_include_directories(iwm7000_selftest PRIVATE src)
target_compile_definitions(iwm7000_selftest PRIVATE ${IWM7000_DEFS})
target_compile_options(iwm7000_selftest PRIVATE ${IWM7000_OPTS})
target_link_libraries(iwm7000_selftest PRIVATE bcrypt)
