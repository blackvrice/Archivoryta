# Versioning

| 항목 | 0.1.0 |
|---|---|
| 라이브러리 버전 | SemVer `0.1.0` — `VERSION` 파일, `versionInfo()`, `ARCHIVORYTA_VERSION_*` 매크로 (`core/Version.hpp`, 생성) |
| C++ ABI 네임스페이스 | `archivoryta::inline abi_v0_1` + MSVC `#pragma detect_mismatch("archivoryta_abi", "0.1")` |
| CMake 호환 | `ArchivorytaConfigVersion.cmake` — `SameMinorVersion` (0.1.x 끼리) |
| C ABI | `ARCT_C_ABI_VERSION` = 1, `arct_abi_version()` |
| 패키지 매니페스트 | `format` = 1 |
| 아카이브 형식 | 표준 (ZIP APPNOTE 6.3 계열 · POSIX ustar/pax) — 독자 형식 없음 |

## 정책 (0.x)

- 0.x 에서는 **MINOR 가 바뀌면 C++ API · ABI 가 바뀔 수 있다** (네임스페이스 `abi_v0_2` — 섞어 링크하면 링크 오류).
  PATCH 는 API · ABI 호환 (버그 수정).
- C ABI 는 0.x 동안에도 하위 호환을 목표로 한다: 함수 · 상수는 지우지 않고, 구조체는 끝에만 필드를 더한다
  ([C_API](C_API.md) 구조체 버전 관리). 깨야 하면 `ARCT_C_ABI_VERSION` 을 올린다. 안정 선언은 0.8.0 후보 · 1.0.0.
- 매니페스트 `format` 은 의미가 바뀔 때만 올린다 (모르는 키 추가는 format 을 올리지 않는다 — 읽는 쪽이 무시).
- 의존 SDK 버전은 잠금 파일로 정확히 고정한다. 의존 SDK 를 올리면 최소 PATCH, ABI 에 드러나면 MINOR.
- 1.0.0 부터: SemVer 그대로 (MAJOR = 깨는 변경), 장기 호환성 정책 문서화.

## 문서의 상태 표기

Implemented · Verified · Partial · Planned · Unverified — 릴리스마다 테스트 결과에 맞춰 갱신한다 (CHANGELOG).
