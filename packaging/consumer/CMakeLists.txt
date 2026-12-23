# 외부 소비자 프로젝트 — Archivoryta 소스 없이 설치된 바이너리 패키지만으로 빌드 · 실행한다.
#   cmake -S packaging/consumer -B <build> -DCMAKE_PREFIX_PATH="<Archivoryta 패키지>;<Axiontela>;<Compressoryta>;<Serivexa>"
# (tools/test_consumer.cmake 가 자동으로 한다)
cmake_minimum_required(VERSION 3.28)
project(ArchivorytaConsumer LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8> /W4 /WX)
endif()

find_package(Archivoryta 0.1 CONFIG REQUIRED)
message(STATUS "Archivoryta ${Archivoryta_VERSION} (shared=${Archivoryta_SHARED}, C API=${Archivoryta_HAS_C_API}, "
               "package=${Archivoryta_HAS_PACKAGE})")

enable_testing()
add_executable(consumer_cpp consumer.cpp)
target_link_libraries(consumer_cpp PRIVATE Archivoryta::Archivoryta)
add_test(NAME consumer_cpp COMMAND consumer_cpp "${CMAKE_CURRENT_BINARY_DIR}/work-cpp")

if(Archivoryta_HAS_C_API)
    add_executable(consumer_c consumer.c)
    set_target_properties(consumer_c PROPERTIES C_STANDARD 11 LINKER_LANGUAGE CXX)
    target_link_libraries(consumer_c PRIVATE Archivoryta::Archivoryta)
    add_test(NAME consumer_c COMMAND consumer_c "${CMAKE_CURRENT_BINARY_DIR}/work-c")
endif()

# 공유 라이브러리 패키지: 실행 파일 옆에 DLL 이 없으면 PATH 로 찾게 한다
if(WIN32 AND Archivoryta_SHARED)
    get_target_property(_dll Archivoryta::Archivoryta IMPORTED_LOCATION_RELEASE)
    get_filename_component(_bin "${_dll}" DIRECTORY)
    set_tests_properties(consumer_cpp PROPERTIES ENVIRONMENT "PATH=${_bin}\;$ENV{PATH}")
    if(TARGET consumer_c)
        set_tests_properties(consumer_c PROPERTIES ENVIRONMENT "PATH=${_bin}\;$ENV{PATH}")
    endif()
endif()
