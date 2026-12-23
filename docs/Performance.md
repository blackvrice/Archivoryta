# Performance

0.1.0 의 목표는 정확성 · 안정성이다. 성능은 **측정해서 기록만** 하고, 최적화 (병렬 파이프라인 · 메모리 매핑 · 캐시) 는 0.5.0 이다.
이 문서의 수치는 모두 `benchmarks/archivoryta_bench` 로 **실제로 측정한 값**이다. 측정하지 않은 조합은 표에 없다.

## 설계상 성능 특성

- 스트리밍: 엔트리 읽기 · 추출 · 검증 · 쓰기는 고정 버퍼 (64–256 KiB) 로 처리 — 메모리는 엔트리 크기와 무관하다.
- 색인: ZIP 은 중앙 디렉터리, TAR 은 헤더 체인을 열 때 한 번 읽어 경로 맵 (해시) 을 만든다 → `find` 는 O(1) 평균.
- 압축 TAR (gz · zst · lz4) 는 임의 접근이 없다: 엔트리 하나를 읽으려면 외곽 스트림을 처음부터 해제한다. 여러 엔트리를 읽으면
  `extractAll` 이나 `ArchiveStreamReader` (한 번 훑기) 를 쓴다.
- 단일 스레드 (작업 하나). 동시 읽기는 호출자 스레드로 ([ThreadSafety](ThreadSafety.md)).
- 버퍼 재사용: 추출 · 검증은 버퍼 하나를 엔트리 사이에서 다시 쓴다.

## 벤치마크 도구

```
archivoryta_bench [--quick] [--work dir] [--out file.md] [--datasets a,b] [--formats x,y]
```

- 데이터 (결정론적, 시드 고정):
  `small1k` (4 KiB × 1,000) · `small10k` (4 KiB × 10,000) — 10 개 중 1 개는 무작위 (압축 안 되는 파일 섞기) ·
  `c100m` / `r100m` (100 MiB 단일 파일, 압축 잘 됨 / 무작위) · `c1g` / `r1g` (1 GiB, `--quick` 이면 생략)
- 형식: `zip-deflate` · `zip-store` · `tar` · `tar.gz` · `tar.zst` · `tar.lz4` (기본 압축 수준, 결정론적 writer)
- 시나리오 하나 = 자식 프로세스 하나 (최대 메모리를 시나리오별로 잰다). 측정: 생성 (폴더 → 아카이브) · 열기 · 목록 · 검색
  (`**/file*7.txt` glob) · 엔트리 하나 `readEntry` · 가장 큰 엔트리 스트림 읽기 · 전체 추출 · 최대 메모리 (Windows
  PeakWorkingSetSize, POSIX ru_maxrss).
- 한 번씩 실행한 값 (반복 평균 아님) — 디스크 캐시가 데워진 상태. 비교는 같은 표 안에서만 의미가 있다.

## 결과 — Windows x64 (2026-12-22, 0.1.0 최종 소스)

환경 (실측 · 확인한 것만):

- CPU Intel Core i7-14700K (28 논리 코어) · RAM 63 GiB · 작업 폴더는 C: (Samsung SSD 970 EVO Plus, NVMe)
- Windows 11 (10.0.26300) · MSVC 19.44.35228 · `windows-msvc` Release (/O2) · 정적 라이브러리
- Compressoryta 0.1.0 · Axiontela 0.3.0 · 기본 압축 수준 · 결정론적 writer · 단일 스레드
- Windows Defender 실시간 보호 꺼짐 (`Get-MpComputerStatus`). 다른 프로그램이 실행 중인 일반 데스크톱 — 전용 벤치마크 기계가 아니다.
- 각 시나리오 1 회 실행. 같은 작업을 반복했을 때 작은 파일 전체 추출은 **최대 2 배 이상 흔들렸다** (small10k tar: 9 s ~ 24 s).

