# Security

외부에서 받은 아카이브는 **신뢰하지 않는 입력**이다. 기본값이 안전한 쪽이다 (끄려면 명시해야 한다).
상태: **Implemented** (항목별 테스트는 아래 표), 동시 변경 방어는 플랫폼별.

## 위협 ↔ 방어 ↔ 테스트

| 위협 | 방어 | 테스트 (`tests/security`, `tests/unit`, `cli_test`, fuzz) |
|---|---|---|
| Zip Slip · 경로 이탈 (`../`, `a/../../x`) | 열 때 모든 엔트리 경로를 `ArchivePath::normalize` — `..` 구성 요소는 `UnsafePath` | "Zip Slip — '..' · 절대 경로 · 드라이브 경로" · CLI slip.zip |
| 절대 경로 (`/etc/x`, `C:\x`, `\\server\x`, `C:x`) | 정규화에서 거부 | 같음 |
| 이름 오류를 무시하고 열기 (`tolerateUnsafeNames`) | 목록에는 남지만 path 가 비고, 읽기 · 추출 · VFS 가 거부 | "tolerateUnsafeNames 로 열어도 …" |
| 심볼릭 링크 엔트리로 이탈 | 링크 추출 기본 거부 (`LinkPolicy::Reject`), `Skip` 도 링크를 만들지 않는다. 링크 만들기는 0.1.0 에 없다 | "링크 엔트리 — 기본 거부 …" · CLI link.tar |
| 하드 링크 엔트리 | 같음 | 같음 |
| 대상 폴더 안의 기존 링크 · 정션 (미리 심어 둔 것) | SafeRoot: 구성 요소마다 링크 · 재분석 지점이면 `UnsafePath` (Windows: 심볼릭 링크, 권한이 없으면 정션으로 실측) | "대상 폴더 안의 기존 심볼릭 링크 · 정션 …" |
| 검사 후 바꿔치기 (TOCTOU) | POSIX: `openat(O_NOFOLLOW | O_DIRECTORY)` 체인, 디렉터리 fd 기준 생성 · `renameat`. Windows: 디렉터리 핸들을 공유 삭제 없이 쥐고 있어 이름 변경 · 삭제 불가, 파일은 `CREATE_NEW + FILE_FLAG_OPEN_REPARSE_POINT` 후 최종 경로 재확인 | 경쟁 상태 자체의 자동화 테스트는 없다 (구조로 방어) |
| Zip bomb (높은 압축률) | 엔트리별 `maxCompressionRatio` (기본 1000, 원본 1 MiB 초과 엔트리), `maxEntrySize`, `maxTotalSize` — **실제 해제한 바이트**로 검사 | "Zip bomb — 압축률 · 엔트리 크기 · 전체 크기" |
| 헤더가 크기를 속임 | 선언 크기를 넘는 순간 `CorruptedArchive` (헤더를 믿지 않는다) | "헤더가 크기를 속이면 …" |
| 겹치는 엔트리 (42.zip 류 overlapping) | 엔트리 데이터 범위 겹침 검사 | "손상된 오프셋 · 크기 — … 겹침" |
| Decompression bomb (TAR.GZ 외곽) | 외곽 해제에도 전체 크기 · 압축률 가드 | "Decompression bomb — TAR.GZ 외곽" |
| 정수 넘침 | 모든 오프셋 + 길이에 `addOverflows`, 64 비트 크기 | "64 비트 넘침" · fuzz |
| 버퍼 넘침 | 헤더 길이 검사 후에만 접근, ASan · UBSan · libFuzzer | fuzz · ASan 프리셋 |
| 손상된 헤더 · 잘린 파일 | `CorruptedArchive` · `TruncatedArchive` · `ChecksumMismatch` (TAR 헤더) | "잘린 아카이브 — 모든 길이에서 크래시 없이" |
| 잘못된 크기 · 오프셋 | 아카이브 범위 · 중앙 디렉터리 범위 검사 | "범위 밖" |
| 중복 파일명 | `DuplicatePolicy::Reject` (기본) — `KeepLast` 선택 가능 | "중복 파일명 …" · CLI dup.zip |
| 파일/디렉터리 충돌 (`a` 파일 + `a/b`) | 열기 · 쓰기에서 `DuplicateEntry` | 같음 |
| 대소문자 충돌 (`A.txt`/`a.txt`) | 추출 전 검사 (`rejectCaseCollisions`, 기본 true) — Windows · macOS 덮어쓰기 공격 | 같음 |
| 파일명 인코딩 오류 | 잘못된 UTF-8 은 `EncodingError` (UTF-8 플래그 없는 ZIP 이름은 CP437 → UTF-8) | "잘못된 UTF-8 엔트리" |
| Windows 예약 이름 (`CON`, `aux.txt`, `COM1`), 금지 문자, 끝 `.`/공백, ADS (`a:b`) | `PathPolicy::portableNames` (기본 true) 로 모든 플랫폼에서 거부 | "Windows 예약 이름 · 이식할 수 없는 이름" |
| 경로 길이 · 깊이 | `maxPathLength` 4096 · `maxPathDepth` 128 | "길이 · 깊이 제한" |
| 과도한 엔트리 수 | `maxEntryCount` (헤더의 개수를 믿고 할당하지 않는다 — ZIP64 개수 포함) | "과도한 엔트리 수 …" · ZIP64 테스트 |
| 메타데이터 폭탄 (거대한 중앙 디렉터리 · 주석 · pax) | `maxMetadataSize` (개별 · 합계) | 같음 |
| 메모리 고갈 | `maxMemoryUsage` (readEntry · 메모리 아카이브 · 색인) | 같음 |
| 중첩 아카이브 | 자동으로 열지 않는다. `openNested` 만, `maxNestingDepth` (기본 4) | "중첩 아카이브 — openNested 와 깊이 제한" |
| 기존 파일 덮어쓰기 | `OverwritePolicy::Reject` (기본) · Skip · Replace (원자적) · Rename | "덮어쓰기 정책" |
| CRC 불일치 데이터가 남음 | 임시 파일로 쓰고 CRC 확인 후 커밋, 실패 시 삭제 | "CRC 불일치 엔트리는 대상 경로에 남지 않는다" |
| setuid · setgid · sticky | 권한 복원 시 항상 제거 (복원 자체도 기본 꺼짐) | 단위 |
| 장치 · FIFO · 알 수 없는 TAR 형식 | 추출하지 않는다 (`Other` → 건너뜀) | 단위 |

