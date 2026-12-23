# Memory and Ownership

상태: **Implemented**

## C++ API

| 객체 | 소유 · 수명 |
|---|---|
| `ArchiveReader` | 값 타입 (이동 가능, 복사 불가). 내부 상태 (`shared_ptr<ReaderState>`) 를 스트림과 공유 |
| `EntryReadStream` (`openEntry`) | `unique_ptr`. reader 상태를 공유하므로 **reader 보다 오래 살아도 된다** |
| `ArchiveReader::openMemory(ConstByteSpan)` | 메모리를 **빌린다** — 호출자가 reader 와 모든 스트림보다 오래 유지해야 한다 |
| `ArchiveReader::openMemory(std::vector<std::byte>)` | 메모리를 가져간다 (이동) |
| `ArchiveReader::open(shared_ptr<RandomAccessInput>)` | 공유 소유 |
| `ArchiveEntryInfo` (`entries()` · `find()`) | reader 가 소유. 포인터 · 참조는 reader (상태) 가 살아 있는 동안 유효 |
| `ArchiveWriter` | 값 타입 (이동 가능). 소멸자 = finish 전이면 abort (임시 파일 삭제) |
| `ArchiveWriter::create(OutputStream&)` | 출력을 빌린다 — writer 가 끝날 때까지 유지 |
| `EntryWriteStream` | writer 보다 먼저 닫고 사라져야 한다 |
| `ArchiveFileSystem` | `shared_ptr` (`mount`). `VirtualEntry::entry` 는 파일 시스템 수명 동안 유효 |
| `ArchiveStreamReader::open(InputStream&)` | 입력을 빌린다. `open(unique_ptr<InputStream>)` 은 소유 |
| `Result<T>` 의 `Error` | 값 (문자열 소유) |

RAII: 파일 핸들 · 임시 파일 · 디렉터리 핸들 (SafeRoot) · 압축 컨텍스트는 소유 객체의 소멸자가 닫는다. 예외 없이도
(오류 반환 경로) 정리된다.

## 메모리 사용

| 작업 | 메모리 |
|---|---|
| 열기 (색인) | 엔트리당 `ArchiveEntryInfo` + 위치 + 경로 맵 — 대략 엔트리당 수백 바이트 + 경로 길이 (`maxMemoryUsage` 로 제한) |
| 스트림 읽기 · 추출 · 검증 | 고정 버퍼 (64–256 KiB) + 코덱 상태 (Compressoryta, zstd 창 크기에 따라 수 MiB) |
| `readEntry` · VFS `readFile` | 엔트리 전체 — `maxMemoryUsage` (기본 1 GiB) 이하만 |
| 쓰기 | 고정 버퍼 + 코덱 상태. ZIP 4 MiB 이하 버퍼 · 파일은 미리 압축해 보는 임시 버퍼 (최대 4 MiB) |
| 메모리 아카이브 (`openMemory(vector)`) | 아카이브 크기 |

실측 최대 메모리는 [Performance](Performance.md).

## C ABI

| 자원 | 해제 |
|---|---|
| `arct_reader*` · `arct_writer*` | `arct_reader_close` · `arct_writer_close` (NULL 허용) |
| `arct_buffer` (`arct_reader_read_entry`) | `arct_buffer_free` — 라이브러리 할당기 (DLL 과 실행 파일의 CRT 가 달라도 안전) |
| `arct_alloc` | `arct_free` |
| `arct_entry_info` 의 `const char*` | reader 소유 — `arct_reader_close` 까지 |
| `arct_last_error_message()` | 스레드별 저장소 — 같은 스레드의 다음 실패 · `arct_clear_error` 까지 |
| 입력 문자열 · 버퍼 | 호출 동안만 빌린다 (`arct_reader_open_memory` 는 복사) |

## DLL (Windows 공유 빌드)

C++ API 를 DLL 로 쓸 때 STL 타입 (`std::string` · `std::vector`) 이 경계를 넘는다: 같은 MSVC 툴셋 계열 · 같은 런타임 (/MD) ·
같은 Debug/Release 구성이어야 한다 (C4251 은 이 전제로 끈다). 이 조건을 보장할 수 없으면 C ABI 를 쓴다.
