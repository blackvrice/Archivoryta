# Archive Formats

상태: **Implemented** · **Verified** (외부 도구와 양방향) · **Partial** · **Planned** · **Unverified**

| `ArchiveFormat` | 이름 · 별칭 | 읽기 | 쓰기 | 임의 접근 | 순차 (비탐색 입력) | 상태 |
|---|---|---|---|---|---|---|
| `Zip` | zip | ✔ | ✔ | ✔ (중앙 디렉터리) | ✘ (0.2.0) | **Verified** |
| `Tar` | tar | ✔ | ✔ | ✔ (헤더 체인 색인) | ✔ | **Verified** |
| `TarGzip` | tar.gz · tgz | ✔ | ✔ | ✘ (엔트리마다 처음부터 해제) | ✔ | **Verified** |
| `TarZstd` | tar.zst · tzst | ✔ | ✔ | ✘ | ✔ | **Verified** |
| `TarLz4` | tar.lz4 · tlz4 | ✔ | ✔ | ✘ | ✔ | **Verified** (GNU tar + lz4, Linux, 양방향) |
| 7z · CPIO · RAR · TAR.BZ2 · TAR.XZ | | ✘ | ✘ | | | **Planned / Unsupported** — `UnsupportedFormat` |

## 자동 감지 (`detectFormat`, `ArchiveOptions::format = Unknown`)

확장자를 쓰지 않는다. 앞부분 (최대 64 KiB) 으로:

1. ZIP: 로컬 헤더 시그니처 `PK\3\4` + 버전 · 이름 길이 타당성, 또는 빈 아카이브의 EOCD `PK\5\6`, 또는 분할 표시 `PK\7\8`.
2. 압축 TAR: Compressoryta 매직 감지 (gzip · zstd · LZ4 Frame) → **앞부분을 실제로 해제해 TAR 헤더 체크섬 확인**.
   해제한 내용이 TAR 가 아니면 감지 실패 (예: 그냥 `.gz` 파일).
3. TAR: 첫 512 바이트 헤더의 체크섬 (부호 있음/없음 둘 다) + 끝 0 블록 2 개 (빈 TAR).
4. 실패하면 파일 끝의 EOCD 를 찾는다 (앞에 데이터가 붙은 ZIP — 자기 해제 실행 파일).

감지가 맞아도 열기에서 구조 전체를 다시 검증한다 (시그니처만으로 신뢰하지 않는다).

## ZIP

| 기능 | 상태 |
|---|---|
| Local File Header · Central Directory · EOCD | Verified |
| Store (0) · Deflate (8) 읽기 · 쓰기 | Verified |
| CRC32 검증 (읽기 스트림 EOF) | Implemented |
| UTF-8 이름 (플래그 bit 11 쓰기 · 읽기), 플래그 없는 이름은 CP437 로 해석 | Verified (Python 한국어 이름 양방향 · bsdtar 는 Archivoryta → bsdtar 방향) |
| 빈 파일 · 빈 디렉터리 | Verified |
| Data Descriptor 읽기 (서명 있음 · 없음, 32/64 비트 크기) | Verified (Python 비탐색 스트림 출력) |
| Data Descriptor 쓰기 (비탐색 출력에 쓸 때) | Implemented |
| 앞에 붙은 데이터 (SFX) | Implemented |
| 아카이브 · 엔트리 주석 | Implemented |
| ZIP64 끝 레코드 (엔트리 > 65535 · 중앙 디렉터리 ≥ 4 GiB) | **Verified** (70,000 엔트리, Python 과 양방향) |
| ZIP64 extra (로컬 · 중앙) 읽기 | **Verified** (Python `force_zip64`) |
| ZIP64 쓰기 — 4 GiB 이상 엔트리 · 4 GiB 이후 오프셋 | **Unverified** (코드 있음, ≥ 4 GiB 실측 안 함) |
| 겹치는 엔트리 (overlapping zip bomb) 탐지 | Implemented |
| Deflate64 (9) · bzip2 (12) · LZMA (14) · Zstd (93) · XZ (95) 등 | **Unsupported** — 목록에는 있고 읽기는 `UnsupportedFeature` |
| 암호화 (전통 · AES) | **Unsupported** (0.6.0 Cryptoryta) — `UnsupportedFeature` |
| 다중 디스크 (분할) | **Unsupported** — `UnsupportedFeature` |
| 순차 읽기 (중앙 디렉터리 없이) | **Planned** (0.2.0) — `ArchiveStreamReader` 에서 `UnsupportedFeature` |

