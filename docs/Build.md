# Build

## 요구 사항

| 도구 | 최소 | 비고 |
|---|---|---|
| CMake | 3.28 | 프리셋 v6 |
| Ninja | 1.11 | `Ninja Multi-Config` (Windows) · `Ninja` (Linux) |
| MSVC | 19.40 (VS 2022 17.10) | 검증: 19.44.35207 |
| GCC | 14 | 검증: 14.2.0 (Ubuntu 24.04) |
| Clang | 19 | 검증: 19 (Ubuntu 24.04, libstdc++ 14). **Clang 18 + libstdc++ 14 는 빌드되지 않는다** (`std::expected` 사용 불가 — Clang 18 의 `__cpp_concepts` 값) |
| Python 3 | 선택 | interop 테스트 (Windows: `py` 런처) |

## Windows (MSVC)

`build.cmd` 가 VS 개발 환경 (vcvars64) 을 잡고 인자를 cmake 에 넘긴다. `build.cmd ctest ...` · `build.cmd run ...` 도 된다.
(vcvars64 내부 스크립트가 PATH 의 `vswhere.exe` 를 찾다가 "'vswhere.exe' is not recognized" 를 출력할 수 있다 — 무해하다.)

```powershell
.\build.cmd --preset windows-msvc
.\build.cmd --build --preset windows-msvc-debug
.\build.cmd --build --preset windows-msvc-release
.\build.cmd ctest --preset windows-msvc-debug
```

| 구성 프리셋 | 내용 |
|---|---|
| `windows-msvc` | 정적 라이브러리 · CLI · 테스트 · 예제 · 벤치마크 (Debug/Release) |
| `windows-msvc-shared` | `Archivoryta.dll` (`ARCHIVORYTA_BUILD_SHARED=ON`) |
| `windows-msvc-asan` | `/fsanitize=address` (MSVC 에는 UBSan 없음) |
| `windows-msvc-minimal` | Package · C API · CLI 없이 (Serivexa 불필요) |

## Linux

```sh
cmake --preset linux-gcc            # 또는 linux-clang, linux-clang-asan (ASan + UBSan)
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug
```

잠금 파일에 Linux 용 의존 패키지가 없는 SDK 가 있다 (0.1.0 시점: Axiontela · Serivexa 는 Windows 패키지만). 그때는 형제 폴더의
체크아웃을 쓴다:

```sh
cmake -S Archivoryta -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DARCHIVORYTA_DEPENDENCY_MODE=SOURCE -DSERIVEXA_AXIONTELA_MODE=SOURCE   # ../Axiontela ../Compressoryta ../Serivexa
```

## CMake 옵션

| 옵션 | 기본 | 설명 |
|---|---|---|
| `ARCHIVORYTA_BUILD_SHARED` | OFF | 공유 라이브러리 |
| `ARCHIVORYTA_BUILD_TESTS` · `_EXAMPLES` · `_BENCHMARKS` · `_CLI` | 최상위 프로젝트면 ON | |
| `ARCHIVORYTA_INSTALL` | ON | 설치 규칙 · 패키지 설정 |
| `ARCHIVORYTA_WARNINGS_AS_ERRORS` | OFF (프리셋은 ON) | Archivoryta 소스에만 |
| `ARCHIVORYTA_ENABLE_SANITIZERS` | OFF | MSVC: ASan, GCC/Clang: ASan + UBSan |
| `ARCHIVORYTA_ENABLE_C_API` | ON | `arct_*` |
| `ARCHIVORYTA_ENABLE_PACKAGE` | ON | PackageManifest · CLI (Serivexa 필요) |
| `ARCHIVORYTA_ENABLE_LIBFUZZER` | OFF | Clang `-fsanitize=fuzzer` 퍼저 실행 파일 |
| `ARCHIVORYTA_DEPENDENCY_MODE` | PACKAGE | PACKAGE (잠금 파일) · SYSTEM (`find_package`) · SOURCE (형제 체크아웃) |
| `ARCHIVORYTA_SDK_ROOT` | `..` | SOURCE 모드의 체크아웃 폴더 |
| `ARCHIVORYTA_MSVC_STATIC_RUNTIME` | OFF | /MT — 의존 패키지도 /MT 여야 한다 (0.1.0 의존 패키지는 /MD) |

## 테스트

| ctest 이름 | 내용 |
|---|---|
| `archivoryta_tests` | doctest 단위 · 통합 · 보안 (68 케이스) |
| `c_api` | 순수 C11 프로그램으로 C ABI 전체 |
| `cli_test` | CLI 명령 · 종료 코드 · 악성 아카이브 (cli_fixtures) |
| `interop` | Python zipfile/tarfile · 시스템 tar (bsdtar/GNU tar) 와 양방향 (Python 없으면 등록되지 않음) |
| `fuzz_smoke` | ZIP · TAR · 감지 · 순차 파서에 결정론적 변이 3000 회 × 대상 |

정적 빌드에서만 `test_internal.cpp` (내부 헤더 · TAR 헤더 · 압축 어댑터) 가 포함된다.

## 패키지

```powershell
.\build.cmd --build --preset windows-msvc-debug
.\build.cmd --build --preset windows-msvc-release
.\build.cmd -DPRESET=windows-msvc -P tools/package.cmake
.\build.cmd "-DPACKAGE_DIR=out/packages/Archivoryta-0.1.0-windows-x64-msvc" -P tools/test_consumer.cmake   # PowerShell 은 따옴표 없이 쓰면 "." 에서 인자를 나눈다
```

[Installation](Installation.md) 참고.
