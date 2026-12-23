// 읽기 전용 Archive FileSystem — 마운트할 때 불변 트리를 만들고 데이터는 ArchiveReader 로 읽는다.
#include <archivoryta/vfs/ArchiveFileSystem.hpp>

#include <algorithm>
#include <map>

#include "core/Internal.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

struct ArchiveFileSystem::Impl {
    explicit Impl(ArchiveReader r) : reader(std::move(r)) {}
    ArchiveReader reader;
    struct Node {
        VirtualEntry entry;
        std::vector<std::string> children; // 자식 경로 (이름 순)
    };
    std::map<std::string, Node, std::less<>> nodes; // "" = 루트
    u64 files = 0;
    u64 directories = 0;

    Node& ensureDirectory(const std::string& path) {
        auto it = nodes.find(path);
        if (it != nodes.end()) {
            return it->second;
        }
        if (!path.empty()) {
            Node& parent = ensureDirectory(std::string(ArchivePath::parent(path)));
            parent.children.push_back(path);
        }
        Node n;
        n.entry.path = path;
        n.entry.name = std::string(ArchivePath::fileName(path));
        n.entry.isDirectory = true;
        n.entry.implicitDirectory = true;
        if (!path.empty()) {
            ++directories;
        }
        return nodes.emplace(path, std::move(n)).first->second;
    }

    void build() {
        ensureDirectory("");
        // reader 의 find 기준 (KeepLast 면 마지막 엔트리) 으로 트리를 만든다
        for (const ArchiveEntryInfo* e : reader.list("", true)) {
            if (e->path.empty()) {
                continue;
            }
            if (e->isDirectory()) {
                Node& n = ensureDirectory(e->path);
                n.entry.implicitDirectory = false;
                n.entry.modifiedTime = e->modifiedTime;
                n.entry.entry = e;
                continue;
            }
            Node& parent = ensureDirectory(std::string(ArchivePath::parent(e->path)));
            auto [it, inserted] = nodes.try_emplace(e->path);
            if (!inserted) {
                continue; // 디렉터리와 같은 이름 — reader 가 이미 거부했거나 KeepLast 로 묵인됨
            }
            parent.children.push_back(e->path);
            auto& v = it->second.entry;
            v.path = e->path;
            v.name = std::string(ArchivePath::fileName(e->path));
            v.size = e->uncompressedSize;
            v.modifiedTime = e->modifiedTime;
            v.entry = e;
            ++files;
        }
        for (auto& [path, node] : nodes) {
            std::ranges::sort(node.children);
        }
    }

    Result<std::string> normalize(std::string_view path) const {
        if (path.empty() || path == "/" || path == ".") {
            return std::string{};
        }
        PathPolicy p;
        p.portableNames = false;
        p.maxPathLength = kUnlimited;
        p.maxPathDepth = kUnlimited;
        auto n = ArchivePath::normalize(path, p);
        if (!n) {
            if (n.error().code == ErrorCode::UnsafePath) {
                // "./" 처럼 루트로 줄어드는 경로는 루트, 그 밖 (.. · 절대 경로) 은 잘못된 질의
                std::string s(path);
                std::ranges::replace(s, '\\', '/');
                if (std::ranges::all_of(s, [](char c) { return c == '/' || c == '.'; }) &&
                    s.find("..") == std::string::npos) {
                    return std::string{};
                }
                return makeError(ErrorCode::InvalidArgument, "path escapes the archive root", std::string(path));
            }
            return std::unexpected(n.error());
        }
        return std::move(*n);
    }

    const Node* lookup(std::string_view path) const {
        auto n = normalize(path);
        if (!n) {
            return nullptr;
        }
        auto it = nodes.find(*n);
        return it == nodes.end() ? nullptr : &it->second;
    }

    Result<const Node*> require(std::string_view path) const {
        auto n = normalize(path);
        if (!n) {
            return std::unexpected(n.error());
        }
        auto it = nodes.find(*n);
        if (it == nodes.end()) {
            return makeError(ErrorCode::NotFound, "no such file or directory", std::string(path));
        }
        return &it->second;
    }

