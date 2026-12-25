#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <thread>

#include "support/TestSupport.hpp"

using namespace archivoryta;
using namespace testsupport;

namespace {

const ArchiveFormat kAllFormats[] = {ArchiveFormat::Zip, ArchiveFormat::Tar, ArchiveFormat::TarGzip,
                                     ArchiveFormat::TarZstd, ArchiveFormat::TarLz4};

void makeTree(const fs::path& root) {
    writeFile(root / "README.md", "# readme\n");
    writeFile(root / "assets/textures/player.png", randomBytes(70'000, 7));
    writeFile(root / "assets/text/long.txt", compressibleBytes(2'000'000));
    writeFile(root / "assets/empty.bin", Bytes{});
    writeFile(root / u8"assets/한글/파일.txt", "unicode");
    fs::create_directories(root / "assets/emptydir");
}

// 비교용 이름은 UTF-8 로 — generic_string() 은 ANSI 코드 페이지에 없는 글자 (영문 Windows 의 한글) 에서 던진다
std::string relativeUtf8(const fs::path& p, const fs::path& root) {
    const std::u8string s = fs::relative(p, root).generic_u8string();
    return {s.begin(), s.end()};
}

void compareTrees(const fs::path& a, const fs::path& b) {
    std::vector<std::string> left;
    std::vector<std::string> right;
    for (auto& e : fs::recursive_directory_iterator(a)) {
        left.push_back(relativeUtf8(e.path(), a));
    }
    for (auto& e : fs::recursive_directory_iterator(b)) {
        right.push_back(relativeUtf8(e.path(), b));
    }
    std::ranges::sort(left);
    std::ranges::sort(right);
    REQUIRE(left == right);
    for (const auto& rel : left) {
        if (fs::is_regular_file(a / fs::path(std::u8string(rel.begin(), rel.end())))) {
            INFO(rel);
            const fs::path name(std::u8string(rel.begin(), rel.end()));
            CHECK(loadFile(a / name) == loadFile(b / name));
        }
    }
}

} // namespace

TEST_CASE("디렉터리 왕복 — 모든 형식 (파일 · 빈 파일 · 빈 디렉터리 · UTF-8 이름)") {
    TempDir tmp;
    makeTree(tmp / "src");
    for (auto fmt : kAllFormats) {
        INFO(formatName(fmt));
        const fs::path archive = tmp / (std::string("pkg.") + std::string(formatName(fmt)));
        {
            auto w = ArchiveWriter::create(archive, fmt);
            REQUIRE(w);
            REQUIRE(w->addDirectory(tmp / "src", ""));
            auto sum = w->finish();
            REQUIRE(sum);
            CHECK(sum->entryCount == 10);
            CHECK(sum->archiveSize == fs::file_size(archive));
        }
        auto r = ArchiveReader::open(archive);
        REQUIRE(r);
        CHECK(r->format() == fmt);
        CHECK(r->verify()->ok());
        const fs::path out = tmp / (std::string("out-") + std::string(formatName(fmt)));
        auto s = r->extractAll(out);
        REQUIRE(s);
        CHECK(s->filesWritten == 5);
        compareTrees(tmp / "src", out);
    }
}

TEST_CASE("addFile · addDirectory 접두사 · 하위 폴더 비재귀") {
    TempDir tmp;
    makeTree(tmp / "src");
    const fs::path archive = tmp / "a.zip";
    auto w = ArchiveWriter::create(archive, ArchiveFormat::Zip);
    REQUIRE(w);
    REQUIRE(w->addFile(tmp / "src/README.md"));
    REQUIRE(w->addFile(tmp / "src/README.md", "docs/readme.md"));
    REQUIRE(w->addDirectory(tmp / "src/assets", "data", false));
    REQUIRE(w->finish());
    auto r = ArchiveReader::open(archive);
    REQUIRE(r);
    CHECK(r->exists("README.md"));
    CHECK(r->exists("docs/readme.md"));
    CHECK(r->exists("data/empty.bin"));
    CHECK(r->isDirectory("data/textures"));
    CHECK_FALSE(r->exists("data/textures/player.png"));
    CHECK(r->list("data").size() == 5);  // empty.bin · emptydir · text · textures · 한글 (바로 아래만)
    CHECK(r->search("*.md").size() == 2);
}

TEST_CASE("메모리 아카이브 — 생성 · 열기 · 읽기 (소유 · 빌림)") {
    auto data = makeArchive(ArchiveFormat::Zip, {{"a/b.txt", bytes("B")}, {"c/", {}}});
    REQUIRE_FALSE(data.empty());
    {
        auto borrowed = ArchiveReader::openMemory(ConstByteSpan(data));
        REQUIRE(borrowed);
        CHECK(*borrowed->readEntry("a/b.txt") == bytes("B"));
        CHECK(borrowed->isDirectory("c"));
    }
    auto owned = ArchiveReader::openMemory(std::move(data));
    REQUIRE(owned);
    Bytes buf(16);
    auto n = owned->readEntryInto("a/b.txt", buf);
    REQUIRE(n);
    CHECK(*n == 1);
    Bytes tiny(0);
    auto none = owned->readEntryInto("a/b.txt", tiny);
    REQUIRE_FALSE(none);
    CHECK(codeOf(none) == ErrorCode::BufferTooSmall);
}

TEST_CASE("스트리밍 — EntryReadStream 조각 읽기 · EntryWriteStream") {
    MemoryOutput out;
    auto w = ArchiveWriter::create(out, ArchiveFormat::Zip);
    REQUIRE(w);
    const Bytes big = randomBytes(3 * kMiB + 17, 99);
    {
        auto s = w->openEntry("chunks.bin");
        REQUIRE(s);
        CHECK_FALSE(w->addBuffer("other", bytes("x"))); // 엔트리가 열려 있는 동안 InvalidState
        for (size_t i = 0; i < big.size(); i += 65537) {
            REQUIRE((*s)->write(ConstByteSpan(big).subspan(i, std::min<size_t>(65537, big.size() - i))));
        }
        REQUIRE((*s)->close());
    }
    REQUIRE(w->finish());
    auto r = ArchiveReader::openMemory(out.data());
    REQUIRE(r);
    auto in = r->openEntry("chunks.bin");
    REQUIRE(in);
    Bytes got;
    std::byte tmp[1000];
    for (;;) {
        auto n = (*in)->read(tmp);
        REQUIRE(n);
        if (*n == 0) {
            break;
        }
        got.insert(got.end(), tmp, tmp + *n);
    }
    CHECK(got == big);
    CHECK((*in)->bytesRead() == big.size());
    CHECK((*in)->remaining() == 0u);
}

TEST_CASE("EntryWriteStream 을 닫지 않으면 writer 는 실패 상태가 된다") {
    MemoryOutput out;
    auto w = ArchiveWriter::create(out, ArchiveFormat::Tar);
    REQUIRE(w);
    {
        auto s = w->openEntry("unfinished.bin");
        REQUIRE(s);
        REQUIRE((*s)->write(bytes("partial")));
    }
    auto f = w->finish();
    REQUIRE_FALSE(f);
    CHECK(codeOf(f) == ErrorCode::InvalidState);
}

TEST_CASE("ArchiveStreamReader — 비탐색 입력에서 순차 읽기 · 추출") {
    struct OneByteAtATime final : InputStream {
        explicit OneByteAtATime(const Bytes& b) : data(b) {}
        Result<usize> read(ByteSpan out) override {
            if (pos >= data.size() || out.empty()) return usize{0};
            out[0] = data[pos++];
            return usize{1};
        }
        const Bytes& data;
        size_t pos = 0;
    };
    TempDir tmp;
    for (auto fmt : {ArchiveFormat::Tar, ArchiveFormat::TarGzip, ArchiveFormat::TarZstd, ArchiveFormat::TarLz4}) {
        INFO(formatName(fmt));
        auto data = makeArchive(fmt, {{"d/", {}}, {"d/1.txt", bytes("one")}, {"2.bin", randomBytes(20000)}});
        OneByteAtATime in(data);
        auto r = ArchiveStreamReader::open(in);
        REQUIRE(r);
        CHECK(r->format() == fmt);
        std::vector<std::string> names;
        for (;;) {
            auto e = r->next();
            REQUIRE(e);
            if (!*e) break;
            names.push_back((*e)->path);
            if ((*e)->path == "d/1.txt") {
                CHECK(*readAll(r->entryData(), 100) == bytes("one"));
            }
        }
        CHECK(names == std::vector<std::string>{"d", "d/1.txt", "2.bin"});

        OneByteAtATime in2(data);
        auto r2 = ArchiveStreamReader::open(in2);
        REQUIRE(r2);
        const fs::path out = tmp / std::string(formatName(fmt));
        auto s = r2->extractAll(out);
        REQUIRE(s);
        CHECK(loadFile(out / "2.bin") == randomBytes(20000));
    }
    auto zip = makeArchive(ArchiveFormat::Zip, {{"a", bytes("a")}});
    MemoryInput zin(zip);
    auto rz = ArchiveStreamReader::open(zin);
    REQUIRE(rz);
    CHECK(rz->format() == ArchiveFormat::Zip);
    auto e = rz->next();
    REQUIRE(e);
    REQUIRE(*e != nullptr);
    CHECK((*e)->path == "a");
}

TEST_CASE("결정론적 패키징 — 같은 입력이면 같은 바이트") {
    TempDir tmp;
    makeTree(tmp / "src");
    for (auto fmt : kAllFormats) {
        INFO(formatName(fmt));
        WriterOptions wo;
        wo.deterministic = true;
        auto build = [&](const fs::path& p) {
            auto w = ArchiveWriter::create(p, fmt, wo);
            REQUIRE(w);
            REQUIRE(w->addDirectory(tmp / "src", "pkg"));
            REQUIRE(w->addBuffer("extra.txt", bytes("x")));
            REQUIRE(w->finish());
        };
        build(tmp / "one");
        fs::last_write_time(tmp / "src/README.md", fs::last_write_time(tmp / "src/README.md") + std::chrono::hours(5));
        build(tmp / "two");
        CHECK(loadFile(tmp / "one") == loadFile(tmp / "two"));
        {
            auto r = ArchiveReader::open(tmp / "one");
            REQUIRE(r);
            CHECK(r->find("pkg/README.md")->modifiedTime == wo.fixedTimestamp);
        }
        fs::remove(tmp / "one");
        fs::remove(tmp / "two");
    }
}

TEST_CASE("writer — 실패 · abort · 소멸 시 임시 파일을 남기지 않고 대상도 만들지 않는다") {
    TempDir tmp;
    auto countFiles = [&] {
        return std::distance(fs::directory_iterator(tmp.path()), fs::directory_iterator());
    };
    {
        auto w = ArchiveWriter::create(tmp / "a.zip", ArchiveFormat::Zip);
        REQUIRE(w);
        REQUIRE(w->addBuffer("x", bytes("x")));
        CHECK(countFiles() == 1); // 임시 파일
    }
    CHECK(countFiles() == 0);
    {
        auto w = ArchiveWriter::create(tmp / "b.tar.gz", ArchiveFormat::TarGzip);
        REQUIRE(w);
        CHECK_FALSE(w->addFile(tmp / "does-not-exist"));
        w->abort();
        CHECK_FALSE(w->finish());
    }
    CHECK(countFiles() == 0);
    // 이미 있는 대상: 기본 거부, overwrite 면 원자적 교체
    writeFile(tmp / "c.zip", "old");
    auto rej = ArchiveWriter::create(tmp / "c.zip", ArchiveFormat::Zip);
    REQUIRE_FALSE(rej);
    CHECK(codeOf(rej) == ErrorCode::AlreadyExists);
    WriterOptions wo;
    wo.overwrite = true;
    auto w = ArchiveWriter::create(tmp / "c.zip", ArchiveFormat::Zip, wo);
    REQUIRE(w);
    REQUIRE(w->addBuffer("new", bytes("n")));
    REQUIRE(w->finish());
    CHECK(ArchiveReader::open(tmp / "c.zip")->exists("new"));
    CHECK(countFiles() == 1);
}

TEST_CASE("writer — 경로 검증 · 중복 · 파일/디렉터리 충돌") {
    MemoryOutput out;
    auto w = ArchiveWriter::create(out, ArchiveFormat::Zip);
    REQUIRE(w);
    CHECK(codeOf(w->addBuffer("../evil", bytes("x"))) == ErrorCode::UnsafePath);
    CHECK(codeOf(w->addBuffer("/abs", bytes("x"))) == ErrorCode::UnsafePath);
    CHECK(codeOf(w->addBuffer("con.txt", bytes("x"))) == ErrorCode::UnsafePath);
    REQUIRE(w->addBuffer("a/b", bytes("x")));
    CHECK(codeOf(w->addBuffer("a/b", bytes("x"))) == ErrorCode::DuplicateEntry);
    CHECK(codeOf(w->addBuffer("a", bytes("x"))) == ErrorCode::DuplicateEntry);
    CHECK(codeOf(w->addBuffer("a/b/c", bytes("x"))) == ErrorCode::DuplicateEntry);
    REQUIRE(w->addDirectoryEntry("a"));
    REQUIRE(w->finish());
    CHECK(w->entryCount() == 2);
}

TEST_CASE("취소 · 진행률") {
    TempDir tmp;
    auto data = makeArchive(ArchiveFormat::Zip, {{"a", compressibleBytes(1000)}, {"b", compressibleBytes(1000)}});
    auto r = ArchiveReader::openMemory(data);
    REQUIRE(r);
    CancellationToken token;
    token.cancel();
    ExtractOptions eo;
    eo.cancel = &token;
    auto s = r->extractAll(tmp / "out", eo);
    REQUIRE_FALSE(s);
    CHECK(codeOf(s) == ErrorCode::Cancelled);

    ExtractOptions p;
    u64 calls = 0;
    p.progress = [&](const Progress& pr) {
        ++calls;
        CHECK(pr.entriesTotal == 2);
        return pr.entriesDone < 1; // 두 번째 엔트리에서 멈춘다
    };
    auto s2 = r->extractAll(tmp / "out2", p);
    REQUIRE_FALSE(s2);
    CHECK(codeOf(s2) == ErrorCode::Cancelled);
    CHECK(calls == 2);
    CHECK(fs::exists(tmp / "out2/a"));
    CHECK_FALSE(fs::exists(tmp / "out2/b"));

    VerifyOptions vo;
    vo.cancel = &token;
    CHECK(codeOf(r->verify(vo)) == ErrorCode::Cancelled);
}

TEST_CASE("중첩 아카이브 — openNested 와 깊이 제한") {
    auto inner = makeArchive(ArchiveFormat::Tar, {{"deep.txt", bytes("deep")}});
    auto outer = makeArchive(ArchiveFormat::Zip, {{"inner.tar", inner}});
    auto r = ArchiveReader::openMemory(outer);
    REQUIRE(r);
    auto n = r->openNested("inner.tar");
    REQUIRE(n);
    CHECK(n->nestingDepth() == 1);
    CHECK(*n->readEntry("deep.txt") == bytes("deep"));
    ArchiveOptions noNesting;
    noNesting.limits.maxNestingDepth = 0;
    auto r0 = ArchiveReader::openMemory(outer, noNesting);
    REQUIRE(r0);
    CHECK(codeOf(r0->openNested("inner.tar")) == ErrorCode::LimitExceeded);
}

TEST_CASE("동시 읽기 — 하나의 reader · VFS 를 여러 스레드에서 (파일 · 메모리, ZIP · TAR.ZST)") {
    TempDir tmp;
    std::vector<std::pair<std::string, Bytes>> files;
    for (int i = 0; i < 64; ++i) {
        files.emplace_back("f/" + std::to_string(i) + ".bin", compressibleBytes(20000 + static_cast<usize>(i) * 97));
    }
    for (auto format : {ArchiveFormat::Zip, ArchiveFormat::TarZstd}) {
        CAPTURE(formatName(format));
        const Bytes archive = makeArchive(format, files);
        REQUIRE_FALSE(archive.empty());
        const auto path = tmp / ("concurrent." + std::string(formatName(format)));
        writeFile(path, archive);
        auto fromFile = ArchiveReader::open(path);
        auto fromMemory = ArchiveReader::openMemory(ConstByteSpan(archive));
        REQUIRE(fromFile);
        REQUIRE(fromMemory);
        auto vfs = ArchiveFileSystem::mount(path);
        REQUIRE(vfs);
        std::atomic<int> failures{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 8; ++t) {
            threads.emplace_back([&, t] {
                for (int round = 0; round < 4; ++round) {
                    for (int i = t; i < 64; i += 3) {
                        const auto& [name, expected] = files[static_cast<usize>(i)];
                        auto a = fromFile->readEntry(name);
                        auto b = fromMemory->readEntry(name);
                        auto c = (*vfs)->readFile(name);
                        if (!a || *a != expected || !b || *b != expected || !c || *c != expected) {
                            ++failures;
                        }
                    }
                }
            });
        }
        for (auto& th : threads) {
            th.join();
        }
        CHECK(failures.load() == 0);
    }
}
