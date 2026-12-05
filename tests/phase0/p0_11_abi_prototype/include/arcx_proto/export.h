#ifndef ARCX_PROTO_EXPORT_H
#define ARCX_PROTO_EXPORT_H

/*
 * PHASE 0 ABI PROTOTYPE ONLY - NOT FINAL FROZEN PUBLIC API.
 * Mirrors planned include/arcx/export.h macro design for toolchain & ELF/DLL validation.
 */

#if defined(ARCX_PROTO_STATIC)
#  define ARCX_PROTO_API
#elif defined(_WIN32) || defined(__CYGWIN__)
#  if defined(ARCX_PROTO_BUILDING_DLL)
#    define ARCX_PROTO_API __declspec(dllexport)
#  else
#    define ARCX_PROTO_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) && (__GNUC__ >= 4)
#  define ARCX_PROTO_API __attribute__((visibility("default")))
#else
#  define ARCX_PROTO_API
#endif

#if defined(_WIN32) && !defined(ARCX_PROTO_CALL)
#  define ARCX_PROTO_CALL __cdecl
#else
#  define ARCX_PROTO_CALL
#endif

#endif /* ARCX_PROTO_EXPORT_H */
