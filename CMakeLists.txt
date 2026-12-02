cmake_minimum_required(VERSION 3.21)
project(DungOffice VERSION 0.1.0 LANGUAGES C CXX)

# One version for app, package and installer. Explicit release tags are
# optional; ordinary development builds use the project version.
set(DUNG_RELEASE_VERSION "$ENV{DUNG_RELEASE_TAG}" CACHE STRING "Release tag or version")
set(DUNG_APP_VERSION "${PROJECT_VERSION}")
if(NOT DUNG_RELEASE_VERSION STREQUAL "")
  string(REGEX REPLACE "^[vV]" "" DUNG_APP_VERSION "${DUNG_RELEASE_VERSION}")
  if(NOT DUNG_APP_VERSION MATCHES "^[0-9]+[.][0-9]+[.][0-9]+(-[A-Za-z0-9]+([.][A-Za-z0-9]+)*)?$")
    message(FATAL_ERROR "Invalid Dung Office release version: ${DUNG_RELEASE_VERSION}")
  endif()
  string(REGEX MATCH "^[0-9]+[.][0-9]+[.][0-9]+" _dung_numeric_version "${DUNG_APP_VERSION}")
  string(REPLACE "." ";" _dung_version_parts "${_dung_numeric_version}")
  foreach(_dung_part IN LISTS _dung_version_parts)
    string(LENGTH "${_dung_part}" _dung_part_length)
    if(_dung_part_length GREATER 9)
      message(FATAL_ERROR "Release version component is too large")
    endif()
  endforeach()
  string(LENGTH "${DUNG_APP_VERSION}" _dung_version_length)
  if(_dung_version_length GREATER 79)
    message(FATAL_ERROR "Release version is too long")
  endif()
endif()
file(WRITE "${CMAKE_BINARY_DIR}/dung-office-version.txt" "${DUNG_APP_VERSION}\n")
message(STATUS "Dung Office application version: ${DUNG_APP_VERSION}")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(DUNG_BUILD_APP "Build giao diện Dũng Office (cần Qt 6)" ON)
option(DUNG_BUILD_TESTS "Build công cụ kiểm thử dung-smoketest" ON)

if(MSVC)
  add_compile_options(/utf-8 /W3 /permissive-)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

# Small, statically linked open-source dependencies, also used in headless QA.
add_library(dung-miniz STATIC third_party/miniz/miniz_tinfl.c)
target_include_directories(dung-miniz PUBLIC third_party/miniz)
target_compile_definitions(dung-miniz PUBLIC
  MINIZ_NO_ZLIB_APIS MINIZ_NO_ARCHIVE_APIS MINIZ_NO_DEFLATE_APIS MINIZ_NO_STDIO)
add_library(dung-tinyxml2 STATIC third_party/tinyxml2/tinyxml2.cpp)
target_include_directories(dung-tinyxml2 PUBLIC third_party/tinyxml2)

# ---- engine: bọc LibreOfficeKit, không phụ thuộc giao diện ----
add_library(dungengine STATIC
  engine/src/Engine.cpp
  engine/src/FormatPolicy.cpp
  engine/src/FeatureScan.cpp)
target_link_libraries(dungengine PRIVATE dung-miniz dung-tinyxml2)
target_include_directories(dungengine
  PUBLIC engine/include
  PRIVATE third_party/libreofficekit/include)
if(UNIX)
  target_link_libraries(dungengine PUBLIC ${CMAKE_DL_LIBS})
endif()

if(DUNG_BUILD_TESTS)
  # Kiểm thử quét tính năng sẽ mất (không cần Qt/LibreOffice)
  add_executable(dung-featurescan-test tests/featurescan/featurescan_tests.cpp engine/src/FeatureScan.cpp)
  target_include_directories(dung-featurescan-test PRIVATE engine/include)
  target_link_libraries(dung-featurescan-test PRIVATE dung-miniz dung-tinyxml2)
  add_executable(dung-smoketest tools/smoketest/main.cpp tools/smoketest/ppt_tests.cpp tools/smoketest/excel_tests.cpp tools/smoketest/template_fidelity.cpp tools/smoketest/recover_tests.cpp tools/smoketest/preedit_tests.cpp tools/smoketest/sweep_tests.cpp)
  target_link_libraries(dung-smoketest PRIVATE dungengine)
  target_include_directories(dung-smoketest PRIVATE third_party/libreofficekit/include app/src/excel)
  if(WIN32)
    target_link_libraries(dung-smoketest PRIVATE shell32)
  endif()
  # Đăng ký từ điển Hunspell vi cho engine: kiểm thử sinh khối registrymodifications (không chạy LibreOffice) + thăm dò gạch chân đỏ
  add_executable(dung-spelldicttest tests/spell/dict_tests.cpp)
  target_link_libraries(dung-spelldicttest PRIVATE dungengine)
  target_include_directories(dung-spelldicttest PRIVATE engine/include third_party/libreofficekit/include)
  add_executable(dung-spellprobe tools/probe/spellprobe.cpp)
  target_link_libraries(dung-spellprobe PRIVATE dungengine)
  target_include_directories(dung-spellprobe PRIVATE third_party/libreofficekit/include)
  # Thăm dò: gõ chữ rồi kiểm tra engine có vẽ lại tile không (Writer, Calc, Impress)
  add_executable(dung-repaintprobe tools/probe/repaint.cpp)
  target_link_libraries(dung-repaintprobe PRIVATE dungengine)
  target_include_directories(dung-repaintprobe PRIVATE third_party/libreofficekit/include)
