#ifndef ARCX_EXPORT_H
#define ARCX_EXPORT_H

/*
 * ARCX P1-01A Build Infrastructure Export Header.
 * NOTICE: Public C API is UNFROZEN (0.1.0-dev build skeleton only).
 */

#if defined(ARCX_STATIC)
#  define ARCX_API
#elif defined(_WIN32) || defined(__CYGWIN__)
#  if defined(ARCX_BUILDING_DLL)
#    define ARCX_API __declspec(dllexport)
#  else
#    define ARCX_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) && (__GNUC__ >= 4)
#  define ARCX_API __attribute__((visibility("default")))
#else
#  define ARCX_API
#endif

#if defined(_WIN32) && !defined(ARCX_CALL)
#  define ARCX_CALL __cdecl
#else
#  define ARCX_CALL
#endif

#endif /* ARCX_EXPORT_H */