| dataset | format | entries | input | archive | ratio | create | open | list | search | extract one | stream (largest) | extract all | peak memory (streaming) | peak memory (+ readEntry) |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| small1k | zip-deflate | 1010 | 3.9 MiB | 1.0 MiB | 3.90 | 833.0 ms (5 MiB/s) | 5.3 ms | 51.0 µs | 66.0 µs | 171.0 µs | 13 MiB/s | 3.01 s (1 MiB/s) | 8.6 MiB | 8.6 MiB |
| small1k | zip-store | 1010 | 3.9 MiB | 4.0 MiB | 0.97 | 839.2 ms (5 MiB/s) | 6.3 ms | 54.0 µs | 65.0 µs | 89.0 µs | 13 MiB/s | 2.65 s (1 MiB/s) | 8.5 MiB | 8.5 MiB |
| small1k | tar | 1010 | 3.9 MiB | 4.4 MiB | 0.89 | 738.0 ms (5 MiB/s) | 6.6 ms | 52.0 µs | 67.0 µs | 69.0 µs | 10 MiB/s | 2.83 s (1 MiB/s) | 8.5 MiB | 8.5 MiB |
| small1k | tar.gz | 1010 | 3.9 MiB | 0.8 MiB | 4.82 | 822.8 ms (5 MiB/s) | 11.4 ms | 51.0 µs | 65.0 µs | 7.0 ms | 10 MiB/s | 7.44 s (1 MiB/s) | 8.8 MiB | 8.8 MiB |
| small1k | tar.zst | 1010 | 3.9 MiB | 0.9 MiB | 4.26 | 990.9 ms (4 MiB/s) | 16.6 ms | 145.0 µs | 76.0 µs | 5.2 ms | 2 MiB/s | 3.10 s (1 MiB/s) | 11.1 MiB | 11.1 MiB |
| small1k | tar.lz4 | 1010 | 3.9 MiB | 1.6 MiB | 2.46 | 906.0 ms (4 MiB/s) | 6.5 ms | 52.0 µs | 67.0 µs | 2.9 ms | 8 MiB/s | 2.81 s (1 MiB/s) | 8.9 MiB | 8.9 MiB |
| small10k | zip-deflate | 10100 | 39.1 MiB | 10.1 MiB | 3.88 | 8.00 s (5 MiB/s) | 13.4 ms | 476.0 µs | 676.0 µs | 139.0 µs | 13 MiB/s | 19.30 s (2 MiB/s) | 18.0 MiB | 18.0 MiB |
| small10k | zip-store | 10100 | 39.1 MiB | 40.3 MiB | 0.97 | 7.13 s (5 MiB/s) | 14.1 ms | 506.0 µs | 676.0 µs | 80.0 µs | 13 MiB/s | 17.44 s (2 MiB/s) | 17.7 MiB | 17.7 MiB |
| small10k | tar | 10100 | 39.1 MiB | 44.0 MiB | 0.89 | 6.86 s (6 MiB/s) | 33.6 ms | 512.0 µs | 657.0 µs | 73.0 µs | 10 MiB/s | 17.93 s (2 MiB/s) | 17.7 MiB | 17.7 MiB |
| small10k | tar.gz | 10100 | 39.1 MiB | 8.1 MiB | 4.82 | 7.53 s (5 MiB/s) | 117.9 ms | 1.0 ms | 1.7 ms | 66.6 ms | 4 MiB/s | 16.28 s (2 MiB/s) | 17.8 MiB | 17.8 MiB |
| small10k | tar.zst | 10100 | 39.1 MiB | 9.2 MiB | 4.25 | 4.95 s (8 MiB/s) | 70.2 ms | 519.0 µs | 696.0 µs | 74.4 ms | 8 MiB/s | 15.40 s (3 MiB/s) | 20.0 MiB | 20.0 MiB |
| small10k | tar.lz4 | 10100 | 39.1 MiB | 15.9 MiB | 2.46 | 4.91 s (8 MiB/s) | 53.2 ms | 708.0 µs | 701.0 µs | 29.3 ms | 10 MiB/s | 16.75 s (2 MiB/s) | 18.0 MiB | 18.0 MiB |
| c100m | zip-deflate | 1 | 100.0 MiB | 9.6 MiB | 10.46 | 2.47 s (40 MiB/s) | 1.7 ms | 1.0 µs | 2.0 µs | 164.9 ms | 749 MiB/s | 197.8 ms (506 MiB/s) | 8.4 MiB | 107.5 MiB |
| c100m | zip-store | 1 | 100.0 MiB | 100.0 MiB | 1.00 | 419.9 ms (238 MiB/s) | 5.4 ms | 1.0 µs | 2.0 µs | 129.3 ms | 1282 MiB/s | 146.7 ms (682 MiB/s) | 8.2 MiB | 107.6 MiB |
| c100m | tar | 1 | 100.0 MiB | 100.0 MiB | 1.00 | 183.6 ms (545 MiB/s) | 4.9 ms | 2.0 µs | 2.0 µs | 110.9 ms | 1309 MiB/s | 137.0 ms (730 MiB/s) | 8.2 MiB | 107.6 MiB |
| c100m | tar.gz | 1 | 100.0 MiB | 9.6 MiB | 10.46 | 2.41 s (41 MiB/s) | 132.9 ms | 2.0 µs | 3.0 µs | 188.9 ms | 639 MiB/s | 225.5 ms (443 MiB/s) | 8.4 MiB | 107.5 MiB |
| c100m | tar.zst | 1 | 100.0 MiB | 14.3 MiB | 6.98 | 349.3 ms (286 MiB/s) | 124.4 ms | 2.0 µs | 3.0 µs | 194.6 ms | 615 MiB/s | 228.8 ms (437 MiB/s) | 10.8 MiB | 109.9 MiB |
| c100m | tar.lz4 | 1 | 100.0 MiB | 33.5 MiB | 2.98 | 264.1 ms (379 MiB/s) | 76.6 ms | 2.0 µs | 3.0 µs | 144.9 ms | 926 MiB/s | 172.8 ms (579 MiB/s) | 8.7 MiB | 107.8 MiB |
| r100m | zip-deflate | 1 | 100.0 MiB | 100.0 MiB | 1.00 | 2.71 s (37 MiB/s) | 2.3 ms | 1.0 µs | 2.0 µs | 129.7 ms | 1034 MiB/s | 184.7 ms (541 MiB/s) | 8.4 MiB | 107.5 MiB |
| r100m | zip-store | 1 | 100.0 MiB | 100.0 MiB | 1.00 | 239.7 ms (417 MiB/s) | 2.3 ms | 1.0 µs | 2.0 µs | 108.7 ms | 1255 MiB/s | 146.2 ms (684 MiB/s) | 8.2 MiB | 107.6 MiB |
| r100m | tar | 1 | 100.0 MiB | 100.0 MiB | 1.00 | 521.4 ms (192 MiB/s) | 3.3 ms | 1.0 µs | 3.0 µs | 127.1 ms | 1152 MiB/s | 172.1 ms (581 MiB/s) | 8.2 MiB | 107.6 MiB |
| r100m | tar.gz | 1 | 100.0 MiB | 100.0 MiB | 1.00 | 2.76 s (36 MiB/s) | 76.2 ms | 2.0 µs | 5.0 µs | 137.3 ms | 911 MiB/s | 194.7 ms (514 MiB/s) | 8.4 MiB | 107.5 MiB |
| r100m | tar.zst | 1 | 100.0 MiB | 100.0 MiB | 1.00 | 321.9 ms (311 MiB/s) | 57.3 ms | 2.0 µs | 3.0 µs | 119.6 ms | 1081 MiB/s | 204.1 ms (490 MiB/s) | 10.8 MiB | 109.9 MiB |
| r100m | tar.lz4 | 1 | 100.0 MiB | 100.0 MiB | 1.00 | 592.6 ms (169 MiB/s) | 70.1 ms | 2.0 µs | 2.0 µs | 131.7 ms | 1036 MiB/s | 183.6 ms (545 MiB/s) | 8.7 MiB | 107.8 MiB |
| c1g | zip-deflate | 1 | 1024.0 MiB | 97.8 MiB | 10.47 | 25.25 s (41 MiB/s) | 1.9 ms | 1.0 µs | 2.0 µs | — | 764 MiB/s | 1.93 s (530 MiB/s) | 8.2 MiB | 8.2 MiB |
| c1g | zip-store | 1 | 1024.0 MiB | 1024.0 MiB | 1.00 | 2.01 s (510 MiB/s) | 5.3 ms | 1.0 µs | 2.0 µs | — | 1400 MiB/s | 1.30 s (789 MiB/s) | 8.1 MiB | 8.1 MiB |
| c1g | tar | 1 | 1024.0 MiB | 1024.0 MiB | 1.00 | 1.92 s (534 MiB/s) | 4.6 ms | 1.0 µs | 2.0 µs | — | 1387 MiB/s | 1.27 s (807 MiB/s) | 8.0 MiB | 8.0 MiB |
| c1g | tar.gz | 1 | 1024.0 MiB | 97.8 MiB | 10.47 | 25.31 s (40 MiB/s) | 1.38 s | 1.0 µs | 2.0 µs | — | 628 MiB/s | 2.20 s (465 MiB/s) | 8.4 MiB | 8.4 MiB |
| c1g | tar.zst | 1 | 1024.0 MiB | 146.8 MiB | 6.98 | 3.43 s (298 MiB/s) | 1.52 s | 2.0 µs | 22.0 µs | — | 521 MiB/s | 2.81 s (365 MiB/s) | 10.8 MiB | 10.8 MiB |
| c1g | tar.lz4 | 1 | 1024.0 MiB | 343.2 MiB | 2.98 | 2.65 s (387 MiB/s) | 861.8 ms | 2.0 µs | 3.0 µs | — | 904 MiB/s | 1.76 s (581 MiB/s) | 9.2 MiB | 9.2 MiB |
| r1g | zip-deflate | 1 | 1024.0 MiB | 1024.3 MiB | 1.00 | 29.51 s (35 MiB/s) | 2.2 ms | 0.0 µs | 2.0 µs | — | 1112 MiB/s | 1.87 s (546 MiB/s) | 9.0 MiB | 9.0 MiB |
| r1g | zip-store | 1 | 1024.0 MiB | 1024.0 MiB | 1.00 | 2.31 s (443 MiB/s) | 1.9 ms | 1.0 µs | 2.0 µs | — | 1360 MiB/s | 1.34 s (764 MiB/s) | 8.9 MiB | 8.9 MiB |
| r1g | tar | 1 | 1024.0 MiB | 1024.0 MiB | 1.00 | 1.94 s (527 MiB/s) | 1.8 ms | 2.0 µs | 4.0 µs | — | 1430 MiB/s | 1.28 s (803 MiB/s) | 8.9 MiB | 8.9 MiB |
| r1g | tar.gz | 1 | 1024.0 MiB | 1024.3 MiB | 1.00 | 28.63 s (36 MiB/s) | 1.61 s | 4.0 µs | 6.0 µs | — | 454 MiB/s | 2.94 s (348 MiB/s) | 9.0 MiB | 9.0 MiB |
| r1g | tar.zst | 1 | 1024.0 MiB | 1024.0 MiB | 1.00 | 3.26 s (314 MiB/s) | 615.4 ms | 2.0 µs | 5.0 µs | — | 1002 MiB/s | 2.10 s (488 MiB/s) | 11.4 MiB | 11.4 MiB |
| r1g | tar.lz4 | 1 | 1024.0 MiB | 1024.1 MiB | 1.00 | 3.70 s (277 MiB/s) | 643.1 ms | 1.0 µs | 3.0 µs | — | 966 MiB/s | 2.08 s (491 MiB/s) | 9.3 MiB | 9.3 MiB |

