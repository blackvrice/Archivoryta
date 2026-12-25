cmake_minimum_required(VERSION 3.28)
project(Archivoryta VERSION 0.2.0 DESCRIPTION "Cross-platform C++23 archive SDK" LANGUAGES C CXX)

# Archivoryta — 독립 C++23 범용 아카이브 SDK. docs/Architecture.md
#
# 타깃: Archivoryta::Archivoryta (정적 또는 공유 — 한 빌드 트리에 한 종류)
#   Core · Stream · Path · Format (ZIP · TAR · TAR.GZ/ZST/LZ4) · Compression (Compressoryta 어댑터) · Reader · Writer
#   · Security (안전한 추출) · Integrity · VFS (읽기 전용 Archive FileSystem) · Package (선택) · C ABI · CLI
#
# 의존 SDK (archivoryta.lock.json — 정확한 버전 + SHA-256, 바이너리 패키지 우선):
#   Axiontela 0.3.0      Base (Error 연동) · Text (UTF-8) · Utility (SHA-256) · IO (디렉터리 · rename 재시도)
#   Compressoryta 0.1.0  Raw DEFLATE · gzip · Zstandard · LZ4 Frame 스트리밍 · CRC32
#   Serivexa 0.2.0       (선택, ARCHIVORYTA_ENABLE_PACKAGE) PackageManifest JSON · CLI --json
#   Thesoryta · Nexoryta 는 의존하지 않는다 (상위 SDK 가 Archivoryta 를 쓴다 — docs/Dependencies.md)

set(ARCHIVORYTA_IS_TOP_LEVEL ${PROJECT_IS_TOP_LEVEL})

# --- 라이브러리 형태 -------------------------------------------------------------
option(ARCHIVORYTA_BUILD_SHARED "Build Archivoryta as a shared library" OFF)
set(BUILD_SHARED_LIBS ${ARCHIVORYTA_BUILD_SHARED})

option(ARCHIVORYTA_BUILD_TESTS "Build Archivoryta tests" ${ARCHIVORYTA_IS_TOP_LEVEL})
option(ARCHIVORYTA_BUILD_EXAMPLES "Build Archivoryta examples" ${ARCHIVORYTA_IS_TOP_LEVEL})
option(ARCHIVORYTA_BUILD_BENCHMARKS "Build Archivoryta benchmarks" ${ARCHIVORYTA_IS_TOP_LEVEL})
option(ARCHIVORYTA_BUILD_CLI "Build the archivoryta CLI" ${ARCHIVORYTA_IS_TOP_LEVEL})
option(ARCHIVORYTA_INSTALL "Generate install rules" ON)
option(ARCHIVORYTA_WARNINGS_AS_ERRORS "Treat warnings as errors (Archivoryta sources only)" OFF)
option(ARCHIVORYTA_ENABLE_SANITIZERS "ASan (+UBSan on GCC/Clang)" OFF)
option(ARCHIVORYTA_ENABLE_C_API "C ABI (archivoryta/c_api/archivoryta.h)" ON)
option(ARCHIVORYTA_ENABLE_PACKAGE "PackageManifest (needs Serivexa::Json)" ON)
option(ARCHIVORYTA_ENABLE_LIBFUZZER "Build libFuzzer targets (Clang -fsanitize=fuzzer)" OFF)

set(ARCHIVORYTA_DEPENDENCY_MODE "PACKAGE" CACHE STRING "How to obtain dependency SDKs (PACKAGE | SYSTEM | SOURCE)")
set_property(CACHE ARCHIVORYTA_DEPENDENCY_MODE PROPERTY STRINGS PACKAGE SYSTEM SOURCE)
set(ARCHIVORYTA_SDK_ROOT "${PROJECT_SOURCE_DIR}/.." CACHE PATH "Folder holding the dependency SDK checkouts (SOURCE mode)")

if(ARCHIVORYTA_BUILD_CLI AND NOT ARCHIVORYTA_ENABLE_PACKAGE)
    message(FATAL_ERROR "Archivoryta: the CLI needs ARCHIVORYTA_ENABLE_PACKAGE=ON (Serivexa JSON output)")
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(cmake/ArchivorytaCompilerSettings.cmake)
include(cmake/ArchivorytaDependency.cmake)

# --- 의존 SDK ----------------------------------------------------------------
set(ARCHIVORYTA_LOCKFILE "${PROJECT_SOURCE_DIR}/archivoryta.lock.json")
archivoryta_sdk_dependency(NAME Axiontela MODE ${ARCHIVORYTA_DEPENDENCY_MODE} LOCKFILE "${ARCHIVORYTA_LOCKFILE}"
    SOURCE_DIR "${ARCHIVORYTA_SDK_ROOT}/Axiontela")
archivoryta_sdk_dependency(NAME Compressoryta MODE ${ARCHIVORYTA_DEPENDENCY_MODE} LOCKFILE "${ARCHIVORYTA_LOCKFILE}"
    SOURCE_DIR "${ARCHIVORYTA_SDK_ROOT}/Compressoryta")
if(ARCHIVORYTA_ENABLE_PACKAGE)
    archivoryta_sdk_dependency(NAME Serivexa MODE ${ARCHIVORYTA_DEPENDENCY_MODE} LOCKFILE "${ARCHIVORYTA_LOCKFILE}"
        SOURCE_DIR "${ARCHIVORYTA_SDK_ROOT}/Serivexa")