쓰기 세부: 4 MiB 이하 엔트리 (`addBuffer` · `addFile` · `addDirectory` 의 작은 파일) 는 미리 압축해 보고 Deflate 가 줄이지 못하면 Store 로 쓴다.
더 큰 파일 · 스트림 (`addFile` 큰 파일, `addStream`, `openEntry`) 은 한 번에 흘려 쓰므로 압축이 안 되는 데이터는 Deflate
오버헤드 (약 0.03%) 만큼 커질 수 있다 (0.2.0 에서 개선 예정). 탐색 가능한 출력이면 로컬 헤더의 크기 · CRC 를 나중에 채우고,
아니면 Data Descriptor 를 쓴다.

## TAR

| 기능 | 상태 |
|---|---|
| USTAR 헤더 (이름 100 + prefix 155) 읽기 · 쓰기, 헤더 체크섬 | Verified |
| pax 확장 헤더 (`x` · `g`) 읽기: path · linkpath · size · mtime · uid · gid · uname · gname | Verified (Python PAX_FORMAT) |
| pax 쓰기: USTAR 에 맞지 않거나 **ASCII 가 아닌** 이름 · 링크 대상 | Verified (bsdtar · Python) |
| GNU longname (`L`) · longlink (`K`) 읽기 | Verified (Python GNU_FORMAT) |
| base-256 크기 (≥ 8 GiB) 읽기 · 쓰기 | Implemented (헤더 단위 테스트) |
| 권한 (모드 하위 12 비트) · 수정 시각 | Verified |
| 디렉터리 · 심볼릭 링크 · 하드 링크 엔트리 | Implemented (링크 추출은 기본 거부) |
| 장치 · FIFO · GNU sparse (`S`) · 알 수 없는 형식 | 목록에 `EntryType::Other` — 추출 · 읽기는 건너뛰거나 거부 |
| 끝 0 블록 없이 끝난 아카이브 | 허용 (데이터가 잘린 것은 `TruncatedArchive`) |
| `./` 루트 엔트리 (`tar -C dir .`) | 허용 — 색인 · 추출에서 건너뛴다 |
| 레코드 크기 (10240 바이트) 채우기 | Implemented |

## 압축 TAR (Compressoryta)

| 형식 | Compressoryta 코덱 | 쓰기 수준 (`WriterOptions::level`) |
|---|---|---|
| TAR.GZ | gzip (zlib) | 1–9 |
| TAR.ZST | Zstandard 프레임 | 1–22 (Compressoryta 범위) |
| TAR.LZ4 | LZ4 Frame | Compressoryta LZ4 Frame 수준 |

이어 붙은 프레임 · 멤버는 Compressoryta 가 처리한다. 외곽 압축 해제에도 `ArchiveLimits` (전체 크기 · 압축률) 를 적용한다
(TAR.GZ decompression bomb 테스트). Compressoryta 가 지원하지 않는 조합 (bzip2 · xz) 은 `UnsupportedFormat`.

## 외부 도구 호환성 (실측)

`tests/interop/interop.py` — 각 줄은 실제로 실행한 확인이다. 환경: Windows 11 · Python 3.14 · bsdtar 3.8.9 (System32) /
Linux (Docker Ubuntu 24.04) · Python 3.12 · GNU tar 1.35 · gzip · zstd · lz4 1.9.4 CLI.

| 방향 | 형식 |
|---|---|
| Archivoryta → Python zipfile/tarfile | zip (testzip 포함) · tar · tar.gz · tar.zst (Python 3.14) · 70,000 엔트리 ZIP64 |
| Python → Archivoryta (verify + 추출 + 내용 비교) | zip (Deflate/Store 혼합) · 비탐색 zip (Data Descriptor) · force_zip64 zip · 70,000 엔트리 zip · ustar · gnu · pax · tar.gz · tar.zst (3.14) |
| Archivoryta → bsdtar (Windows, 추출 + 비교) | zip · tar · tar.gz · tar.zst |
| bsdtar (Windows) → Archivoryta | zip (ASCII 이름만 비교 — 아래) · tar · tar.gz · tar.zst |
| Archivoryta → GNU tar (Linux) | tar · tar.gz · tar.zst · tar.lz4 |
| GNU tar (Linux) → Archivoryta | tar · tar.gz · tar.zst · tar.lz4 |

확인하지 못한 것 (interop 가 SKIPPED 로 기록): Python 의 LZ4 (표준 라이브러리에 없음) · Python 3.12 의 zstd · Windows bsdtar 의
lz4 (외부 `lz4` 프로그램이 없음) · GNU tar 의 zip (지원 안 함). Windows bsdtar 는 ZIP 이름을 ANSI 코드 페이지 (CP949) 로 쓰고
UTF-8 플래그를 넣지 않는다 — APPNOTE 상 CP437 이므로 Archivoryta (와 Python) 는 비 ASCII 이름을 원래 글자로 읽을 수 없다.