"extract one" 은 마지막 파일을 `readEntry` 로 메모리에 읽은 시간 (128 MiB 넘는 엔트리는 건너뜀: —). "stream (largest)" 은 가장 큰 엔트리를
`EntryReadStream` 으로 끝까지 읽은 처리량. "peak memory (streaming)" 은 생성 · 열기 · 목록 · 검색 · 스트림 · 전체 추출까지의 프로세스
최대 작업 집합, "(+ readEntry)" 는 그 뒤 `readEntry` 까지 포함한 값.

## 해석

- **메모리**: 스트리밍 경로 (생성 · 스트림 읽기 · 전체 추출) 의 최대 메모리는 데이터 크기와 무관하게 **8–11 MiB** (100 MiB 와 1 GiB 가 같다).
  엔트리 수에 따라 색인만큼 늘어난다 (10,100 엔트리: 약 18 MiB). `readEntry` 는 엔트리 크기만큼 쓴다 (100 MiB → 108 MiB).
- **Deflate 압축이 병목**: ZIP Deflate · TAR.GZ 생성은 약 35–41 MiB/s (Compressoryta Deflate 기본 수준, 단일 스레드). Store · TAR 는
  약 400–530 MiB/s, TAR.ZST 약 290–310 MiB/s, TAR.LZ4 약 170–390 MiB/s. 해제 · 추출은 모든 형식에서 약 350–800 MiB/s.