## ArchiveLimits (기본값)

| 제한 | 기본 | 적용 |
|---|---|---|
| `maxEntryCount` | 1,000,000 | 열기 |
| `maxEntrySize` | 16 GiB | 읽기 스트림 (실제 바이트) |
| `maxTotalSize` | 64 GiB | 추출 · 검증 · 순차 읽기 합계 |
| `maxCompressionRatio` | 1000 (0 = 끔) | 원본 1 MiB 초과 엔트리, 외곽 압축 |
| `maxPathLength` · `maxPathDepth` | 4096 B · 128 | 열기 · 쓰기 |
| `maxMetadataSize` | 64 MiB | 열기 (ZIP CD · 주석 · extra, TAR pax/GNU) |
| `maxNestingDepth` | 4 | `openNested` |
| `maxMemoryUsage` | 1 GiB | readEntry · 메모리 아카이브 · 색인 |

`ArchiveLimits::unlimited()` 는 신뢰하는 데이터에만. CLI: `--max-size` · `--max-entries`.

## 정규화 규칙 (`ArchivePath::normalize`)

`\\` → `/` (기본), 앞 `./` · 중복 `/` · 끝 `/` 제거, `.` 구성 요소 제거. 거부: 빈 결과 (루트 자신 — 단 TAR 의 `./`
루트 엔트리는 건너뜀), `..`, 절대 경로 · 드라이브 · UNC, NUL · 제어 문자, 잘못된 UTF-8, (portableNames) `<>:"|?*`,
예약 이름 (확장자와 무관, `COM¹` 등 포함), 끝 `.`/공백, 제한 초과.

## 암호 · 무결성

암호 알고리즘을 직접 구현하지 않는다. 암호화 ZIP 엔트리는 `UnsupportedFeature`. CRC32 · TAR 체크섬 · 패키지 SHA-256 목록은
**우발적 손상 검출**이며 인증이 아니다 — [Integrity](Integrity.md). 서명 · 암호화는 0.6.0 Cryptoryta 연동 [Planned].

## 퍼징 · 새니타이저 (실측)

- `fuzz_smoke` (모든 빌드의 ctest): ZIP · TAR · 감지 · 순차 파서에 결정론적 변이 — Windows MSVC (Debug · Release · ASan) · Linux (GCC · Clang · Clang ASan+UBSan) 통과.
- libFuzzer (`ARCHIVORYTA_ENABLE_LIBFUZZER`, Clang 19 + ASan + UBSan): `fuzz_zip` · `fuzz_tar` — 실행 결과는 [PlatformSupport](PlatformSupport.md).
- 발견해 고친 것: TAR 헤더 쓰기에서 빈 `string_view` 를 `memcpy` 에 넘기던 UB (UBSan, Clang 19) → 0 길이 복사 가드.

## 알려진 한계

- 유니코드 대소문자 접기 · NFC/NFD 정규화는 하지 않는다 (ASCII 대소문자만 충돌 검사) — macOS 의 정규화 충돌은 0.2.0.
- TOCTOU 방어는 추출 대상 루트 **아래**에 대한 것이다. 루트 경로 자체는 호출자가 고른 것으로 신뢰한다.
- Windows 8.3 짧은 이름 (`PROGRA~1`) 별칭 충돌은 검사하지 않는다 (`~` 가 든 이름을 거부하지 않는다).