endif()

if(DUNG_BUILD_APP)
  add_subdirectory(app)
endif()

# OOXML playback is part of the Windows desktop application. Headless and
# Linux-only QA can still select the standalone renderer explicitly.
set(DUNG_PPT_NATIVE_DEFAULT OFF)
if(WIN32 AND DUNG_BUILD_APP)
  set(DUNG_PPT_NATIVE_DEFAULT ON)
endif()
option(DUNG_BUILD_PPT_NATIVE_PROBE "Build native OOXML PPTX player" ${DUNG_PPT_NATIVE_DEFAULT})
if(WIN32 AND DUNG_BUILD_APP AND NOT DUNG_BUILD_PPT_NATIVE_PROBE)
  message(FATAL_ERROR "Windows DungOffice requires the native OOXML PPTX player")
endif()
if(DUNG_BUILD_PPT_NATIVE_PROBE)
  find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Quick)
  add_library(dung-ppt-native STATIC
    app/src/ppt/native/NativePlayer.cpp app/src/ppt/native/NativePlayer.h)
  target_include_directories(dung-ppt-native PUBLIC app/src/ppt)
  target_link_libraries(dung-ppt-native PUBLIC Qt6::Core Qt6::Gui Qt6::Quick)
  if(TARGET DungOffice)
    target_sources(DungOffice PRIVATE app/src/ppt/native/NativeEditor.cpp app/src/ppt/native/NativeEditor.h)
    target_link_libraries(DungOffice PRIVATE dung-ppt-native)
    target_compile_definitions(DungOffice PRIVATE DUNG_NATIVE_PPT_EDITOR=1)
  endif()
  add_executable(dung-pptnativeprobe
    tools/pptx-native-probe/main.cpp
    app/src/ppt/PptTransition.cpp
    app/src/word/PageMargins.cpp
    app/src/tools/filetools/ZipLite.cpp)
  target_link_libraries(dung-pptnativeprobe PRIVATE dung-ppt-native dung-miniz)
  # Allow pure native QA with DUNG_BUILD_APP=OFF; no office modules or LOK.
  if(NOT TARGET dung-ppttransitiontest)
    add_executable(dung-ppttransitiontest
      tests/ppt/transition_tests.cpp
      app/src/ppt/PptTransition.cpp
      app/src/word/PageMargins.cpp
      app/src/tools/filetools/ZipLite.cpp)
    target_include_directories(dung-ppttransitiontest PRIVATE app/src/ppt)
    target_link_libraries(dung-ppttransitiontest PRIVATE Qt6::Core Qt6::Gui dung-miniz)
    set_target_properties(dung-ppttransitiontest PROPERTIES AUTOMOC OFF)
  endif()
endif()

# Native XLSX and shared package QA, without LibreOfficeKit or GUI.
option(DUNG_BUILD_NATIVE_XLSX_TESTS "Build native XLSX model tests" OFF)
if((DUNG_BUILD_APP AND DUNG_BUILD_TESTS) OR DUNG_BUILD_NATIVE_XLSX_TESTS)
  find_package(Qt6 6.4 REQUIRED COMPONENTS Core)
  add_executable(dung-nativexlsxtest tests/excel/native_workbook_tests.cpp
    app/src/tools/filetools/ZipLite.cpp app/src/word/PageMargins.cpp)
  find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets)
  target_link_libraries(dung-nativexlsxtest PRIVATE Qt6::Core Qt6::Widgets dung-miniz)
endif()

# Design/Diagram runs without LibreOffice and can be tested independently.
option(DUNG_BUILD_DESIGN_TESTS "Build native Design workspace tests" OFF)
if(DUNG_BUILD_APP OR DUNG_BUILD_DESIGN_TESTS)
  find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets)
  add_executable(dung-designtest tests/design/design_tests.cpp)
  target_link_libraries(dung-designtest PRIVATE Qt6::Widgets)
  add_executable(dung-datatest tests/data/data_tests.cpp app/src/tools/dataassist/DataChecks.cpp
    app/src/tableutil/XlsxSource.cpp app/src/tools/filetools/ZipLite.cpp)
  target_link_libraries(dung-datatest PRIVATE Qt6::Widgets dung-miniz)
endif()

# Công cụ Word (nguồn thêm vào dung-smoketest và DungOffice)
include(app/src/word/word.cmake)

# All callers of ZipLite must use the same decoder in app and tests.
if(TARGET dung-miniz)
  foreach(t DungOffice dung-filetest dung-filesearchtest dung-tabletest dung-templatetest dung-margintest dung-ppttransitiontest dung-pptplaybacktest)
    if(TARGET ${t})
      target_link_libraries(${t} PRIVATE dung-miniz)
    endif()
  endforeach()
endif()
