# Archivoryta 테스트 (ctest). docs/Build.md
#   archivoryta_tests   doctest — unit · integration · security
#   c_api_test          순수 C11 — C ABI
#   cli_test            CLI 명령 · 종료 코드 · JSON · 보안 정책 (cmake -P 스크립트)
#   fuzz_smoke          ZIP · TAR 파서 결정론적 변형 입력
#   interop             Python zipfile/tarfile · 시스템 tar 양방향 (Python 3 가 있을 때)

add_library(archivoryta_doctest INTERFACE)
target_include_directories(archivoryta_doctest SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
# doctest.h 는 third_party/doctest/doctest.h

set(_test_sources
    test_main.cpp
    unit/test_path.cpp
    unit/test_format.cpp
    unit/test_integrity.cpp
    unit/test_zip.cpp
    unit/test_tar.cpp
    integration/test_roundtrip.cpp
    integration/test_vfs_package.cpp
    integration/test_v0_2.cpp
    security/test_security.cpp)
if(NOT BUILD_SHARED_LIBS)
    # 내부 구성 요소 (TAR 헤더 · 압축 어댑터) — 내부 심볼은 정적 라이브러리에서만 보인다
    list(APPEND _test_sources unit/test_internal.cpp)
endif()

add_executable(archivoryta_tests ${_test_sources})
target_include_directories(archivoryta_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(archivoryta_tests PRIVATE Archivoryta::Archivoryta archivoryta_doctest archivoryta_warnings)
if(NOT BUILD_SHARED_LIBS)
    # 내부 헤더가 Compressoryta 를 포함하지 않지만 링크 순서를 위해
    target_link_libraries(archivoryta_tests PRIVATE Compressoryta::Compressoryta)
endif()
if(MSVC)
    target_compile_options(archivoryta_tests PRIVATE /bigobj)
endif()
add_test(NAME archivoryta_tests COMMAND archivoryta_tests --no-intro --duration=false)
set_tests_properties(archivoryta_tests PROPERTIES TIMEOUT 900)

# --- C ABI (C11) ---------------------------------------------------------------------
if(ARCHIVORYTA_ENABLE_C_API)
    add_executable(c_api_test c_api/test_c_api.c)
    set_target_properties(c_api_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
        LINKER_LANGUAGE CXX)
    target_link_libraries(c_api_test PRIVATE Archivoryta::Archivoryta)
    if(MSVC)
        target_compile_options(c_api_test PRIVATE /W4 /WX)
        target_compile_definitions(c_api_test PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(c_api_test PRIVATE -Wall -Wextra -Werror -pedantic)
    endif()
    set(_c_api_work "${CMAKE_CURRENT_BINARY_DIR}/c_api_work")
    add_test(NAME c_api_prepare COMMAND "${CMAKE_COMMAND}" -DDIR=${_c_api_work} -P "${CMAKE_CURRENT_SOURCE_DIR}/prepare_dir.cmake")
    add_test(NAME c_api COMMAND c_api_test "${_c_api_work}")
    set_tests_properties(c_api_prepare PROPERTIES FIXTURES_SETUP c_api_dir)
    set_tests_properties(c_api PROPERTIES FIXTURES_REQUIRED c_api_dir)
endif()

# --- CLI ------------------------------------------------------------------------------
if(ARCHIVORYTA_BUILD_CLI)
    add_executable(cli_fixtures cli/cli_fixtures.cpp)
    target_include_directories(cli_fixtures PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(cli_fixtures PRIVATE Archivoryta::Archivoryta)
    add_test(NAME cli_test COMMAND "${CMAKE_COMMAND}" -DCLI=$<TARGET_FILE:archivoryta_cli>
        -DFIXTURES=$<TARGET_FILE:cli_fixtures> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli_work
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/cli_test.cmake")

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_FOUND)
        add_test(NAME interop COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/interop/interop.py"
            $<TARGET_FILE:archivoryta_cli> "${CMAKE_CURRENT_BINARY_DIR}/interop_work")
        add_test(NAME interop_prepare COMMAND "${CMAKE_COMMAND}" -DDIR=${CMAKE_CURRENT_BINARY_DIR}/interop_work
            -P "${CMAKE_CURRENT_SOURCE_DIR}/prepare_dir.cmake")
        set_tests_properties(interop_prepare PROPERTIES FIXTURES_SETUP interop_dir)
        set_tests_properties(interop PROPERTIES FIXTURES_REQUIRED interop_dir TIMEOUT 300)
    else()
        message(STATUS "Archivoryta: Python 3 not found — interop test disabled")
    endif()
endif()

# --- Fuzz -----------------------------------------------------------------------------
add_executable(fuzz_smoke fuzz/fuzz_smoke.cpp fuzz/fuzz_targets.cpp)
target_include_directories(fuzz_smoke PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(fuzz_smoke PRIVATE Archivoryta::Archivoryta archivoryta_warnings)
add_test(NAME fuzz_smoke COMMAND fuzz_smoke 3000)
set_tests_properties(fuzz_smoke PROPERTIES TIMEOUT 900)

if(ARCHIVORYTA_ENABLE_LIBFUZZER)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "ARCHIVORYTA_ENABLE_LIBFUZZER needs Clang")
    endif()
    foreach(target zip tar)
        string(TOUPPER ${target} upper)
        add_executable(fuzz_${target} fuzz/libfuzzer_main.cpp fuzz/fuzz_targets.cpp)
        target_compile_definitions(fuzz_${target} PRIVATE FUZZ_TARGET_${upper})
        target_compile_options(fuzz_${target} PRIVATE -fsanitize=fuzzer,address,undefined)
        target_link_options(fuzz_${target} PRIVATE -fsanitize=fuzzer,address,undefined)
        target_link_libraries(fuzz_${target} PRIVATE Archivoryta::Archivoryta)
    endforeach()
endif()
