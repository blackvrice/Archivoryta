#include <archivoryta/core/Error.hpp>

#include <array>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace {
constexpr std::array<std::string_view, 22> kNames = {
    "Ok",
    "Unknown",
    "InvalidArgument",
    "InvalidState",
    "NotFound",
    "AlreadyExists",
    "IoError",
    "PermissionDenied",
    "UnsupportedFormat",
    "UnsupportedFeature",
    "CorruptedArchive",
    "TruncatedArchive",
    "ChecksumMismatch",
    "LimitExceeded",
    "UnsafePath",
    "DuplicateEntry",
    "EncodingError",
    "OutOfMemory",
    "Cancelled",
    "CompressionError",
    "BufferTooSmall",
    "InternalError",
};
static_assert(kNames.size() == static_cast<usize>(kLastErrorCode) + 1);
} // namespace

std::string_view errorCodeName(ErrorCode code) noexcept {
    const auto i = static_cast<usize>(code);
    return i < kNames.size() ? kNames[i] : std::string_view("Unknown");
}

axiontela::ErrorCode toAxiontelaCode(ErrorCode code) noexcept {
    using A = axiontela::ErrorCode;
    switch (code) {
    case ErrorCode::InvalidArgument: return A::InvalidArgument;
    case ErrorCode::InvalidState: return A::InvalidArgument;
    case ErrorCode::NotFound: return A::NotFound;
    case ErrorCode::AlreadyExists: return A::AlreadyExists;
    case ErrorCode::DuplicateEntry: return A::AlreadyExists;
    case ErrorCode::IoError: return A::IoError;
    case ErrorCode::PermissionDenied: return A::PermissionDenied;
    case ErrorCode::UnsupportedFormat: return A::Unsupported;
    case ErrorCode::UnsupportedFeature: return A::Unsupported;
    case ErrorCode::CorruptedArchive: return A::ParseError;
    case ErrorCode::TruncatedArchive: return A::ParseError;
    case ErrorCode::EncodingError: return A::ParseError;
    case ErrorCode::ChecksumMismatch: return A::ValidationFailed;
    case ErrorCode::UnsafePath: return A::ValidationFailed;
    case ErrorCode::LimitExceeded: return A::OutOfRange;
    case ErrorCode::BufferTooSmall: return A::OutOfRange;
    case ErrorCode::OutOfMemory: return A::OutOfMemory;
    case ErrorCode::Cancelled: return A::Cancelled;
    case ErrorCode::CompressionError: return A::ParseError;
    default: return A::Unknown;
    }
}

std::string Error::describe() const {
    std::string s(errorCodeName(code));
    if (!message.empty()) {
        s += ": ";
        s += message;
    }
    if (!context.empty()) {
        s += " [";
        s += context;
        s += ']';
    }
    if (systemCode != 0) {
        s += " (system ";
        s += std::to_string(systemCode);
        s += ')';
    }
    return s;
}

axiontela::Error Error::toAxiontelaError() const {
    axiontela::Error e;
    e.code = toAxiontelaCode(code);
    e.message = std::string(errorCodeName(code)) + ": " + message;
    e.context = context;
    e.systemCode = systemCode;
    return e;
}

Error fromAxiontelaError(const axiontela::Error& error) {
    using A = axiontela::ErrorCode;
    ErrorCode code = ErrorCode::IoError;
    switch (error.code) {
    case A::InvalidArgument: code = ErrorCode::InvalidArgument; break;
    case A::NotFound: code = ErrorCode::NotFound; break;
    case A::AlreadyExists: code = ErrorCode::AlreadyExists; break;
    case A::PermissionDenied: code = ErrorCode::PermissionDenied; break;
    case A::Cancelled: code = ErrorCode::Cancelled; break;
    case A::OutOfMemory: code = ErrorCode::OutOfMemory; break;
    case A::Unsupported: code = ErrorCode::UnsupportedFeature; break;
    case A::OutOfRange: code = ErrorCode::LimitExceeded; break;
    default: code = ErrorCode::IoError; break;
    }
    return Error{code, error.message, error.context, error.systemCode};
}

} // namespace archivoryta
