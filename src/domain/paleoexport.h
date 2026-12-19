// 层：数据
#pragma once

#if defined(_WIN32) || defined(__CYGWIN__)
#  define PALEO_DECL_EXPORT __declspec(dllexport)
#  define PALEO_DECL_IMPORT __declspec(dllimport)
#else
#  define PALEO_DECL_EXPORT __attribute__((visibility("default")))
#  define PALEO_DECL_IMPORT __attribute__((visibility("default")))
#endif

#if defined(PALEO_CORE_SHARED_BUILD)
#  if defined(PALEO_CORE_SDK_EXPORTS)
#    define PALEO_CORE_SDK_EXPORT PALEO_DECL_EXPORT
#  else
#    define PALEO_CORE_SDK_EXPORT PALEO_DECL_IMPORT
#  endif

#  if defined(PALEO_RUNTIME_EXPORTS)
#    define PALEO_RUNTIME_EXPORT PALEO_DECL_EXPORT
#  else
#    define PALEO_RUNTIME_EXPORT PALEO_DECL_IMPORT
#  endif

#  if defined(PALEO_DATA_GIS_EXPORTS)
#    define PALEO_DATA_GIS_EXPORT PALEO_DECL_EXPORT
#  else
#    define PALEO_DATA_GIS_EXPORT PALEO_DECL_IMPORT
#  endif

#  if defined(PALEO_UI_KIT_EXPORTS)
#    define PALEO_UI_KIT_EXPORT PALEO_DECL_EXPORT
#  else
#    define PALEO_UI_KIT_EXPORT PALEO_DECL_IMPORT
#  endif
#else
#  define PALEO_CORE_SDK_EXPORT
#  define PALEO_RUNTIME_EXPORT
#  define PALEO_DATA_GIS_EXPORT
#  define PALEO_UI_KIT_EXPORT
#endif
