#include <doctest/doctest.h>

#include "support/TestSupport.hpp"

using namespace archivoryta;
using namespace testsupport;

TEST_CASE("ZIP — 직접 만든 Store 아카이브 읽기 (Local Header · Central Directory · EOCD)") {
    const Bytes hello = bytes("hello zip");
    auto zip = buildZip({storedEntry("dir/hello.txt", hello), storedEntry("empty.txt", {})}, "archive comment");
    auto r = ArchiveReader::openMemory(zip);
    REQUIRE(r);
    CHECK(r->format() == ArchiveFormat::Zip);
    CHECK(r->randomAccess());
    REQUIRE(r->entries().size() == 2);
    const auto* e = r->find("dir/hello.txt");
    REQUIRE(e);
    CHECK(e->uncompressedSize == hello.size());
    CHECK(e->compression == ArchiveCompression::None);
    CHECK(e->crc32 == crc32(hello));
    CHECK(e->utf8Flag);
    CHECK(*r->readEntry("dir/hello.txt") == hello);
    CHECK(r->readEntry("empty.txt")->empty());
    CHECK(r->metadata().comment == "archive comment");
    CHECK(r->exists("dir"));
    CHECK(r->isDirectory("dir"));
    CHECK(r->verify()->ok());
}

TEST_CASE("ZIP — Data Descriptor 엔트리 읽기") {
    const Bytes data = bytes("streamed entry with descriptor");
    auto e = storedEntry("dd.txt", data);
    e.dataDescriptor = true;
    auto zip = buildZip({e});
    auto r = ArchiveReader::openMemory(zip);
    REQUIRE(r);
    CHECK(r->find("dd.txt")->hasDataDescriptor);
    CHECK(*r->readEntry("dd.txt") == data);
    CHECK(r->verify()->ok());
}

