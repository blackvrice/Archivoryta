# Roadmap

로드맵은 실제 구현 · 검증 결과에 맞춰 갱신한다. 상태: **Implemented** · **Verified** · **Partial** · **Planned** · **Unverified**

## 0.1.0 — Archive Foundation (현재)

| 항목 | 상태 |
|---|---|
| ZIP (Store · Deflate · CRC32 · UTF-8 · Data Descriptor 읽기 · 빈 파일/디렉터리 · SFX 앞 데이터) | Verified |
| ZIP64 — 엔트리 수 > 65535, ZIP64 extra 읽기 · 쓰기 | Verified (4 GiB 넘는 엔트리는 Unverified) |
| TAR (USTAR 쓰기 · pax/GNU 읽기 · 헤더 체크섬 · 권한 · 수정 시각) | Verified |
| TAR.GZ · TAR.ZST (Compressoryta) | Verified |
| TAR.LZ4 (Compressoryta LZ4 Frame) | Verified (GNU tar + lz4, Linux) |
| 형식 자동 감지 | Implemented |
| 스트리밍 (EntryReadStream · EntryWriteStream · 진행률 · 취소) | Implemented |
| 순차 읽기 (ArchiveStreamReader) | Partial — TAR 계열만 |
| 기본 보안 정책 (ArchiveLimits · 경로 정책 · SafeRoot 추출 · 덮어쓰기 Reject) | Implemented |
| 읽기 전용 Archive FileSystem | Implemented |
| PackageManifest · verifyPackage | Implemented |
| C ABI | Implemented |
| CLI | Implemented |
| 바이너리 패키지 · 외부 소비자 검증 | Verified (Windows x64 MSVC) |

## 0.2.0 — Archive Expansion

- ZIP64 4 GiB 이상 엔트리 실측 검증 (CI 에 대용량 작업 추가)
- ZIP 순차 읽기 (Data Descriptor 엔트리를 비탐색 입력에서) — 현재 UnsupportedFeature
- PAX 쓰기 확장 (mtime 소수 초 · uid/gid 큰 값 · 사용자 이름), CPIO 읽기
- 아카이브 수정 · 엔트리 삭제 (안전한 재작성: 새 임시 아카이브 → 원자적 교체)
- 복구 · 진단 (중앙 디렉터리 없는 ZIP 을 로컬 헤더로 스캔 — 진단 전용)
- 고급 메타데이터 (NTFS · Unix extra 타임스탬프, 확장 속성)
- Unicode 경로 호환성 (NFC/NFD 정규화 옵션 — macOS), 증분 Deflate 출력 비교 (streamed 엔트리의 Store 대체)
- Linux ARM64 · macOS 실기 검증

## 0.3.0 — Package System
매니페스트 확장 (서명 자리 · 플랫폼 조건) · 증분 · 차분 · 패치 · 분할 패키지 · 재현 가능한 패키징 검증 도구

## 0.4.0 — Virtual FileSystem
다중 아카이브 마운트 · 오버레이 · 마운트 우선순위 · 비동기 IO · Thesoryta · Sandbox 연동 예제

## 0.5.0 — High Performance
병렬 압축 · 해제 파이프라인 (엔트리 단위, ZIP 은 엔트리 순서 보존 — 0.1.0 실측: Deflate 생성 35–41 MiB/s 단일 스레드) · 작은 파일 추출 비용 (0.1.0 실측: 파일당 1.5–3 ms, 안전 추출 단계를 줄이지 않고 병렬 · 핸들 기준 생성으로) · 대용량 색인 · 메모리 매핑 입력 · 엔트리 캐시 · IO 스케줄링

## 0.6.0 — Security and Distribution
Cryptoryta 연동 (암호화 · 서명 · 검증) · 신뢰 가능한 패키지 · 원격 · 부분 읽기 (Range 기반 RandomAccessInput)

## 0.7.0 — Advanced Archive
콘텐츠 주소 저장 · 중복 제거 · 증분 백업 · 압축 데이터 재사용 (재압축 없이 엔트리 복사)

## 0.8.0 — SDK Interoperability
C# · Rust · Python · Nova 바인딩 · C ABI 안정화 후보 · SDK 통합 예제

## 0.9.0 — Production Stabilization
크로스 플랫폼 실기 검증 · 지속 퍼징 (OSS-Fuzz 형태) · 보안 검토 · ABI 호환성 검사 · 성능 회귀 검사

## 1.0.0 — Production Release
안정 공개 API · 안정 C ABI · 장기 호환성 정책 · 배포 · 운영 문서
