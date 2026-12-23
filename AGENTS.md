# AGENTS.md — Archivoryta 작업 지침 (사람 · 자동화 에이전트 공통)

## 빌드 · 테스트
- Windows: PowerShell 에서 `.\build.cmd <cmake 인자>` (VS 개발 환경을 잡는다. Git Bash 에는 cmake 가 PATH 에 없다).
  - `.\build.cmd --preset windows-msvc` → `.\build.cmd --build --preset windows-msvc-debug` →
    `.\build.cmd ctest --preset windows-msvc-debug`
  - 변형: `windows-msvc-shared` · `windows-msvc-asan` · `windows-msvc-minimal` (Package · C API · CLI 없음)
- Linux: `linux-gcc` · `linux-clang` · `linux-clang-asan` 프리셋. 의존 SDK Linux 패키지가 잠금 파일에 없으면
  `-DARCHIVORYTA_DEPENDENCY_MODE=SOURCE -DSERIVEXA_AXIONTELA_MODE=SOURCE` (형제 폴더 체크아웃).
  Clang 은 **19 이상** (Clang 18 + libstdc++ 14 는 `std::expected` 를 쓸 수 없다).
- Python 이 필요한 interop 테스트는 Windows 에서 `py` 런처를 쓴다 (`python` 은 스토어 스텁일 수 있다).
- 경고는 오류다 (`ARCHIVORYTA_WARNINGS_AS_ERRORS=ON`, MSVC /W4, GCC/Clang -Wall -Wextra -Wpedantic -Wshadow ...).

## 규칙
- 공개 API 는 `include/archivoryta/**`, 모두 `archivoryta::inline abi_v0_1`. 내부 헤더 (`src/**/Internal.hpp`) 는 설치하지 않는다.
- 오류는 `Result<T>` / `Status` (`std::expected<T, Error>`). 라이브러리 밖으로 예외를 던지지 않는다 (C ABI 는 모두 잡는다).
- 구현하지 않은 기능은 `ErrorCode::UnsupportedFeature` / `UnsupportedFormat` 로 거부한다. 가짜 성공 금지. 빈 공개 헤더 금지.
- 외부 아카이브는 신뢰하지 않는다: 헤더의 크기 · 개수로 할당하지 말 것, 모든 오프셋 · 길이는 넘침 검사 (`addOverflows`),
  추출은 `SafeRoot` (핸들 기준 · 링크 따라가지 않음) 로만.
- 압축 알고리즘을 직접 구현하지 않는다 (Compressoryta). 암호화를 직접 구현하지 않는다 (향후 Cryptoryta). CRC 는 인증이 아니다.
- Axiontela 가 제공하는 것 (SHA-256 · SemVer · UTF-8 · 파일 IO 도우미) 을 다시 만들지 않는다.
- 코드 주석은 한국어, 오류 메시지 (`Error::message`) 는 영어.
- 문서의 상태 표기 (Implemented · Verified · Partial · Planned · Unverified) 는 실제 테스트 결과와 맞춘다.
  실측하지 않은 수치를 쓰지 않는다. 외부 도구와 양방향 확인 전에는 "호환" 이라고 쓰지 않는다.

## 테스트를 더할 때
- 단위 · 통합 · 보안: `tests/{unit,integration,security}/*.cpp` (doctest). 원시 ZIP · TAR 바이트는 `tests/support/TestSupport.hpp` 의
  `buildZip` · `buildTar` 로 만든다 (악성 입력 재현).
- 성공을 기대하지 않는 결과의 코드는 `codeOf(result)` 로 비교한다 (`.error()` 를 성공 값에 부르면 UB · MSVC 단언).
- C ABI: `tests/c_api/test_c_api.c` (C11). CLI: `tests/cli/cli_test.cmake` + `cli_fixtures`. 외부 도구: `tests/interop/interop.py`.
- 파서 퍼징: `tests/fuzz/fuzz_targets.cpp` (결정론적 `fuzz_smoke` 는 항상, libFuzzer 는 Clang `ARCHIVORYTA_ENABLE_LIBFUZZER=ON`).

## 배포
`tools/package.cmake` (Debug + Release → zip/tar.gz + manifest.json + checksums) → `tools/test_consumer.cmake`
(패키지만으로 `packaging/consumer` · 예제 · CLI 빌드 · 실행). 둘 다 통과해야 패키지를 배포한다.
