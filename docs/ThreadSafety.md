# Thread Safety

상태: **Implemented** (동시 읽기 테스트: 8 스레드 × 파일 · 메모리 소스 × ZIP · TAR.ZST × reader · VFS, ASan · UBSan 빌드 포함)

| 타입 | 보장 |
|---|---|
| `ArchiveReader` | 열린 뒤 **const 멤버 함수는 여러 스레드에서 동시에** 불러도 된다 (`entries` · `find` · `list` · `search` · `openEntry` · `readEntry` · `extractEntry` · `extractAll` · `verify` · `openNested`). 색인은 불변. 소스 읽기는 `concurrentReads()` 소스면 병렬, 아니면 내부 뮤텍스로 직렬화 |
| `EntryReadStream` · `VirtualFile` | 스트림 하나는 한 스레드에서 (서로 다른 스트림은 동시에) |
| `ArchiveFileSystem` | 마운트 뒤 모든 멤버 함수 동시 호출 가능 |
| `ArchiveWriter` · `EntryWriteStream` | 한 스레드에서만 (형식 순서를 지킨다 — 병렬 쓰기 없음) |
| `ArchiveStreamReader` | 한 스레드에서만 (순차) |
| `FileInput` · `MemoryInput` · `OwnedMemoryInput` | `readAt` 동시 호출 가능 (`concurrentReads() == true`; 파일은 `pread` / `OVERLAPPED ReadFile`) |
| `CancellationToken` | `cancel()` 은 어느 스레드에서나 |
| `ProgressCallback` | 작업을 부른 스레드에서 호출된다 |
| `ArchiveFormatRegistry` · `versionInfo` · `ArchivePath` · `crc32` · `sha256Hex` | 재진입 가능 |
| `Crc32` 객체 | 한 스레드에서 |
| C ABI | 핸들별 위 규칙과 같다. 마지막 오류는 스레드별 |

같은 대상 폴더에 여러 스레드가 동시에 추출하는 것은 정의된 동작이지만 (각 파일은 원자적으로 커밋), 덮어쓰기 정책 결과는
경쟁에 따라 달라진다 — 서로 다른 대상 폴더를 권장한다.

## 성능 메모

0.1.0 은 작업 하나를 한 스레드에서 처리한다 (병렬 압축 · 해제 파이프라인 없음 — 0.5.0). 여러 엔트리를 병렬로 읽고 싶으면
같은 reader 에 여러 스레드가 `openEntry` / `readEntry` 를 부르면 된다 (임의 접근 형식). 압축 TAR 는 엔트리마다 처음부터 해제하므로
병렬 엔트리 읽기에 적합하지 않다.