endif()

# --- 버전 헤더 ---------------------------------------------------------------
set(ARCHIVORYTA_GENERATED_INCLUDE_DIR "${PROJECT_BINARY_DIR}/generated/include")
if(NOT DEFINED ARCHIVORYTA_GIT_COMMIT)
    find_package(Git QUIET)
    set(ARCHIVORYTA_GIT_COMMIT "unknown")
    if(GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
        execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse HEAD WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
            OUTPUT_VARIABLE ARCHIVORYTA_GIT_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(NOT ARCHIVORYTA_GIT_COMMIT)
            set(ARCHIVORYTA_GIT_COMMIT "unknown")
        endif()
    endif()
endif()
set(ARCHIVORYTA_C_ABI_VERSION 1)
if(ARCHIVORYTA_ENABLE_PACKAGE)
    set(ARCHIVORYTA_HAS_PACKAGE_VALUE 1)
else()
    set(ARCHIVORYTA_HAS_PACKAGE_VALUE 0)
endif()
configure_file(cmake/Version.hpp.in "${ARCHIVORYTA_GENERATED_INCLUDE_DIR}/archivoryta/core/Version.hpp" @ONLY)

# --- 라이브러리 ---------------------------------------------------------------
add_library(Archivoryta
    src/core/Error.cpp
    src/core/Version.cpp
    src/core/SystemError.cpp
    src/stream/MemoryStream.cpp
    src/stream/FileStream.cpp
    src/stream/StreamUtil.cpp
    src/path/ArchivePath.cpp
    src/integrity/Integrity.cpp
    src/compression/CompressionAdapter.cpp
    src/format/FormatRegistry.cpp
    src/format/zip/ZipReader.cpp
    src/format/zip/ZipWriter.cpp
    src/format/tar/TarHeader.cpp
    src/format/tar/TarReader.cpp
    src/format/tar/TarWriter.cpp
    src/security/SafeFileSystem.cpp
    src/archive/ArchiveReader.cpp
    src/archive/ArchiveStreamReader.cpp
    src/archive/ArchiveWriter.cpp
    src/archive/ArchiveEditor.cpp
    src/archive/Extract.cpp
    src/vfs/ArchiveFileSystem.cpp)
add_library(Archivoryta::Archivoryta ALIAS Archivoryta)
if(WIN32)
    target_sources(Archivoryta PRIVATE src/security/windows/SafeFileSystemWindows.cpp)
else()
    target_sources(Archivoryta PRIVATE src/security/posix/SafeFileSystemPosix.cpp)
endif()
if(ARCHIVORYTA_ENABLE_PACKAGE)
    target_sources(Archivoryta PRIVATE src/package/PackageManifest.cpp)
endif()
if(ARCHIVORYTA_ENABLE_C_API)
    target_sources(Archivoryta PRIVATE src/c_api/CApi.cpp)
endif()

set_target_properties(Archivoryta PROPERTIES
    EXPORT_NAME Archivoryta
    OUTPUT_NAME Archivoryta
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(BUILD_SHARED_LIBS)
    target_compile_definitions(Archivoryta PUBLIC ARCHIVORYTA_SHARED PRIVATE ARCHIVORYTA_BUILDING)
    if(MSVC)
        # 소비자도 공개 헤더에서 C4251/C4275 를 보지 않도록 (같은 툴셋 · CRT 전제 — docs/MemoryOwnership.md)
        target_compile_options(Archivoryta INTERFACE $<$<COMPILE_LANGUAGE:CXX>:/wd4251 /wd4275>)
    endif()
endif()
if(MSVC)
    set_target_properties(Archivoryta PROPERTIES
        COMPILE_PDB_NAME Archivoryta
        COMPILE_PDB_NAME_DEBUG Archivorytad
        COMPILE_PDB_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/pdb/$<CONFIG>")
endif()
target_include_directories(Archivoryta PUBLIC
    "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
    "$<BUILD_INTERFACE:${ARCHIVORYTA_GENERATED_INCLUDE_DIR}>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_include_directories(Archivoryta PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_compile_features(Archivoryta PUBLIC cxx_std_23)
target_compile_options(Archivoryta PUBLIC
    "$<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/utf-8>"
    "$<$<COMPILE_LANG_AND_ID:C,MSVC>:/utf-8>")
# 공개 헤더는 axiontela/base/Error.hpp 를 포함한다 (toAxiontelaError) — Base 는 PUBLIC.
# Compressoryta · Serivexa 타입은 공개 헤더에 나오지 않는다 — PRIVATE (정적 빌드는 설치된 Config 가 다시 찾는다).
target_link_libraries(Archivoryta
    PUBLIC Axiontela::Base
    PRIVATE Axiontela::Text Axiontela::Utility Axiontela::IO Compressoryta::Compressoryta
            $<BUILD_INTERFACE:archivoryta_warnings>)
if(ARCHIVORYTA_ENABLE_PACKAGE)
    target_link_libraries(Archivoryta PRIVATE Serivexa::Json)
endif()

if(ARCHIVORYTA_BUILD_CLI)
    add_subdirectory(src/cli)
endif()
if(ARCHIVORYTA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
if(ARCHIVORYTA_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()
if(ARCHIVORYTA_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()
if(ARCHIVORYTA_INSTALL)
    include(cmake/ArchivorytaInstall.cmake)
endif()
