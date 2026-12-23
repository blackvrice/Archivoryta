# Changelog

형식: [Keep a Changelog](https://keepachangelog.com/) · 버전: [SemVer](docs/Versioning.md).
상태 표기: **Implemented** · **Verified** · **Partial** · **Planned** · **Unverified** — 실제 테스트 결과 기준.

## [0.1.0] — Archive Foundation (미배포: 릴리스 차단 요소는 아래)

### Added

- **Core**: `Result<T>` / `Status` (`std::expected`), `ErrorCode` 21 종, `Error::describe`, 64 비트 크기 · 오프셋, 넘침 검사 도구.
- **ZIP** 읽기 · 쓰기: Store · Deflate (Compressoryta), CRC-32, UTF-8 이름 (bit 11) · CP437 해석, Data Descriptor 읽기 · 쓰기
  (비탐색 출력), 빈 파일 · 디렉터리, SFX 앞 데이터, 주석, ZIP64 (엔트리 수 · 크기 · 오프셋 · EOCD64), 로컬 헤더 ↔ 중앙 디렉터리
  교차 검사, 겹침 검사, 4 MiB 이하 엔트리의 Store 대체 (압축이 커지면).
- **TAR**: USTAR 쓰기, 긴 · 비 ASCII 이름은 pax, pax · GNU longname/longlink 읽기, base-256 크기, 헤더 체크섬 (부호 있음 · 없음),
  권한 · 수정 시각, `./` 루트 엔트리 건너뜀. **TAR.GZ · TAR.ZST · TAR.LZ4** (Compressoryta 스트리밍).
- **형식 감지**: 시그니처 + 구조 (확장자 무시). `ArchiveFormatRegistry`.
- **ArchiveReader**: 파일 · 메모리 (빌림 · 소유) · `RandomAccessInput` 에서 열기, 엔트리 열거 · `find` · `exists` · `list` (디렉터리) ·
  `search` (glob, `**`), `openEntry` (스트림) · `readEntry` · `extractEntry` · `extractAll` (필터 · 진행률 · 취소) · `verify` ·
  `openNested`. 열린 뒤 const 함수 동시 호출 가능.
- **ArchiveStreamReader**: 비탐색 입력의 순차 읽기 (TAR 계열).
- **ArchiveWriter**: 파일 · 버퍼 · 스트림 · `EntryWriteStream` · 디렉터리 재귀 (필터 · 정렬) · 링크 엔트리 (TAR), 압축 방식 · 수준,
  엔트리 메타데이터, 결정론적 모드 (고정 시각 · 권한 · 정렬 순서), 임시 파일 → 원자적 교체, 실패 · abort 시 정리.
- **Security**: `ArchiveLimits` 9 종, 경로 정규화 (`..` · 절대 · 드라이브 · UNC · 제어 문자 · 잘못된 UTF-8 · Windows 예약 이름 ·
  이식 불가 문자), 중복 · 파일/디렉터리 충돌 · 대소문자 충돌 거부, `SafeRoot` 추출 (POSIX `openat` + `O_NOFOLLOW` 체인, Windows
  핸들 + 재분석 지점 거부), 링크 추출 기본 거부, 덮어쓰기 정책 (Reject 기본 · Skip · Replace · Rename), CRC 확인 후 커밋.
- **VFS**: 읽기 전용 `ArchiveFileSystem` (`readFile` · `openFile` · `exists` · `stat` · `enumerate` · 가상 디렉터리).
- **Package**: `PackageManifest` (JSON, `.archivoryta/package.json`), `PackageBuilder`, `readPackageManifest`, `verifyPackage`
  (목록 · 크기 · SHA-256).
- **Integrity**: `crc32` · `Crc32` (Compressoryta), `sha256Hex` (Axiontela).
- **C ABI** (`arct_*`): 불투명 핸들, 고정 폭 정수, `struct_size` 버전 관리 (v1 최소 크기 고정), 스레드별 오류, 예외 차단,
  `arct_buffer_free` · `arct_alloc` / `arct_free`.
- **CLI** `archivoryta`: create · extract · list · info · verify · search · version, `--json`, 종료 코드 0/1/2/3.
- **빌드 · 배포**: CMake 프리셋 (Windows MSVC · shared · ASan · minimal, Linux GCC · Clang · Clang ASan, macOS), 패키지 설정
  (`find_package(Archivoryta CONFIG)`), 잠금 파일 (버전 + SHA-256), `tools/package.cmake` (Debug + Release → zip + manifest.json +
  checksums), `tools/test_consumer.cmake` (패키지만으로 외부 소비자 · 예제 · CLI), GitHub Actions 워크플로 (미실행).
- **테스트**: doctest 단위 · 통합 · 보안, 순수 C11 C ABI 테스트, CLI 테스트, 외부 도구 interop (Python · bsdtar · GNU tar),
  결정론적 `fuzz_smoke`, libFuzzer `fuzz_zip` · `fuzz_tar`, 벤치마크 도구.
- **문서**: README · ROADMAP · AGENTS · THIRD_PARTY_NOTICES · `docs/` 21 편.

### Fixed during 0.1.0 development (테스트 · 외부 도구 · 새니타이저가 찾은 것)

- TAR: bsdtar 가 만든 `./` 루트 엔트리를 `UnsafePath` 로 거부하던 문제 → 루트 엔트리는 건너뜀.
- TAR: 비 ASCII 이름을 USTAR 필드에 쓰면 bsdtar 가 빈 경로로 읽음 · pax 헤더에 기록이 하나도 없을 때 "Invalid empty pax extended
  header" → 비 ASCII 는 pax, 필드별 pax 기록, 빈 pax 헤더를 쓰지 않음.
- TAR: 빈 `string_view` 를 `memcpy` 에 넘기던 UB (Clang 19 UBSan) → 0 길이 복사 가드 (같은 패턴 4 곳).
- ZIP: 디렉터리 엔트리의 로컬 헤더를 검사하지 않아 손상을 놓침 → 모든 엔트리 교차 검사.
- ZIP: `maxMetadataSize` 가 아카이브 주석을 세지 않음 → 중앙 디렉터리 + 주석 합계.
- ZIP: Store 대체가 `addBuffer` 에만 있고 `addFile` · `addDirectory` (CLI create) 에는 없었음 → 4 MiB 이하 파일에 공통 적용.
- C ABI: 구조체 최소 크기를 현재 `sizeof` 로 검사해, 필드가 늘어난 미래 라이브러리가 예전 호출자를 거부할 수 있던 설계 →
  v1 최소 크기 (0.1.0 마지막 필드 끝) 로 고정.
- GCC 14 `-Wformat-truncation` (CLI 날짜 버퍼), 누락된 `<algorithm>` include.
- MSVC 공유 빌드 C4251/C4275 (STL 멤버) → 비활성 (소비자 포함, MemoryOwnership 의 DLL 전제).

### 테스트 결과

- Windows x64 MSVC 19.44: Debug · Release · DLL Debug · DLL Release · ASan 각 7/7, 최소 빌드 2/2 (doctest 69 케이스 · 74,240 단언).
- Linux x64 (Docker Ubuntu 24.04): GCC 14.2 Debug · Release, Clang 19.1 Debug, Clang 19 ASan + UBSan 각 7/7.
- 외부 도구: Python zipfile · tarfile, Windows bsdtar 3.8.9, Linux GNU tar 1.35 (+ gzip · zstd · lz4) — 실패 0 (건너뛴 조합은 ArchiveFormats).
- libFuzzer (Clang 19 ASan + UBSan): fuzz_zip 1,301,450 회 · fuzz_tar 877,486 회 (각 300 s) + 최종 소스 60 s 재확인 — 크래시 0.
- 패키지: 정적 · DLL 패키지 모두 외부 소비자 테스트 통과 (저장소 밖 작업 폴더, C++ · C 소비자 Debug · Release, 예제, CLI).
- 자세한 것: [PlatformSupport](docs/PlatformSupport.md) · 벤치마크: [Performance](docs/Performance.md).

### Known issues · 제약

- ZIP64: 4 GiB 를 넘는 **실제 엔트리**는 실측하지 않았다 (코드 경로 · 단위 테스트 · 70,000 엔트리 외부 확인만). **Unverified**.
- ZIP 순차 읽기 (비탐색 입력) 미지원 → `UnsupportedFeature`.
- ZIP Store 대체 (Deflate 결과가 원본보다 크면 Store) 는 4 MiB 이하 엔트리 (`addFile` · `addBuffer` · 디렉터리 추가) 에만 적용된다.
  4 MiB 를 넘는 파일과 스트림으로 추가한 엔트리 (`addStream` · `EntryWriteStream`) 는 압축이 안 되는 데이터면 Deflate 오버헤드만큼
  (약 0.03 %) 커진다.
- 압축 TAR 는 임의 접근이 없어 엔트리 하나를 읽을 때마다 처음부터 해제한다.
- 유니코드 정규화 (NFC/NFD) · 유니코드 대소문자 접기 충돌 검사 없음 (ASCII 만).
- Windows bsdtar 가 만든 비 ASCII 이름 ZIP 은 UTF-8 플래그가 없어 CP437 로 읽힌다 (bsdtar 쪽 동작, 원래 글자 복원 불가).
- Clang 18 이하 + libstdc++ 14 는 빌드할 수 없다 (`std::expected`).
- 단일 스레드 처리 (병렬 파이프라인은 0.5.0). Deflate 생성은 약 35–41 MiB/s ([Performance](docs/Performance.md)).
- 작은 파일 추출이 느리다: 파일당 약 1.5–3 ms (안전 추출의 임시 파일 · 경로 확인 · 원자적 이름 바꾸기). 같은 기계에서 bsdtar 보다 약 1.7 배 느렸다 (1 회 비교).

### 0.1.0 릴리스 차단 요소

1. 잠금 파일의 의존 SDK URL 이 로컬 `file:///E:/source/...` 이다 — 공개 릴리스 URL 이 생기기 전에는 다른 기계에서 PACKAGE 모드로
   빌드할 수 없다 (CI 패키지 작업도 꺼 둠).
2. Axiontela 0.3.0 · Serivexa 0.2.0 의 Linux 바이너리 패키지가 없다 → Linux 는 SOURCE 모드만, Linux 바이너리 패키지 없음.
3. macOS · ARM64 · GitHub Actions 실행 미검증.
4. ZIP64 4 GiB 초과 엔트리 미검증.
5. 퍼징은 대상별 5 분 1 회 — 장시간 퍼징 전에는 신뢰하지 않는 입력을 다루는 배포에 주의.
