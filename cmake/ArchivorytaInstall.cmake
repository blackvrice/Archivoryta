# 설치 규칙 · CMake 패키지 설정 (find_package(Archivoryta CONFIG)).
#
# 배치 (docs/Installation.md):
#   include/archivoryta/...          공개 헤더 (+ 생성된 core/Version.hpp)
#   lib/  (Windows 공유: bin/*.dll)  Archivoryta / Archivorytad
#   lib/cmake/Archivoryta/           ArchivorytaConfig*.cmake · Targets · archivoryta.lock.json
#   bin/archivoryta(.exe)            CLI
#   licenses/ · examples/ · docs/    LICENSE · THIRD_PARTY_NOTICES · 예제 소스 · 문서
#   README.md · CHANGELOG.md · ROADMAP.md · VERSION

set(ARCHIVORYTA_CMAKE_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/Archivoryta")

install(TARGETS Archivoryta EXPORT ArchivorytaTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT sdk
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT sdk
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT sdk
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

install(DIRECTORY "${PROJECT_SOURCE_DIR}/include/archivoryta" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} COMPONENT sdk
    PATTERN "PackageManifest.hpp" EXCLUDE)
if(ARCHIVORYTA_ENABLE_PACKAGE)
    install(FILES "${PROJECT_SOURCE_DIR}/include/archivoryta/package/PackageManifest.hpp"
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/archivoryta/package COMPONENT sdk)
endif()
install(FILES "${ARCHIVORYTA_GENERATED_INCLUDE_DIR}/archivoryta/core/Version.hpp"
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/archivoryta/core COMPONENT sdk)

if(MSVC)
    # 디버깅용 PDB (정적: 컴파일 PDB, 공유: 링크 PDB)
    if(BUILD_SHARED_LIBS)
        install(FILES "$<TARGET_PDB_FILE:Archivoryta>" DESTINATION ${CMAKE_INSTALL_BINDIR} OPTIONAL COMPONENT sdk)
    else()
        install(DIRECTORY "${PROJECT_BINARY_DIR}/pdb/" DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT sdk
            FILES_MATCHING PATTERN "Archivoryta*.pdb")
    endif()
endif()

install(EXPORT ArchivorytaTargets NAMESPACE Archivoryta:: DESTINATION "${ARCHIVORYTA_CMAKE_INSTALL_DIR}"
    COMPONENT sdk)

set(ARCHIVORYTA_CONFIG_SHARED ${BUILD_SHARED_LIBS})
set(ARCHIVORYTA_CONFIG_PACKAGE ${ARCHIVORYTA_ENABLE_PACKAGE})
set(ARCHIVORYTA_CONFIG_C_API ${ARCHIVORYTA_ENABLE_C_API})
set(ARCHIVORYTA_CONFIG_AXIONTELA_VERSION "${ARCHIVORYTA_DEP_Axiontela_VERSION}")
set(ARCHIVORYTA_CONFIG_COMPRESSORYTA_VERSION "${ARCHIVORYTA_DEP_Compressoryta_VERSION}")
set(ARCHIVORYTA_CONFIG_SERIVEXA_VERSION "${ARCHIVORYTA_DEP_Serivexa_VERSION}")
configure_package_config_file("${PROJECT_SOURCE_DIR}/cmake/ArchivorytaConfig.cmake.in"
    "${PROJECT_BINARY_DIR}/ArchivorytaConfig.cmake"
    INSTALL_DESTINATION "${ARCHIVORYTA_CMAKE_INSTALL_DIR}")
# 0.x: MINOR 가 바뀌면 호환되지 않는다
write_basic_package_version_file("${PROJECT_BINARY_DIR}/ArchivorytaConfigVersion.cmake"
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMinorVersion)
install(FILES "${PROJECT_BINARY_DIR}/ArchivorytaConfig.cmake" "${PROJECT_BINARY_DIR}/ArchivorytaConfigVersion.cmake"
    DESTINATION "${ARCHIVORYTA_CMAKE_INSTALL_DIR}" COMPONENT sdk)


# ---- 바이너리 패키지 (tools/package.cmake) 에 들어가는 것 ----------------------------------------------
# licenses/ · examples/ · docs/ · 잠금 파일 (의존 SDK 버전 · SHA-256) — 패키지 루트 기준
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
    DESTINATION licenses COMPONENT package OPTIONAL)
install(FILES "${PROJECT_SOURCE_DIR}/archivoryta.lock.json"
    DESTINATION "${ARCHIVORYTA_CMAKE_INSTALL_DIR}" COMPONENT sdk)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/examples/" DESTINATION examples COMPONENT package)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/docs/" DESTINATION docs COMPONENT package OPTIONAL)
install(FILES "${PROJECT_SOURCE_DIR}/README.md" "${PROJECT_SOURCE_DIR}/CHANGELOG.md" "${PROJECT_SOURCE_DIR}/ROADMAP.md"
    "${PROJECT_SOURCE_DIR}/VERSION" DESTINATION . COMPONENT package OPTIONAL)

# 패키지 스크립트가 읽는 빌드 정보
archivoryta_platform_id(_arct_pkg_platform)
if(BUILD_SHARED_LIBS)
    set(_arct_pkg_type shared)
else()
    set(_arct_pkg_type static)
endif()
file(WRITE "${PROJECT_BINARY_DIR}/CMakeFiles/archivoryta-package-info.txt"
"VERSION=${PROJECT_VERSION}
PLATFORM=${_arct_pkg_platform}
LIBRARY_TYPE=${_arct_pkg_type}
COMPILER_ID=${CMAKE_CXX_COMPILER_ID}
COMPILER_VERSION=${CMAKE_CXX_COMPILER_VERSION}
GIT_COMMIT=${ARCHIVORYTA_GIT_COMMIT}
C_API=${ARCHIVORYTA_ENABLE_C_API}
PACKAGE_FEATURE=${ARCHIVORYTA_ENABLE_PACKAGE}
CLI=${ARCHIVORYTA_BUILD_CLI}
AXIONTELA_VERSION=${ARCHIVORYTA_DEP_Axiontela_VERSION}
COMPRESSORYTA_VERSION=${ARCHIVORYTA_DEP_Compressoryta_VERSION}
SERIVEXA_VERSION=${ARCHIVORYTA_DEP_Serivexa_VERSION}
DEPENDENCY_MODE=${ARCHIVORYTA_DEPENDENCY_MODE}
")
