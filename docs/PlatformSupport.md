# Platform Support

**Verified** = 이 저장소의 테스트를 그 환경에서 실제로 빌드 · 실행해 통과함. **Unverified** = 코드 · 프리셋은 있으나 실행하지 않음.

| 플랫폼 | 컴파일러 | 상태 | 근거 |
|---|---|---|---|
| Windows x64 | MSVC 19.44 (VS 2022 17.14) | **Verified** | 아래 Windows 표 |
| Linux x64 (glibc) | GCC 14.2 | **Verified** | Docker Ubuntu 24.04, WSL2 커널 — 실기 Linux 아님 |
| Linux x64 (glibc) | Clang 19.1 (libstdc++ 14) | **Verified** | 같음, ASan + UBSan 포함 |
| Linux x64 | Clang 18 이하 | **Unsupported** | libstdc++ 14 의 `std::expected` 를 쓸 수 없다 (`__cpp_concepts` 값) |
| Windows ARM64 | MSVC | **Unverified** | 아키텍처 의존 코드 없음, 의존 SDK 패키지 없음 |
| Linux ARM64 | GCC · Clang | **Unverified** | 같음 |
| macOS x64 · ARM64 | AppleClang | **Unverified** | `macos-clang` 프리셋 · POSIX 경로 (`openat` · `O_NOFOLLOW`) 는 Linux 에서 실행. macOS 고유 차이 (APFS 정규화 · `O_NOFOLLOW_ANY`) 는 미검증 |
| Windows · Linux | GitHub Actions | **Unverified** | `.github/workflows/ci.yml` 은 작성했지만 GitHub 에서 실행한 적 없음 (YAML 구문만 확인) |

## Windows x64 — MSVC 19.44, Windows 11 (10.0.26300), Intel i7-14700K

0.1.0 최종 소스로 `build.cmd ctest --preset <preset>` 실행. 7 개 테스트 = archivoryta_tests (doctest 69 케이스 · 74,240 단언) ·
c_api (C11, + 준비 단계) · cli_test · interop (+ 준비 단계) · fuzz_smoke. 최소 빌드는 archivoryta_tests · fuzz_smoke.

| 프리셋 | 결과 | 시간 |
|---|---|---:|
| windows-msvc Debug | 7/7 | 154 s |
| windows-msvc Release | 7/7 | 148 s |
| windows-msvc-shared Debug (DLL) | 7/7 | 186 s |
| windows-msvc-shared Release (DLL) | 7/7 | 184 s |
| windows-msvc-asan Debug (MSVC AddressSanitizer) | 7/7 | 244 s |
| windows-msvc-minimal Debug (Package · C API · CLI 끔) | 2/2 | 19 s |

시간의 대부분은 interop (70,000 엔트리 ZIP64 왕복 포함). 외부 도구: Python 3.14 zipfile · tarfile, bsdtar 3.8.9 — 실패 0,
건너뜀은 [ArchiveFormats](ArchiveFormats.md#외부-도구-호환성-실측) 참고. 보안 테스트의 정션 이탈 사례는 실제로 실행된다 (건너뛰지 않음).

바이너리 패키지 · 외부 소비자 (`tools/package.cmake` → `tools/test_consumer.cmake`, 작업 폴더는 저장소 밖):

| 패키지 | 파일 | 소비자 테스트 |
|---|---:|---|
| `Archivoryta-0.1.0-windows-x64-msvc.zip` (정적) | 62 | C++ · C 소비자 Debug · Release, 패키지 예제 빌드 · 실행, 패키지 CLI 왕복 — 통과 |
| `Archivoryta-0.1.0-windows-x64-msvc-shared.zip` (DLL) | 64 | 같음 — 통과 |

## Linux x64 — Docker `ubuntu:24.04` (WSL2 커널 6.18, 28 코어)

의존 SDK 는 SOURCE 모드 (형제 체크아웃) — Axiontela · Serivexa 의 Linux 바이너리 패키지가 없다.

| 구성 | ctest | 비고 |
|---|---|---|
| GCC 14.2 Debug | 7/7 | Windows 와 같은 7 개 |
| GCC 14.2 Release | 7/7 | |
| Clang 19.1.1 Debug | 7/7 | |
| Clang 19.1.1 Debug + ASan + UBSan | 7/7 | 최종 소스 재실행 |
| Clang 19 + ASan + UBSan + libFuzzer | fuzz_zip · fuzz_tar 300 s (+ 최종 소스 60 s 재확인) | 아래 |

외부 도구 (Linux): GNU tar 1.35 · gzip · zstd · lz4 1.9.4 CLI 와 tar · tar.gz · tar.zst · tar.lz4 양방향 통과. Python 3.12 zipfile ·
tarfile 양방향 통과 (zst · lz4 는 Python 3.12 에 없어 건너뜀).

## libFuzzer (Linux, Clang 19.1.1, ASan + UBSan, `-max_len=65536 -rss_limit_mb=2048`)

시드: CLI 로 만든 작은 zip (deflate · store) 과 tar · tar.gz · tar.zst · tar.lz4.

| 대상 | 시간 | 실행 수 | 초당 | 새 단위 (coverage) | 최대 RSS | 크래시 · 누수 · UB |
|---|---:|---:|---:|---:|---:|---|
| `fuzz_zip` (ZIP · 자동 감지로 열기 · 목록 · 검색 · 모든 엔트리 읽기 · verify · VFS) | 301 s | 1,301,450 | 4,323 | 232 | 398 MB | 없음 |
| `fuzz_tar` (TAR · 자동 감지 (압축 TAR 포함) 로 열기 · 읽기 · verify · VFS · 순차 읽기) | 301 s | 877,486 | 2,915 | 351 | 278 MB | 없음 |

최종 소스 (Store 대체 변경 후) 60 s 재확인: fuzz_zip 247,085 회 · fuzz_tar 172,797 회, 크래시 없음.

5 분은 짧다 — 장시간 · 지속 퍼징 (OSS-Fuzz 류) 은 0.9.0 항목이다.
