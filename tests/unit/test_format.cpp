#include <doctest/doctest.h>

#include "support/TestSupport.hpp"

using namespace archivoryta;
using namespace testsupport;

TEST_CASE("ArchiveFormatRegistry") {
    CHECK(ArchiveFormatRegistry::formats().size() >= 5);
    CHECK(ArchiveFormatRegistry::isSupported(ArchiveFormat::Zip));
    CHECK(ArchiveFormatRegistry::isSupported(ArchiveFormat::Tar));
    CHECK(ArchiveFormatRegistry::isSupported(ArchiveFormat::TarGzip));
    CHECK(ArchiveFormatRegistry::isSupported(ArchiveFormat::TarZstd));
    CHECK(ArchiveFormatRegistry::isSupported(ArchiveFormat::TarLz4));
    CHECK_FALSE(ArchiveFormatRegistry::isSupported(ArchiveFormat::Unknown));
    CHECK(ArchiveFormatRegistry::fromName("TGZ") == ArchiveFormat::TarGzip);
    CHECK(ArchiveFormatRegistry::fromName("tar.zst") == ArchiveFormat::TarZstd);
    CHECK_FALSE(ArchiveFormatRegistry::fromName("7z"));
    CHECK(ArchiveFormatRegistry::fromExtension("a.b.TAR.GZ") == ArchiveFormat::TarGzip);
    CHECK(ArchiveFormatRegistry::fromExtension("x.zip") == ArchiveFormat::Zip);
    CHECK(ArchiveFormatRegistry::fromExtension("x.tar.lz4") == ArchiveFormat::TarLz4);
    CHECK_FALSE(ArchiveFormatRegistry::fromExtension("x.rar"));
    auto zipInfo = ArchiveFormatRegistry::info(ArchiveFormat::Zip);
    REQUIRE(zipInfo);
    CHECK(zipInfo->capabilities.randomAccess);
    CHECK_FALSE(zipInfo->capabilities.sequentialStream);
    CHECK(formatName(ArchiveFormat::TarLz4) == "tar.lz4");
    CHECK(compressionFromName("deflate") == ArchiveCompression::Deflate);
}

TEST_CASE("detectFormat — 시그니처 + 구조 (확장자 무시)") {
    const Bytes payload = bytes("hello");
    const auto zip = makeArchive(ArchiveFormat::Zip, {{"a.txt", payload}});
    const auto tar = makeArchive(ArchiveFormat::Tar, {{"a.txt", payload}});
    const auto tgz = makeArchive(ArchiveFormat::TarGzip, {{"a.txt", payload}});
    const auto tzst = makeArchive(ArchiveFormat::TarZstd, {{"a.txt", payload}});
    const auto tlz4 = makeArchive(ArchiveFormat::TarLz4, {{"a.txt", payload}});
    CHECK(detectFormat(zip).format == ArchiveFormat::Zip);
    CHECK(detectFormat(tar).format == ArchiveFormat::Tar);
    CHECK(detectFormat(tgz).format == ArchiveFormat::TarGzip);
    CHECK(detectFormat(tzst).format == ArchiveFormat::TarZstd);
    CHECK(detectFormat(tlz4).format == ArchiveFormat::TarLz4);
    CHECK_FALSE(detectFormat(tar).evidence.empty());

    CHECK(detectFormat(bytes("not an archive at all, just text")).format == ArchiveFormat::Unknown);
    CHECK(detectFormat({}).format == ArchiveFormat::Unknown);
    // 시그니처만 맞고 구조가 틀리면 알아보지 않는다
    Bytes fakeZip = bytes("PK\x03\x04garbage");
    CHECK(detectFormat(fakeZip).format == ArchiveFormat::Unknown);
    // TAR 체크섬이 틀리면 TAR 가 아니다
    RawTarEntry bad{"a.txt", payload};
    bad.corruptChecksum = true;
    CHECK(detectFormat(buildTar({bad})).format == ArchiveFormat::Unknown);
}

TEST_CASE("ArchiveReader — 감지 실패는 UnsupportedFormat") {
    auto r = ArchiveReader::openMemory(bytes("plain text, not an archive"));
    REQUIRE_FALSE(r);
    CHECK(codeOf(r) == ErrorCode::UnsupportedFormat);
}
