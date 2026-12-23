#pragma once
// ArchiveStreamReader — 탐색 불가능한 스트림 (네트워크 · 파이프 · 압축 해제 출력) 에서 엔트리를 순서대로 읽는다. docs/Streaming.md
//
//   archivoryta::ArchiveStreamReader r = *archivoryta::ArchiveStreamReader::open(std::move(networkStream));
//   while (auto e = r.next()) {
//       if (!*e) break;                       // nullptr = 끝
//       const archivoryta::ArchiveEntryInfo& info = **e;
//       auto data = archivoryta::readAll(r.entryData(), 1 << 20);   // 또는 copyStream(r.entryData(), out)
//   }
//
// 지원: Tar · TarGzip · TarZstd · TarLz4 (형식 자동 감지 — 앞부분을 내부 버퍼에 두고 다시 쓴다).
// ZIP 은 중앙 디렉터리 (파일 끝) 가 필요하다 — 순차 ZIP 읽기는 0.2.0 [Planned], 0.1.0 은 UnsupportedFeature.
// next() 는 현재 엔트리의 남은 데이터를 건너뛴다 (읽지 않은 부분도 해제 · 검증한다).
// 스레드 안전: 한 스레드에서만. 이동 가능.

#include <filesystem>
#include <memory>

#include <archivoryta/archive/ArchiveEntry.hpp>
#include <archivoryta/archive/ArchiveOptions.hpp>
#include <archivoryta/stream/Stream.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace detail {
struct StreamReaderState;
}

class ARCHIVORYTA_API ArchiveStreamReader {
public:
    // input 을 소유한다
    [[nodiscard]] static Result<ArchiveStreamReader> open(std::unique_ptr<InputStream> input,
                                                          const ArchiveOptions& options = {});
    // input 을 빌린다 (reader 보다 오래 살아야 한다)
    [[nodiscard]] static Result<ArchiveStreamReader> open(InputStream& input, const ArchiveOptions& options = {});

    ArchiveStreamReader(ArchiveStreamReader&&) noexcept;
    ArchiveStreamReader& operator=(ArchiveStreamReader&&) noexcept;
    ArchiveStreamReader(const ArchiveStreamReader&) = delete;
    ArchiveStreamReader& operator=(const ArchiveStreamReader&) = delete;
    ~ArchiveStreamReader();

    [[nodiscard]] ArchiveFormat format() const noexcept;
    // 다음 엔트리 (포인터는 다음 next() 까지 유효). 끝이면 nullptr
    [[nodiscard]] Result<const ArchiveEntryInfo*> next();
    // 현재 엔트리의 데이터 (해제된 원본). 끝에서 크기를 검증한다. next() 전에만 유효
    [[nodiscard]] InputStream& entryData() noexcept;
    // 남은 엔트리를 모두 destination 에 추출한다 (ArchiveReader::extractAll 과 같은 보안 정책)
    [[nodiscard]] Result<ExtractSummary> extractAll(const std::filesystem::path& destination,
                                                    const ExtractOptions& options = {});

private:
    explicit ArchiveStreamReader(std::unique_ptr<detail::StreamReaderState> state) noexcept;
    std::unique_ptr<detail::StreamReaderState> state_;
};

} // namespace archivoryta
