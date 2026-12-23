#include <doctest/doctest.h>

#include "support/TestSupport.hpp"

using namespace archivoryta;
using namespace testsupport;

TEST_CASE("TAR — 직접 만든 USTAR 읽기 (권한 · 수정 시각 · 디렉터리)") {
    RawTarEntry dir{"dir/", {}, '5'};
    dir.mode = 0755;
    RawTarEntry file{"dir/a.txt", bytes("tar data")};
    file.mode = 0640;
    file.mtime = 1234567890;
    auto tar = buildTar({dir, file});
    auto r = ArchiveReader::openMemory(tar);
    REQUIRE(r);
    CHECK(r->format() == ArchiveFormat::Tar);
    CHECK(r->randomAccess());
    const auto* d = r->find("dir");
    REQUIRE(d);
    CHECK(d->isDirectory());
    const auto* f = r->find("dir/a.txt");
    REQUIRE(f);
    CHECK(f->permissions == 0640u);
    CHECK(f->modifiedTime == 1234567890);
    CHECK_FALSE(f->crc32.has_value());
    CHECK(*r->readEntry("dir/a.txt") == bytes("tar data"));
    CHECK(r->verify()->ok());
}

TEST_CASE("TAR — 헤더 체크섬 오류는 ChecksumMismatch") {
    RawTarEntry good{"a.txt", bytes("1")};
    RawTarEntry bad{"b.txt", bytes("2")};
    bad.corruptChecksum = true;
    auto r = ArchiveReader::openMemory(buildTar({good, bad}), ArchiveOptions{.format = ArchiveFormat::Tar});
    REQUIRE_FALSE(r);
    CHECK(codeOf(r) == ErrorCode::ChecksumMismatch);
}

TEST_CASE("TAR — 끝 블록 없이 끝나도 읽는다, 데이터가 잘리면 TruncatedArchive") {
    auto noEnd = buildTar({{"a.txt", bytes("abc")}}, false);
    auto r = ArchiveReader::openMemory(noEnd);
    REQUIRE(r);
    CHECK(*r->readEntry("a.txt") == bytes("abc"));

    RawTarEntry big{"big.bin", Bytes(1000, std::byte{1})};
    auto cut = buildTar({big}, false);
    cut.resize(512 + 100);
    auto r2 = ArchiveReader::openMemory(cut, ArchiveOptions{.format = ArchiveFormat::Tar});
    REQUIRE_FALSE(r2);
    CHECK(codeOf(r2) == ErrorCode::TruncatedArchive);
}

TEST_CASE("TAR — 긴 이름 · UTF-8 은 pax 로 쓰고 읽는다") {
    const std::string longName = std::string(120, 'd') + "/" + std::string(130, 'f') + "/파일.txt";
    for (auto fmt : {ArchiveFormat::Tar, ArchiveFormat::TarGzip}) {
        auto tar = makeArchive(fmt, {{longName, bytes("long")}, {"짧은.txt", bytes("short")}});
        REQUIRE_FALSE(tar.empty());
        auto r = ArchiveReader::openMemory(tar);
        REQUIRE(r);
        CHECK(*r->readEntry(longName) == bytes("long"));
        CHECK(*r->readEntry("짧은.txt") == bytes("short"));
    }
}

TEST_CASE("TAR — GNU longname (L) 읽기") {
    const std::string longName = std::string(150, 'g') + ".txt";
    RawTarEntry l{"././@LongLink", bytes(longName + std::string(1, '\0')), 'L'};
    RawTarEntry f{longName.substr(0, 100), bytes("gnu")};
    auto r = ArchiveReader::openMemory(buildTar({l, f}));
    REQUIRE(r);
    CHECK(*r->readEntry(longName) == bytes("gnu"));
}

