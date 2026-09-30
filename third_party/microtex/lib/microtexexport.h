#ifndef MICROTEX_MICROTEXEXPORT_H
#define MICROTEX_MICROTEXEXPORT_H

#ifdef _MSC_VER
#include "vcruntime.h"
#endif

// SynapSYS: built as a static library, so nothing is imported or exported.
#if defined(MICROTEX_STATIC)
#   define MICROTEX_EXPORT
// msvc
#elif defined(_MSC_VER)
#   if defined(MICROTEX_LIBRARY)
#       define MICROTEX_EXPORT __declspec(dllexport)
#   else
#       define MICROTEX_EXPORT __declspec(dllimport)
#   endif
// gnuc and clang
#elif defined(__GNUC__) || defined(__GNUG__) || defined(__clang__)
#   define MICROTEX_EXPORT __attribute((visibility("default")))
// otherwise...
#else
#   define MICROTEX_EXPORT
#endif

// emscripten
#if defined(__EMSCRIPTEN__)
#   include <emscripten.h>
#   define MICROTEX_CAPI EMSCRIPTEN_KEEPALIVE
#else
#   define MICROTEX_CAPI MICROTEX_EXPORT
#endif

#endif //MICROTEX_MICROTEXEXPORT_H
