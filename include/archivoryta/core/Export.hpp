#pragma once
// 공개 심볼 내보내기 매크로.
//
// 정적 라이브러리: 비어 있다. 공유 라이브러리 (ARCHIVORYTA_SHARED, CMake 타깃이 자동으로 정의):
//   Windows — 라이브러리 빌드 중 dllexport, 소비자 dllimport
//   그 밖   — visibility("default") (라이브러리는 -fvisibility=hidden 으로 빌드된다)

#include <archivoryta/core/Version.hpp>

#if defined(ARCHIVORYTA_SHARED)
#  if defined(_WIN32)
#    if defined(ARCHIVORYTA_BUILDING)
#      define ARCHIVORYTA_API __declspec(dllexport)
#    else
#      define ARCHIVORYTA_API __declspec(dllimport)
#    endif
#  else
#    define ARCHIVORYTA_API __attribute__((visibility("default")))
#  endif
#else
#  define ARCHIVORYTA_API
#endif
