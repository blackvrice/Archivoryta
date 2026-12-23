// TAR 쓰기 — USTAR 헤더 (긴 이름은 pax 'x' 헤더), 512 바이트 채움, 끝 0 블록 둘, 10240 바이트 레코드 채움.
#include <array>
#include <random>

#include "core/Internal.hpp"
#include "format/Backend.hpp"
#include "format/tar/TarHeader.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

namespace {

constexpr u64 kSpoolMemory = 8 * kMiB;

// 크기를 모르는 엔트리를 모은다 (메모리 → 넘치면 임시 파일)
class Spool {
public:
    ~Spool() { discard(); }

    Status write(ConstByteSpan data) {
        if (!file_ && memory_.size() + data.size() <= kSpoolMemory) {
            memory_.insert(memory_.end(), data.begin(), data.end());
            size_ += data.size();
            return {};
        }
        if (!file_) {
            std::error_code ec;
            auto dir = std::filesystem::temp_directory_path(ec);
            if (ec) {
                return std::unexpected(errorFromStd(ec, "no temporary directory for spooling"));
            }
            std::random_device rd;
            for (int attempt = 0; attempt < 16 && !file_; ++attempt) {
                const u64 r = (static_cast<u64>(rd()) << 32) ^ rd();
                path_ = dir / ("arct-spool-" + std::to_string(r) + ".tmp");
                auto f = FileOutput::open(path_, FileOutput::Mode::CreateNew);
                if (f) {
                    file_ = std::move(*f);
                } else if (f.error().code != ErrorCode::AlreadyExists) {
                    return std::unexpected(f.error());
                }
            }
            if (!file_) {
                return makeError(ErrorCode::IoError, "cannot create a spool file");
            }
            if (auto s = file_->write(memory_); !s) {
                return s;
            }
            memory_.clear();
            memory_.shrink_to_fit();
        }
        size_ += data.size();
        return file_->write(data);
    }

    [[nodiscard]] u64 size() const noexcept { return size_; }

    Status copyTo(OutputStream& out) {
        if (!file_) {
            return out.write(memory_);
        }
        if (auto s = file_->close(); !s) {
            return s;
        }
        auto in = FileInput::open(path_);
        if (!in) {
            return std::unexpected(in.error());
        }
        auto n = copyStream(**in, out);
        if (!n) {
            return std::unexpected(n.error());
        }
        return {};
    }

    void discard() noexcept {
        memory_.clear();
        size_ = 0;
        if (file_) {
            (void)file_->close();
            file_.reset();
            std::error_code ec;
            std::filesystem::remove(path_, ec);
        }
    }

private:
    std::vector<std::byte> memory_;
    std::unique_ptr<FileOutput> file_;
    std::filesystem::path path_;
    u64 size_ = 0;
};

class TarWriter final : public FormatWriter {
public:
    TarWriter(OutputStream& out, const WriterContext& ctx) noexcept : out_(out), ctx_(ctx) {}

    Status beginEntry(const PendingEntry& e) override {
        if (inEntry_) {
            return makeError(ErrorCode::InvalidState, "previous TAR entry not finished");
        }
        fields_ = TarWriteFields{};
        fields_.name = e.path;
        fields_.mode = e.permissions & 07777;
        fields_.mtime = e.modifiedTime;
        switch (e.type) {
        case EntryType::Directory:
            fields_.typeFlag = '5';
            fields_.name.push_back('/');
            break;
        case EntryType::Symlink:
            fields_.typeFlag = '2';
            fields_.linkName = e.linkTarget;
            break;
        case EntryType::Hardlink:
            fields_.typeFlag = '1';
            fields_.linkName = e.linkTarget;
            break;
        default:
            fields_.typeFlag = '0';
            break;
        }
        isFile_ = e.type == EntryType::File;
        written_ = 0;
        spooling_ = false;
        patchHeaderAt_.reset();
        expected_ = isFile_ ? e.size : std::optional<u64>(0);
        if (isFile_ && !expected_) {
            if (out_.seekable()) {
                // 크기 0 으로 헤더를 쓰고 끝에서 고친다
                if (auto s = writePax(); !s) {
                    return s;
                }
                patchHeaderAt_ = out_.position();
                if (auto s = writeHeader(0); !s) {
                    return s;
                }
            } else {
                spooling_ = true;
                spool_ = std::make_unique<Spool>();
            }
        } else {
            if (auto s = writePax(); !s) {
                return s;
            }
            if (auto s = writeHeader(expected_.value_or(0)); !s) {
                return s;
            }
        }
        inEntry_ = true;
        return {};
    }

