# C API (`arct_*`)

`#include <archivoryta/c_api/archivoryta.h>` — 상태: **Implemented** (`ARCHIVORYTA_ENABLE_C_API`, 테스트: 순수 C11 `c_api`)

C · C# (P/Invoke) · Rust (FFI) · Python (ctypes/cffi) · Nova 에서 부르는 경계. 바인딩 자체는 0.8.0 [Planned].

## 규칙

| 항목 | 규칙 |
|---|---|
| 반환 | 모든 함수 `arct_status` (`int32_t`, `ARCT_OK = 0`, 오류 코드 = C++ `ErrorCode` 값) |
| 오류 정보 | 스레드별 마지막 오류: `arct_last_error_code()` · `arct_last_error_message()` (UTF-8, 다음 실패까지 유효) · `arct_clear_error()` |
| 예외 | 경계를 넘지 않는다 — 모든 함수가 내부에서 잡아 `ARCT_ERROR_INTERNAL` / `ARCT_ERROR_OUT_OF_MEMORY` |
| 핸들 | 불투명 `arct_reader*` · `arct_writer*`. `arct_reader_close` · `arct_writer_close` 로만 해제 (NULL 허용) |
| 정수 | `uint32_t` · `uint64_t` · `int64_t` 고정 폭. enum 은 `uint32_t` (`ARCT_FORMAT_*`, `ARCT_OVERWRITE_*` …) |
| 문자열 | UTF-8, NUL 종료. 입력은 호출 동안만 빌린다 |
| 버퍼 | 라이브러리가 할당한 `arct_buffer` 는 `arct_buffer_free` (같은 할당기 — DLL 경계 안전). 일반 메모리는 `arct_alloc` / `arct_free` |
| `arct_entry_info` 문자열 | reader 소유, `arct_reader_close` 까지 유효 |
| 구조체 버전 | 첫 필드 `struct_size`. `arct_*_init` 이 채운다. 아래 참고 |
| ABI 버전 | `ARCT_C_ABI_VERSION` (헤더) · `arct_abi_version()` (런타임) = 1 |

## 구조체 버전 관리

- 라이브러리는 각 구조체의 **v1 최소 크기** (0.1.0 마지막 필드의 끝, `offsetof + sizeof`) 이상만 받는다. 더 작으면
  `ARCT_ERROR_INVALID_ARGUMENT`.
- 출력 구조체에는 `min(struct_size, 라이브러리가 아는 크기)` 만큼만 쓴다 → 더 새 헤더로 빌드한 호출자 (큰 구조체) 의 모르는 뒤쪽
  바이트를 건드리지 않는다 (C 테스트로 확인).
- 필드는 끝에만 더한다. 새 필드는 `struct_size` 가 그 필드를 덮을 때만 읽는다 → 예전 헤더로 빌드한 호출자가 새 라이브러리에서 동작.

## 함수

| 영역 | 함수 |
|---|---|
| 정보 | `arct_abi_version` · `arct_version_string` · `arct_status_name` · `arct_format_name` · `arct_format_from_name` |
| 오류 | `arct_last_error_code` · `arct_last_error_message` · `arct_clear_error` |
| 메모리 | `arct_alloc` · `arct_free` · `arct_buffer_free` |
| 초기화 | `arct_limits_init` · `arct_open_options_init` · `arct_extract_options_init` · `arct_writer_options_init` · `arct_entry_options_init` |
| 읽기 | `arct_reader_open` · `arct_reader_open_memory` (복사) · `arct_reader_close` · `arct_reader_format` · `arct_reader_entry_count` · `arct_reader_entry_info` · `arct_reader_find` · `arct_reader_read_entry` · `arct_reader_read_entry_into` · `arct_reader_extract_entry` · `arct_reader_extract_all` · `arct_reader_verify` |
| 쓰기 | `arct_writer_create` · `arct_writer_add_file` · `arct_writer_add_directory` · `arct_writer_add_directory_entry` · `arct_writer_add_buffer` · `arct_writer_finish` · `arct_writer_close` |

`arct_reader_verify` 는 손상을 `ARCT_OK` + `out_result->ok == 0` (+ `issue_count`, `first_issue`) 로 보고한다. 실패 상태는
IO 오류 · 취소 · 잘못된 인자뿐이다.

## 예

```c
arct_open_options oo;
arct_open_options_init(&oo);
arct_limits limits;
arct_limits_init(&limits);
limits.max_total_size = 2ull << 30;
oo.limits = &limits;

arct_reader* r = NULL;
if (arct_reader_open("in.zip", &oo, &r) != ARCT_OK) {
    fprintf(stderr, "%s: %s\n", arct_status_name(arct_last_error_code()), arct_last_error_message());
    return 1;
}
arct_extract_options eo;
arct_extract_options_init(&eo);
eo.overwrite = ARCT_OVERWRITE_SKIP;
arct_extract_result er = { sizeof er };
arct_status s = arct_reader_extract_all(r, "out", &eo, &er);
arct_reader_close(r);
```

## 스레드

서로 다른 핸들은 자유. reader 하나의 조회 · 읽기 · 추출 함수는 여러 스레드에서 동시에 불러도 된다. writer 하나는 한 스레드에서만.
마지막 오류는 스레드별이다.
