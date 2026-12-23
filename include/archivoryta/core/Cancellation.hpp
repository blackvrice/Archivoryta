#pragma once
// 취소 · 진행률. 긴 작업 (추출 · 검증 · 생성) 은 버퍼 경계마다 취소를 확인하고 ErrorCode::Cancelled 로 멈춘다.
// 멈춘 작업이 만든 임시 파일은 지워진다 (ArchiveWriter · 추출 모두).

#include <atomic>
#include <functional>
#include <string_view>

#include <archivoryta/core/Types.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

// 다른 스레드에서 cancel() 을 부르면 진행 중인 작업이 다음 버퍼 경계에서 멈춘다. 스레드 안전.
class CancellationToken {
public:
    CancellationToken() noexcept = default;
    CancellationToken(const CancellationToken&) = delete;
    CancellationToken& operator=(const CancellationToken&) = delete;

    void cancel() noexcept { cancelled_.store(true, std::memory_order_release); }
    void reset() noexcept { cancelled_.store(false, std::memory_order_release); }
    [[nodiscard]] bool isCancelled() const noexcept { return cancelled_.load(std::memory_order_acquire); }

private:
    std::atomic<bool> cancelled_{false};
};

struct Progress {
    std::string_view currentEntry; // 처리 중인 엔트리 경로 (콜백 안에서만 유효)
    u64 entriesDone = 0;
    u64 entriesTotal = 0;          // 모르면 0 (순차 스트림)
    u64 bytesDone = 0;             // 원본 (압축 해제) 바이트
    u64 bytesTotal = 0;            // 모르면 0
};

// false 를 돌려주면 작업을 취소한다 (ErrorCode::Cancelled). 작업을 부른 스레드에서 호출된다.
using ProgressCallback = std::function<bool(const Progress&)>;

} // namespace archivoryta