TEST_CASE("TAR — 링크 엔트리는 목록에 있고 데이터 읽기는 거부") {
    RawTarEntry link{"link", {}, '2', "../../etc/passwd"};
    RawTarEntry hard{"hard", {}, '1', "link"};
    auto r = ArchiveReader::openMemory(buildTar({link, hard}));
    REQUIRE(r);
    CHECK(r->find("link")->type == EntryType::Symlink);
    CHECK(r->find("link")->linkTarget == "../../etc/passwd");
    CHECK(r->find("hard")->type == EntryType::Hardlink);
    CHECK_FALSE(r->readEntry("link"));
}

TEST_CASE("TAR — 쓰기는 권한 · 시각을 보존하고 레코드 크기로 채운다") {
    MemoryOutput out;
    auto w = ArchiveWriter::create(out, ArchiveFormat::Tar);
    REQUIRE(w);
    EntryOptions eo;
    eo.modifiedTime = 1'000'000'000;
    eo.permissions = 0700;
    REQUIRE(w->addBuffer("x/run.sh", bytes("echo"), eo));
    REQUIRE(w->addDirectoryEntry("emptydir"));
    REQUIRE(w->addSymlink("lnk", "x/run.sh"));
    REQUIRE(w->finish());
    CHECK(out.data().size() % 10240 == 0);
    auto r = ArchiveReader::openMemory(out.data());
    REQUIRE(r);
    CHECK(r->find("x/run.sh")->permissions == 0700u);
    CHECK(r->find("x/run.sh")->modifiedTime == 1'000'000'000);
    CHECK(r->find("emptydir")->isDirectory());
    CHECK(r->find("lnk")->linkTarget == "x/run.sh");
}

TEST_CASE("TAR.* — 압축 TAR 는 순차 접근 (randomAccess false) 이지만 openEntry 는 동작한다") {
    for (auto fmt : {ArchiveFormat::TarGzip, ArchiveFormat::TarZstd, ArchiveFormat::TarLz4}) {
        INFO(formatName(fmt));
        auto data = makeArchive(fmt, {{"a.txt", bytes("A")}, {"b/c.txt", compressibleBytes(100000)}});
        REQUIRE_FALSE(data.empty());
        auto r = ArchiveReader::openMemory(data);
        REQUIRE(r);
        CHECK(r->format() == fmt);
        CHECK_FALSE(r->randomAccess());
        CHECK(*r->readEntry("b/c.txt") == compressibleBytes(100000));
        CHECK(*r->readEntry("a.txt") == bytes("A"));
        CHECK(r->verify()->ok());
    }
}

TEST_CASE("TAR — 루트 자신 ('./') 엔트리는 건너뛴다 (bsdtar · GNU tar 'tar -C dir .')") {
    TempDir tmp;
    RawTarEntry root{"./", {}, '5'};
    RawTarEntry dot{".", {}, '5'};
    RawTarEntry file{"./a/b.txt", bytes("b")};
    auto r = ArchiveReader::openMemory(buildTar({root, dot, file}));
    REQUIRE(r);
    CHECK(r->entries().size() == 3);
    CHECK(r->entries()[0].path.empty());
    CHECK(*r->readEntry("a/b.txt") == bytes("b"));
    CHECK(r->verify()->ok());
    auto s = r->extractAll(tmp / "out");
    REQUIRE(s);
    CHECK(s->filesWritten == 1);
    // '..' 은 여전히 거부
    CHECK(codeOf(ArchiveReader::openMemory(buildTar({{"./../x", bytes("x")}}))) == ErrorCode::UnsafePath);
}

TEST_CASE("TAR — 비 ASCII 이름은 pax path 로 쓴다 (UTF-8 이 정의된 필드)") {
    auto tar = makeArchive(ArchiveFormat::Tar, {{"한글.txt", bytes("k")}, {"ascii.txt", bytes("a")}});
    const std::string raw = str(tar);
    CHECK(raw.find("path=한글.txt") != std::string::npos);
    CHECK(raw.find("path=ascii.txt") == std::string::npos);
    CHECK(*ArchiveReader::openMemory(tar)->readEntry("한글.txt") == bytes("k"));
}
