#pragma once
// Compressoryta 스트리밍 어댑터 — 아카이브 형식 코드와 압축 알고리즘 코드를 분리한다.
// 형식 (ZIP · TAR) 은 ArchiveCompression 만 알고, Compressoryta 타입은 이 파일 밖으로 나가지 않는다.

#include <memory>
#include <optional>
#include <vector>

#include <archivoryta/format/ArchiveFormat.hpp>
#include <archivoryta/stream/Stream.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

// 이 빌드의 Compressoryta 가 그 압축을 스트리밍으로 지원하는가
[[nodiscard]] bool compressionAvailable(ArchiveCompression compression) noexcept;
// 압축 수준 범위 검사 (없으면 기본 수준)
[[nodiscard]] Status validateLevel(ArchiveCompression compression, std::optional<int> level);

// source 를 해제하며 읽는다. 소스 EOF 에 프레임이 끝나지 않았으면 TruncatedArchive. 프레임 뒤 쓰레기는 CorruptedArchive.
[[nodiscard]] Result<std::unique_ptr<InputStream>> makeDecompressingInput(InputStream& source,
                                                                          ArchiveCompression compression);
[[nodiscard]] Result<std::unique_ptr<InputStream>> makeDecompressingInput(std::unique_ptr<InputStream> source,
                                                                          ArchiveCompression compression);

// sink 로 압축해 쓴다. finish() 로 프레임을 닫아야 한다. position() = 받은 원본 바이트 수
class CompressingOutput : public OutputStream {
public:
    [[nodiscard]] virtual Status finish() = 0;
    [[nodiscard]] virtual u64 compressedBytes() const noexcept = 0;
};
[[nodiscard]] Result<std::unique_ptr<CompressingOutput>> makeCompressingOutput(OutputStream& sink,
                                                                               ArchiveCompression compression,
                                                                               std::optional<int> level,
                                                                               std::optional<u64> pledgedSize = {});

// 한 번에 메모리 압축 (작은 엔트리용)
[[nodiscard]] Result<std::vector<std::byte>> compressBuffer(ConstByteSpan data, ArchiveCompression compression,
                                                            std::optional<int> level);

} // namespace archivoryta::detail
