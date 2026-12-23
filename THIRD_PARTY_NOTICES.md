# Third-Party Notices

Archivoryta 0.1.0 itself contains **no third-party source code**. It links against the following SDKs, which are
distributed as separate binary packages (pinned by version and SHA-256 in `archivoryta.lock.json`):

| SDK | Version | License | Used for | Linked into |
|---|---|---|---|---|
| Axiontela | 0.3.0 | MIT | Base (Error/Result interop), Text, Utility (SHA-256, SemVer), IO | library (consumer links the Axiontela package) |
| Compressoryta | 0.1.0 | MIT | Deflate, gzip, Zstandard, LZ4 Frame, CRC32 | library (consumer links the Compressoryta package) |
| Serivexa | 0.2.0 | MIT | JSON for `PackageManifest` and CLI `--json` (optional feature `ARCHIVORYTA_ENABLE_PACKAGE`) | library (consumer links the Serivexa package) |

Compressoryta 0.1.0 compiles the following libraries into its own library. Any binary that contains Archivoryta
(for example the `archivoryta` CLI in the binary package, or your application linking the static libraries)
therefore also contains them in binary form, and their notices must be reproduced. The license texts ship in the
Compressoryta package (`licenses/`):

| Library | Version | Upstream | License |
|---|---|---|---|
| LZ4 | 1.11.1 | https://github.com/lz4/lz4 | BSD-2-Clause |
| Zstandard | 1.6.0 | https://github.com/facebook/zstd | BSD-3-Clause (used under BSD-3-Clause) |
| zlib | 1.4 | https://github.com/madler/zlib | Zlib |
| xxHash | 0.8.4 | https://github.com/Cyan4973/xxHash | BSD-2-Clause |

The versions in this table are those recorded by the Compressoryta 0.1.0 package (`licenses/dependencies.json`).

Test-only (not part of any binary package):

| Library | Version | License | Location |
|---|---|---|---|
| doctest | 2.5.3 | MIT | `tests/third_party/doctest/` (LICENSE.txt alongside) |
