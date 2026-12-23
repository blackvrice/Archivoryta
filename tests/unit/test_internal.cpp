// 내부 구성 요소 단위 테스트 (정적 라이브러리 빌드에서만 — 내부 심볼은 공유 라이브러리에서 내보내지 않는다)
#include <doctest/doctest.h>

#include "compression/CompressionAdapter.hpp"
#include "format/tar/TarHeader.hpp"
#include "support/TestSupport.hpp"

using namespace archivoryta;
using namespace testsupport;

TEST_CASE("TAR 헤더 — 만들기 · 해석 · 체크섬") {
    detail::TarWriteFields f;
    f.name = "dir/file.txt";
    f.mode = 0755;
    f.size = 12345;
    f.mtime = 1700000000;
    f.userName = "user";
    REQUIRE(detail::fitsUstar(f));
    std::byte block[512]{};
    detail::buildTarHeader(f, block);
    CHECK(detail::tarChecksumValid(block));
    CHECK(detail::looksLikeTarHeader(block));
    auto h = detail::parseTarHeader(block);
    REQUIRE(h);
    CHECK(h->name == "dir/file.txt");
    CHECK(h->mode == 0755);
    CHECK(h->size == 12345);
    CHECK(h->mtime == 1700000000);
    CHECK(h->userName == "user");
    CHECK(h->ustar);

    block[0] = std::byte{'X'}; // 체크섬 깨기
    CHECK_FALSE(detail::tarChecksumValid(block));
    auto bad = detail::parseTarHeader(block);
    REQUIRE_FALSE(bad);
    CHECK(codeOf(bad) == ErrorCode::ChecksumMismatch);

    std::byte zero[512]{};
    CHECK(detail::isZeroBlock(zero));
}

TEST_CASE("TAR 헤더 — USTAR 이름 분할 · pax 필요 판단") {
    detail::TarWriteFields f;
    f.name = std::string(90, 'a') + "/" + std::string(90, 'b'); // prefix(155) + name(100) 로 나뉜다
    CHECK(detail::fitsUstar(f));
    std::byte block[512]{};
    detail::buildTarHeader(f, block);
    auto h = detail::parseTarHeader(block);
    REQUIRE(h);
    CHECK(h->name == f.name);
    f.name = std::string(300, 'c');
    CHECK_FALSE(detail::fitsUstar(f));
    // 8 GiB 이상 — 11 자리 8 진수를 넘으면 base-256 (GNU) 으로 쓰고 읽는다
    f.name = "x";
    f.size = 077777777777ull + 12345;
    detail::buildTarHeader(f, block);
    auto big = detail::parseTarHeader(block);
    REQUIRE(big);
    CHECK(big->size == f.size);
}

TEST_CASE("pax 레코드") {
    const std::string rec = detail::paxRecord("path", "한글/긴이름.txt");
    auto m = detail::parsePaxRecords(rec + detail::paxRecord("size", "42"));
    REQUIRE(m);
    CHECK(m->at("path") == "한글/긴이름.txt");
    CHECK(m->at("size") == "42");
    CHECK_FALSE(detail::parsePaxRecords("5 a=b\n"));     // 길이 불일치
    CHECK_FALSE(detail::parsePaxRecords("99999 a=b\n")); // 데이터보다 긴 레코드
    CHECK_FALSE(detail::parsePaxRecords("x a=b\n"));
}

TEST_CASE("압축 어댑터 — 왕복 · 잘림 · 뒤쪽 쓰레기") {
    const Bytes data = compressibleBytes(300'000);
    for (auto c : {ArchiveCompression::Deflate, ArchiveCompression::Gzip, ArchiveCompression::Zstd,
                   ArchiveCompression::Lz4}) {
        INFO(compressionName(c));
        REQUIRE(detail::compressionAvailable(c));
        MemoryOutput sink;
        auto co = detail::makeCompressingOutput(sink, c, std::nullopt);
        REQUIRE(co);
        // 일부러 작은 조각으로
        for (size_t i = 0; i < data.size(); i += 7777) {
            const size_t n = std::min<size_t>(7777, data.size() - i);
            REQUIRE((*co)->write(ConstByteSpan(data).subspan(i, n)));
        }
        REQUIRE((*co)->finish());
        CHECK((*co)->position() == data.size());
        const Bytes packed = sink.data();
        CHECK(packed.size() < data.size());

        MemoryInput src(packed);
        auto di = detail::makeDecompressingInput(src, c);
        REQUIRE(di);
        auto back = readAll(**di, 10 * kMiB);
        REQUIRE(back);
        CHECK(*back == data);

        // 잘린 입력
        Bytes cut(packed.begin(), packed.begin() + static_cast<std::ptrdiff_t>(packed.size() / 2));
        MemoryInput cutIn(cut);
        auto d2 = detail::makeDecompressingInput(cutIn, c);
        REQUIRE(d2);
        auto r2 = readAll(**d2, 10 * kMiB);
        REQUIRE_FALSE(r2);
        CHECK((r2.error().code == ErrorCode::TruncatedArchive || r2.error().code == ErrorCode::CorruptedArchive ||
               r2.error().code == ErrorCode::CompressionError));
    }
    CHECK(detail::validateLevel(ArchiveCompression::Deflate, 9));
    CHECK_FALSE(detail::validateLevel(ArchiveCompression::Deflate, 99));
    auto buf = detail::compressBuffer(data, ArchiveCompression::Deflate, 6);
    REQUIRE(buf);
    CHECK(buf->size() < data.size());
}