    void collect(const Node& dir, bool recursive, std::vector<VirtualEntry>& out) const {
        for (const auto& child : dir.children) {
            const Node& c = nodes.at(child);
            out.push_back(c.entry);
            if (recursive && c.entry.isDirectory) {
                collect(c, true, out);
            }
        }
    }
};

ArchiveFileSystem::ArchiveFileSystem(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
ArchiveFileSystem::~ArchiveFileSystem() = default;

Result<std::shared_ptr<ArchiveFileSystem>> ArchiveFileSystem::mount(const std::filesystem::path& archive,
                                                                    const ArchiveOptions& options) {
    auto r = ArchiveReader::open(archive, options);
    if (!r) {
        return std::unexpected(r.error());
    }
    return mount(std::move(*r));
}

Result<std::shared_ptr<ArchiveFileSystem>> ArchiveFileSystem::mount(ArchiveReader reader) {
    return detail::guard([&]() -> Result<std::shared_ptr<ArchiveFileSystem>> {
        auto impl = std::make_unique<Impl>(std::move(reader));
        impl->build();
        return std::shared_ptr<ArchiveFileSystem>(new ArchiveFileSystem(std::move(impl)));
    });
}

bool ArchiveFileSystem::exists(std::string_view path) const {
    return impl_->lookup(path) != nullptr;
}

bool ArchiveFileSystem::isDirectory(std::string_view path) const {
    const auto* n = impl_->lookup(path);
    return n && n->entry.isDirectory;
}

bool ArchiveFileSystem::isFile(std::string_view path) const {
    const auto* n = impl_->lookup(path);
    return n && n->entry.entry && n->entry.entry->isFile();
}

Result<VirtualEntry> ArchiveFileSystem::stat(std::string_view path) const {
    auto n = impl_->require(path);
    if (!n) {
        return std::unexpected(n.error());
    }
    return (*n)->entry;
}

Result<std::vector<std::byte>> ArchiveFileSystem::readFile(std::string_view path) const {
    auto f = openFile(path);
    if (!f) {
        return std::unexpected(f.error());
    }
    const auto& limits = impl_->reader.options().limits;
    if ((*f)->size() > limits.maxMemoryUsage) {
        return makeError(ErrorCode::LimitExceeded, "file larger than maxMemoryUsage", std::string(path));
    }
    return readAll(**f, std::min(limits.maxMemoryUsage, limits.maxEntrySize));
}

Result<std::unique_ptr<VirtualFile>> ArchiveFileSystem::openFile(std::string_view path) const {
    auto n = impl_->require(path);
    if (!n) {
        return std::unexpected(n.error());
    }
    const auto& e = (*n)->entry;
    if (e.isDirectory) {
        return makeError(ErrorCode::InvalidArgument, "path is a directory", std::string(path));
    }
    auto s = impl_->reader.openEntry(*e.entry);
    if (!s) {
        return std::unexpected(s.error());
    }
    return std::make_unique<VirtualFile>(std::move(*s));
}

Result<std::unique_ptr<InputStream>> ArchiveFileSystem::openStream(std::string_view path) const {
    auto f = openFile(path);
    if (!f) {
        return std::unexpected(f.error());
    }
    return std::unique_ptr<InputStream>(std::move(*f));
}

Result<std::vector<VirtualEntry>> ArchiveFileSystem::enumerate(std::string_view directory, bool recursive) const {
    auto n = impl_->require(directory);
    if (!n) {
        return std::unexpected(n.error());
    }
    if (!(*n)->entry.isDirectory) {
        return makeError(ErrorCode::InvalidArgument, "path is not a directory", std::string(directory));
    }
    std::vector<VirtualEntry> out;
    impl_->collect(**n, recursive, out);
    return out;
}

Result<VirtualDirectory> ArchiveFileSystem::openDirectory(std::string_view directory) const {
    auto children = enumerate(directory, false);
    if (!children) {
        return std::unexpected(children.error());
    }
    VirtualDirectory d;
    d.self = (*impl_->require(directory))->entry;
    d.children = std::move(*children);
    return d;
}

const ArchiveReader& ArchiveFileSystem::reader() const noexcept {
    return impl_->reader;
}

u64 ArchiveFileSystem::fileCount() const noexcept {
    return impl_->files;
}

u64 ArchiveFileSystem::directoryCount() const noexcept {
    return impl_->directories;
}

} // namespace archivoryta
