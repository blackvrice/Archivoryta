#include <doctest/doctest.h>

#include <archivoryta/Archivoryta.hpp>

#include <filesystem>
#include <string>

using namespace archivoryta;

namespace {
ConstByteSpan strBytes(std::string_view s) noexcept {
    return {reinterpret_cast<const std::byte*>(s.data()), s.size()};
}
} // namespace

TEST_CASE("Archivoryta v0.2: ArchiveEditor add, upsert, remove, and atomic commit") {
    const auto dir = std::filesystem::temp_directory_path() / "archivoryta_v02_editor_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto zipPath = dir / "sample.zip";

    // 1. 초기 아카이브 생성
    {
        auto w = ArchiveWriter::create(zipPath, ArchiveFormat::Zip);
        REQUIRE(w.has_value());
        REQUIRE(w->addBuffer("a.txt", strBytes("alpha-v1")).has_value());
        REQUIRE(w->addBuffer("b.txt", strBytes("beta-v1")).has_value());
        REQUIRE(w->finish().has_value());
    }

    // 2. ArchiveEditor 로 a.txt 교체, b.txt 삭제, c.txt 추가 후 원본에 원자적 커밋
    {
        auto ed = ArchiveEditor::open(zipPath);
        REQUIRE(ed.has_value());
        REQUIRE(ed->upsertBuffer("a.txt", strBytes("alpha-v2")).has_value());
        REQUIRE(ed->remove("b.txt").has_value());
        REQUIRE(ed->addBuffer("c.txt", strBytes("gamma-v1")).has_value());
        auto sum = ed->commit();
        REQUIRE(sum.has_value());
    }

    // 3. 결과 검증
    {
        auto r = ArchiveReader::open(zipPath);
        REQUIRE(r.has_value());
        CHECK(r->exists("a.txt"));
        CHECK_FALSE(r->exists("b.txt"));
        CHECK(r->exists("c.txt"));
        auto aBytes = r->readEntry("a.txt");
        REQUIRE(aBytes.has_value());
        CHECK(std::string(reinterpret_cast<const char*>(aBytes->data()), aBytes->size()) == "alpha-v2");
        auto cBytes = r->readEntry("c.txt");
        REQUIRE(cBytes.has_value());
        CHECK(std::string(reinterpret_cast<const char*>(cBytes->data()), cBytes->size()) == "gamma-v1");
    }

    std::filesystem::remove_all(dir);
}

TEST_CASE("Archivoryta v0.2: ArchiveStreamReader sequential ZIP stream reading") {
    MemoryOutput memOut;
    {
        auto w = ArchiveWriter::create(memOut, ArchiveFormat::Zip);
        REQUIRE(w.has_value());
        REQUIRE(w->addBuffer("dir/one.txt", strBytes("hello zip stream 1")).has_value());
        REQUIRE(w->addBuffer("dir/two.txt", strBytes("hello zip stream 2")).has_value());
        REQUIRE(w->finish().has_value());
    }

    MemoryInput memIn(memOut.data());
    auto sr = ArchiveStreamReader::open(memIn);
    REQUIRE(sr.has_value());
    CHECK(sr->format() == ArchiveFormat::Zip);

    usize count = 0;
    while (auto e = sr->next()) {
        if (!*e) break;
        ++count;
        auto data = readAll(sr->entryData(), 1024 * 1024);
        REQUIRE(data.has_value());
        const std::string text(reinterpret_cast<const char*>(data->data()), data->size());
        if ((*e)->path == "dir/one.txt") CHECK(text == "hello zip stream 1");
        if ((*e)->path == "dir/two.txt") CHECK(text == "hello zip stream 2");
    }
    CHECK(count == 2u);
}