- **작은 파일 추출이 느리다**: 파일당 약 1.5–3 ms (small10k 15–19 s). 원인은 파일마다 하는 안전 추출 작업 — 임시 파일 생성 (`CREATE_NEW`
  + 재분석 지점 거부) → 최종 경로 확인 → 쓰기 · CRC 확인 → 시각 설정 → 원자적 이름 바꾸기. 같은 기계에서 같은 small10k TAR 를 bsdtar 3.8.9
  로 추출하면 5.4 s, Archivoryta CLI 는 같은 시점에 8.9–9.6 s (1 회 비교). 안전성을 줄이지 않는 최적화 (병렬 추출 · 디렉터리 핸들 기준
  생성) 는 0.5.0.
- **압축 TAR 의 임의 접근 없음**: small10k tar.gz 에서 마지막 파일 하나 읽기 67 ms (처음부터 해제) vs ZIP 0.1 ms.
- **목록 · 검색**: 색인 후 10,100 엔트리 목록 0.5–1 ms, glob 검색 0.7–1.7 ms. 열기 (색인) 는 ZIP 13–14 ms, 압축 TAR 는 전체 해제가 필요해
  50–120 ms (1 GiB 단일 엔트리: 0.6–1.6 s).
- **압축이 안 되는 큰 파일의 ZIP Deflate**: r1g 결과 1024.3 MiB (원본보다 0.03 % 큼) — 4 MiB 넘는 파일은 Store 대체를 하지 않는다 (CHANGELOG
  Known issues).

Linux 벤치마크는 실행하지 않았다 (Docker · WSL2 의 파일 시스템 성능은 실기와 달라 의미 있는 수치가 아니다). macOS · ARM64 도 측정하지 않았다.