TEST_CASE("ZIP — Deflate 엔트리 (writer) · CRC 검증") {
    const Bytes data = compressibleBytes(500'000);
    auto zip = makeArchive(ArchiveFormat::Zip, {{"big.txt", data}});
    REQUIRE_FALSE(zip.empty());
    auto r = ArchiveReader::openMemory(zip);
    REQUIRE(r);
    const auto* e = r->find("big.txt");
    REQUIRE(e);
    CHECK(e->compression == ArchiveCompression::Deflate);
    CHECK(e->compressedSize < e->uncompressedSize);
    CHECK(*r->readEntry("big.txt") == data);
}

TEST_CASE("ZIP — CRC 불일치는 ChecksumMismatch") {
    auto e = storedEntry("x.txt", bytes("payload"));
    e.crc ^= 0x1u;
    auto zip = buildZip({e});
    auto r = ArchiveReader::openMemory(zip);
    REQUIRE(r);
    auto data = r->readEntry("x.txt");
    REQUIRE_FALSE(data);
    CHECK(codeOf(data) == ErrorCode::ChecksumMismatch);
    auto rep = r->verify();
    REQUIRE(rep);
    REQUIRE_FALSE(rep->ok());
    CHECK(rep->issues[0].code == ErrorCode::ChecksumMismatch);
}

TEST_CASE("ZIP — 로컬 · 중앙 이름 불일치는 손상") {
    auto e = storedEntry("good.txt", bytes("x"));
    e.localName = "evil.txt";
    auto zip = buildZip({e});
    auto r = ArchiveReader::openMemory(zip);
    if (r) {
        auto d = r->readEntry("good.txt");
        REQUIRE_FALSE(d);
        CHECK(codeOf(d) == ErrorCode::CorruptedArchive);
    } else {
        CHECK(codeOf(r) == ErrorCode::CorruptedArchive);
    }
}

TEST_CASE("ZIP — UTF-8 플래그 없는 이름은 CP437 로 해석") {
    auto e = storedEntry(std::string("caf\x82.txt"), bytes("x")); // CP437 0x82 = é
    e.flags = 0;
    auto r = ArchiveReader::openMemory(buildZip({e}));
    REQUIRE(r);
    CHECK(r->entries()[0].path == "caf\xC3\xA9.txt");
}

TEST_CASE("ZIP — 알 수 없는 압축 방식은 목록에는 있고 읽기는 UnsupportedFeature") {
    auto e = storedEntry("x.bz2", bytes("BZh..."));
    e.method = 12; // bzip2
    auto r = ArchiveReader::openMemory(buildZip({e}));
    REQUIRE(r);
    CHECK_FALSE(r->entries()[0].supported);
    CHECK(r->entries()[0].formatMethod == 12);
    auto d = r->readEntry("x.bz2");
    REQUIRE_FALSE(d);
    CHECK(codeOf(d) == ErrorCode::UnsupportedFeature);
}

TEST_CASE("ZIP — 앞에 붙은 데이터 (자기 해제 실행 파일) 를 허용한다") {
    Bytes sfx = bytes("MZ fake executable stub ....");
    auto zip = makeArchive(ArchiveFormat::Zip, {{"a.txt", bytes("inside")}});
    sfx.insert(sfx.end(), zip.begin(), zip.end());
    auto r = ArchiveReader::openMemory(sfx);
    REQUIRE(r);
    CHECK(r->metadata().prefixBytes == 28);
    CHECK(*r->readEntry("a.txt") == bytes("inside"));
}

TEST_CASE("ZIP — 쓰기 결과는 Store/Deflate 선택 · 엔트리 메타데이터를 보존한다") {
    MemoryOutput out;
    WriterOptions wo;
    wo.compression = ArchiveCompression::None;
    auto w = ArchiveWriter::create(out, ArchiveFormat::Zip, wo);
    REQUIRE(w);
    EntryOptions eo;
    eo.modifiedTime = 1'600'000'000;
    eo.permissions = 0755;
    eo.comment = "entry comment";
    REQUIRE(w->addBuffer("bin/tool", bytes("#!/bin/sh"), eo));
    EntryOptions deflate;
    deflate.compression = ArchiveCompression::Deflate;
    deflate.level = 9;
    REQUIRE(w->addBuffer("text.txt", compressibleBytes(10000), deflate));
    EntryOptions bad;
    bad.compression = ArchiveCompression::Zstd;
    auto s = w->addBuffer("z.bin", bytes("x"), bad);
    REQUIRE_FALSE(s);
    CHECK(codeOf(s) == ErrorCode::UnsupportedFeature);
    REQUIRE(w->finish());

    auto r = ArchiveReader::openMemory(out.data());
    REQUIRE(r);
    const auto* tool = r->find("bin/tool");
    REQUIRE(tool);
    CHECK(tool->compression == ArchiveCompression::None);
    CHECK(tool->modifiedTime == 1'600'000'000);
    CHECK(tool->permissions == 0755u);
    CHECK(tool->comment == "entry comment");
    CHECK(r->find("text.txt")->compression == ArchiveCompression::Deflate);
}

TEST_CASE("ZIP — 압축해서 커지는 작은 파일은 addFile 에서도 Store 로 쓴다") {
    TempDir tmp;
    const Bytes noise = randomBytes(64 * 1024, 77);
    const Bytes text = compressibleBytes(64 * 1024);
    writeFile(tmp / "noise.bin", noise);
    writeFile(tmp / "text.txt", text);
    MemoryOutput out;
    WriterOptions wo;
    wo.compression = ArchiveCompression::Deflate;
    auto w = ArchiveWriter::create(out, ArchiveFormat::Zip, wo);
    REQUIRE(w);
    REQUIRE(w->addFile(tmp / "noise.bin", "noise.bin"));
    REQUIRE(w->addFile(tmp / "text.txt", "text.txt"));
    REQUIRE(w->finish());

    auto r = ArchiveReader::openMemory(out.data());
    REQUIRE(r);
    const auto* n = r->find("noise.bin");
    REQUIRE(n);
    CHECK(n->compression == ArchiveCompression::None);
    CHECK(n->compressedSize == noise.size());
    const auto* t = r->find("text.txt");
    REQUIRE(t);
    CHECK(t->compression == ArchiveCompression::Deflate);
    CHECK(t->compressedSize < text.size());
    auto back = r->readEntry("noise.bin");
    REQUIRE(back);
    CHECK(*back == noise);
    auto back2 = r->readEntry("text.txt");
    REQUIRE(back2);
    CHECK(*back2 == text);
    auto rep = r->verify();
    REQUIRE(rep);
    CHECK(rep->ok());
}

TEST_CASE("ZIP — 비탐색 출력에는 Data Descriptor 로 쓴다") {
    struct PipeOut final : OutputStream {
        MemoryOutput inner;
        Status write(ConstByteSpan d) override { return inner.write(d); }
        u64 position() const noexcept override { return inner.position(); }
    } pipe;
    auto w = ArchiveWriter::create(pipe, ArchiveFormat::Zip);
    REQUIRE(w);
    const Bytes big = compressibleBytes(5 * kMiB);
    MemoryInput src(big);
    REQUIRE(w->addStream("streamed.bin", src));
    REQUIRE(w->finish());
    auto r = ArchiveReader::openMemory(pipe.inner.data());
    REQUIRE(r);
    CHECK(r->find("streamed.bin")->hasDataDescriptor);
    CHECK(*r->readEntry("streamed.bin") == big);
    CHECK(r->verify()->ok());
}

TEST_CASE("ZIP64 — 엔트리 65535 개 초과는 ZIP64 끝 레코드로 쓰고 읽는다") {
    MemoryOutput out;
    {
        WriterOptions wo;
        wo.compression = ArchiveCompression::None;
        wo.deterministic = true;
        auto w = ArchiveWriter::create(out, ArchiveFormat::Zip, wo);
        REQUIRE(w);
        for (int i = 0; i < 70000; ++i) {
            const std::string name = "m/" + std::to_string(i) + ".txt";
            const std::string body = std::to_string(i);
            REQUIRE(w->addBuffer(name, bytes(body)));
        }
        auto sum = w->finish();
        REQUIRE(sum);
        CHECK(sum->zip64);
        CHECK(sum->entryCount == 70000);
    }
    const auto data = out.take();
    auto r = ArchiveReader::openMemory(ConstByteSpan(data));
    REQUIRE(r);
    CHECK(r->metadata().zip64);
    CHECK(r->entries().size() >= 70000);
    CHECK(*r->readEntry("m/69999.txt") == bytes("69999"));
    auto report = r->verify();
    REQUIRE(report);
    CHECK(report->ok());
    // 엔트리 수 제한은 ZIP64 끝 레코드의 개수에도 적용된다
    ArchiveOptions limited;
    limited.limits.maxEntryCount = 1000;
    CHECK(codeOf(ArchiveReader::openMemory(ConstByteSpan(data), limited)) == ErrorCode::LimitExceeded);
}
