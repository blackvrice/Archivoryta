# Streaming

상태: **Implemented** (순차 ZIP 읽기만 **Planned**)

대용량 데이터는 메모리에 올리지 않는다. 모든 데이터 경로가 고정 크기 버퍼 (압축 어댑터 64 KiB, 추출 · 쓰기 복사 256 KiB, 검증 64 KiB) 로 흐른다.

## 스트림 인터페이스 (`archivoryta/stream/Stream.hpp`)

| 인터페이스 | 메서드 | 구현 |
|---|---|---|
| `InputStream` | `read(ByteSpan) → Result<usize>` (0 = EOF, 부분 읽기 허용), `remaining()` | `FileInput` · `MemoryInput` · `EntryReadStream` · `VirtualFile` |
| `RandomAccessInput` | `size()` · `readAt(offset, ByteSpan)` · `concurrentReads()` | `FileInput` · `MemoryInput` · `OwnedMemoryInput` · 사용자 구현 |
| `OutputStream` | `write(ConstByteSpan)` (전부 쓰거나 실패), `flush`, `position`, `seekable`, `writeAt` | `FileOutput` · `MemoryOutput` · `EntryWriteStream` |

탐색 가능 여부를 구분한다: `RandomAccessInput` 은 임의 접근 (ZIP 중앙 디렉터리), `InputStream` 만 있는 소스는 순차
(`ArchiveStreamReader`). 출력은 `seekable()` 이면 헤더를 나중에 채우고, 아니면 앞으로만 쓴다 (ZIP Data Descriptor).

Axiontela 0.3.0 IO 는 파일 전체 읽기/원자적 쓰기만 제공해 (위치 지정 · 스트림 인터페이스 없음) 이 인터페이스는
Archivoryta 에 있다. Compressoryta 의 스트리밍 압축 · 해제 컨텍스트를 이 인터페이스로 감싼다 (`src/compression`).

## 엔트리 스트림

```cpp
auto s = reader->openEntry("big.bin");           // Result<std::unique_ptr<EntryReadStream>>
std::vector<std::byte> buf(1 << 20);
for (;;) {
    auto n = (*s)->read(buf);
    if (!n) { /* CorruptedArchive · TruncatedArchive · ChecksumMismatch · LimitExceeded · IoError · Cancelled */ break; }
    if (*n == 0) break;                          // EOF — 이 시점에 CRC 확인 완료
    consume(std::span(buf).first(*n));
}

auto w = writer->openEntry("log.txt");           // EntryWriteStream
(*w)->write(chunk1); (*w)->write(chunk2);
(*w)->close();                                   // 닫아야 엔트리가 끝난다 (닫지 않고 다른 엔트리를 추가하면 InvalidState)
```

## 순차 읽기 (`ArchiveStreamReader`)

비탐색 입력 (네트워크 · 파이프 · stdin) 에서 한 번만 훑는다:

```cpp
auto sr = ArchiveStreamReader::open(std::move(input));     // 앞 64 KiB 로 감지 → 되돌려 재생
while (true) {
    auto e = sr->next();                                    // Result<const ArchiveEntryInfo*>, nullptr = 끝
    if (!e || !*e) break;
    if ((*e)->isFile()) copy(sr->entryData(), sink);        // 다음 next() 전에 읽지 않으면 건너뛴다
}
// 또는 sr->extractAll("out", options)
```

| 형식 | 순차 읽기 |
|---|---|
| TAR · TAR.GZ · TAR.ZST · TAR.LZ4 | **Implemented** |
| ZIP | **Planned** (0.2.0) — `UnsupportedFeature`. ZIP 의 권위 있는 색인은 끝의 중앙 디렉터리라서, 로컬 헤더만으로 읽는 것은 중앙 디렉터리와 대조할 수 없다 |

압축 TAR 의 외곽 해제에는 `CountingInput` → 해제 → `RatioGuardInput` 체인으로 전체 크기 · 압축률 제한을 적용한다.

## 진행률 · 취소

```cpp
CancellationToken cancel;                              // 다른 스레드에서 cancel.cancel()
ExtractOptions eo;
eo.cancel = &cancel;
eo.progress = [](const Progress& p) {                  // 작업을 부른 스레드에서 호출
    std::printf("%llu / %llu\n", (unsigned long long)p.bytesDone, (unsigned long long)p.bytesTotal);
    return true;                                       // false → Cancelled
};
```

추출 · 검증 · 쓰기 (`WriterOptions`) 가 지원한다. 취소는 다음 버퍼 경계에서 `ErrorCode::Cancelled` 로 끝나며, 쓰던 임시
파일은 지워진다 (통합 테스트 "취소 · 진행률").

## 오류 상황

| 상황 | 결과 |
|---|---|
| 부분 읽기 (`read` 가 요청보다 적게) | 정상 — 반복해서 읽는다 (모든 내부 루프가 처리) |
| 조기 EOF (선언 크기 전에 끝) | `TruncatedArchive` |
| 선언 크기보다 긴 데이터 | `CorruptedArchive` (선언 크기를 넘는 순간 멈춘다) |
| 출력 쓰기 실패 | `IoError` (운영체제 오류 번호는 `Error::systemCode`) |
| 취소 | `Cancelled` |
