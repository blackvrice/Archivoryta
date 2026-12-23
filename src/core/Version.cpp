#include <archivoryta/core/VersionInfo.hpp>

#include <axiontela/base/Version.hpp>
#include <compressoryta/core/VersionInfo.hpp>
#if ARCHIVORYTA_HAS_PACKAGE
#include <serivexa/base/Version.hpp>
#endif

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

VersionInfo versionInfo() noexcept {
    VersionInfo v;
    v.major = ARCHIVORYTA_VERSION_MAJOR;
    v.minor = ARCHIVORYTA_VERSION_MINOR;
    v.patch = ARCHIVORYTA_VERSION_PATCH;
    v.version = ARCHIVORYTA_VERSION_STRING;
    v.gitCommit = ARCHIVORYTA_GIT_COMMIT;
    v.cAbiVersion = ARCHIVORYTA_C_ABI_VERSION;
    v.axiontelaVersion = AXIONTELA_VERSION_STRING;
    v.compressorytaVersion = compressoryta::libraryVersion().string;
#if ARCHIVORYTA_HAS_PACKAGE
    v.serivexaVersion = SERIVEXA_VERSION_STRING;
    v.packageSupport = true;
#endif
    return v;
}

} // namespace archivoryta