    Status writeData(ConstByteSpan data) override {
        if (!inEntry_) {
            return makeError(ErrorCode::InvalidState, "no TAR entry open");
        }
        if (!isFile_ && !data.empty()) {
            return makeError(ErrorCode::InvalidArgument, "only file entries carry data");
        }
        if (expected_ && data.size() > *expected_ - written_) {
            return makeError(ErrorCode::InvalidArgument, "more data than the declared entry size", fields_.name);
        }
        written_ += data.size();
        return spooling_ ? spool_->write(data) : out_.write(data);
    }

    Status endEntry() override {
        if (!inEntry_) {
            return makeError(ErrorCode::InvalidState, "no TAR entry open");
        }
        inEntry_ = false;
        if (expected_ && written_ != *expected_) {
            return makeError(ErrorCode::InvalidArgument, "entry size differs from its size hint", fields_.name);
        }
        if (spooling_) {
            if (auto s = writePax(); !s) {
                return s;
            }
            if (auto s = writeHeader(written_); !s) {
                return s;
            }
            if (auto s = spool_->copyTo(out_); !s) {
                return s;
            }
            spool_.reset();
        } else if (patchHeaderAt_) {
            std::array<std::byte, kTarBlock> block{};
            fields_.size = written_;
            buildTarHeader(fields_, block.data());
            if (auto s = out_.writeAt(*patchHeaderAt_, block); !s) {
                return s;
            }
        }
        return pad(written_);
    }

    Status finish(std::string_view comment) override {
        (void)comment; // TAR 에는 아카이브 주석이 없다
        if (inEntry_) {
            return makeError(ErrorCode::InvalidState, "TAR entry still open");
        }
        std::array<std::byte, 2 * kTarBlock> zeros{};
        if (auto s = out_.write(zeros); !s) {
            return s;
        }
        const u64 rem = out_.position() % kTarRecord;
        if (rem != 0) {
            std::vector<std::byte> fill(static_cast<usize>(kTarRecord - rem));
            return out_.write(fill);
        }
        return {};
    }

private:
    Status writeHeader(u64 size) {
        std::array<std::byte, kTarBlock> block{};
        fields_.size = size;
        buildTarHeader(fields_, block.data());
        return out_.write(block);
    }

    // 이름이 USTAR 에 맞지 않으면 pax 확장 헤더
    Status writePax() {
        if (fitsUstar(fields_)) {
            return {};
        }
        // 필드마다 따로 판단한다 (비 ASCII 이거나 USTAR 필드에 들어가지 않으면 그 필드의 pax 레코드)
        std::string records;
        TarWriteFields nameOnly;
        nameOnly.name = fields_.name;
        if (!fitsUstar(nameOnly)) {
            records += paxRecord("path", fields_.name);
        }
        TarWriteFields linkOnly;
        linkOnly.name = "x";
        linkOnly.linkName = fields_.linkName;
        if (!fitsUstar(linkOnly)) {
            records += paxRecord("linkpath", fields_.linkName);
        }
        if (records.empty()) {
            return {};
        }
        TarWriteFields x;
        std::string base(fields_.name);
        while (!base.empty() && base.back() == '/') {
            base.pop_back();
        }
        const auto slash = base.rfind('/');
        x.name = "PaxHeaders/" + base.substr(slash == std::string::npos ? 0 : slash + 1);
        if (x.name.size() > 100) {
            x.name.resize(100);
        }
        for (char& c : x.name) { // 확장 헤더 자신의 이름은 ASCII 로 (읽는 쪽은 무시하지만 일부 도구가 검사한다)
            if (static_cast<unsigned char>(c) >= 0x80) {
                c = '_';
            }
        }
        x.typeFlag = 'x';
        x.mode = 0644;
        x.mtime = fields_.mtime;
        x.size = records.size();
        std::array<std::byte, kTarBlock> block{};
        buildTarHeader(x, block.data());
        if (auto s = out_.write(block); !s) {
            return s;
        }
        if (auto s = out_.write(asBytes(records)); !s) {
            return s;
        }
        return pad(records.size());
    }

    Status pad(u64 size) {
        const u64 rem = size % kTarBlock;
        if (rem == 0) {
            return {};
        }
        std::array<std::byte, kTarBlock> zeros{};
        return out_.write(ConstByteSpan(zeros.data(), static_cast<usize>(kTarBlock - rem)));
    }

    OutputStream& out_;
    WriterContext ctx_;
    TarWriteFields fields_;
    bool inEntry_ = false;
    bool isFile_ = false;
    bool spooling_ = false;
    u64 written_ = 0;
    std::optional<u64> expected_;
    std::optional<u64> patchHeaderAt_;
    std::unique_ptr<Spool> spool_;
};

} // namespace

Result<std::unique_ptr<FormatWriter>> makeTarWriter(OutputStream& out, const WriterContext& context) {
    return std::unique_ptr<FormatWriter>(new TarWriter(out, context));
}

} // namespace archivoryta::detail
