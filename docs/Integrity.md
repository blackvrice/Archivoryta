# Integrity

`#include <archivoryta/integrity/Integrity.hpp>` — 상태: **Implemented**

## 무엇을 검사하는가

| 검사 | 어디서 | 실패 코드 |
|---|---|---|
| ZIP 엔트리 CRC-32 | `EntryReadStream` EOF (읽기 · 추출 · VFS · verify) | `ChecksumMismatch` |
| 실제 크기 = 선언 크기 | 같음 (넘는 순간 · 모자라면 EOF) | `CorruptedArchive` · `TruncatedArchive` |
| ZIP 로컬 헤더 ↔ 중앙 디렉터리 (시그니처 · 이름 · 방식 · 범위) · Data Descriptor (CRC · 크기) | 열기 · `verify` | `CorruptedArchive` |
| TAR 헤더 체크섬 (부호 있음/없음) | 열기 · 순차 읽기 | `ChecksumMismatch` |
| 압축 스트림 무결성 (gzip CRC/ISIZE · zstd 체크섬 · LZ4 Frame 체크섬) | Compressoryta 해제 | `CompressionError` · `CorruptedArchive` |
| 패키지 파일 SHA-256 · 크기 · 목록 | `verifyPackage` · CLI verify | `issues` 에 기록 |

`ArchiveReader::verify(VerifyOptions{.checkData = true})` 는 모든 엔트리를 훑고 문제를 **모두** 모은다 (`VerifyReport::issues`).
`checkData = false` 는 구조만 (빠름). `ExtractOptions::verifyChecksums = false` 면 CRC 불일치를 허용한다 (복구용, 기본 true).

## 함수

```cpp
u32 crc32(ConstByteSpan data) noexcept;                // IEEE 802.3 (Compressoryta 구현)
Crc32 c; c.update(part1); c.update(part2); c.value();  // 증분
std::string sha256Hex(ConstByteSpan data);             // 소문자 16 진 (Axiontela 구현)
Result<std::string> sha256Hex(InputStream& in, u64* bytesRead = nullptr);
```

알고리즘은 직접 구현하지 않는다 — CRC-32 는 Compressoryta, SHA-256 은 Axiontela.

## 보안상 의미

**CRC-32 · TAR 헤더 체크섬 · 패키지 SHA-256 목록은 암호학적 인증이 아니다.**

- CRC-32 는 우발적 비트 오류 검출용이다. 공격자는 원하는 내용에 맞는 CRC 를 쉽게 만들 수 있다.
- SHA-256 은 충돌 저항성이 있지만, 매니페스트가 같은 아카이브 안에 있으므로 아카이브를 바꿀 수 있는 사람은 해시도 바꿀 수 있다.
  출처 인증에는 서명이 필요하다 — 0.6.0 Cryptoryta 연동 [Planned].
- 따라서 "verify 통과" 는 "전송 · 저장 중 손상되지 않았다" 는 뜻이지 "신뢰할 수 있다" 는 뜻이 아니다. 신뢰하지 않는 아카이브의
  방어는 [Security](Security.md) 의 제한 · 경로 정책이 맡는다.
