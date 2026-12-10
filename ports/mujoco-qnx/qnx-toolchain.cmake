# CMake toolchain file for QNX SDP 8.0 (qcc 12.2). Used by ports/mujoco-qnx/build.sh.
#
# CMake 4.5.1 has native QNX support (CMAKE_SYSTEM_NAME QNX, compiler id QCC), so this file only
# names the compilers and the target variant; it adds no QNX behaviour of its own.
#
# Variants (qcc -V names, listed by `qcc -V`; checked against SDP 8.0 on 2026-12-09):
#   C   : gcc_ntox86_64        | gcc_ntoaarch64le
#   C++ : gcc_ntox86_64_cxx    | gcc_ntoaarch64le_cxx     (libc++, the default here)
#         gcc_ntox86_64_gpp    | gcc_ntoaarch64le_gpp     (libstdc++, kept as a fallback)
#
# Select with  -DWFS_QNX_ARCH=x86_64|aarch64le   -DWFS_QNX_CXXLIB=cxx|gpp
# The SDP environment must be sourced first (. ~/qnx800/qnxsdp-env.sh): QNX_HOST, QNX_TARGET.

if(NOT DEFINED ENV{QNX_HOST} OR NOT DEFINED ENV{QNX_TARGET})
  message(FATAL_ERROR "QNX_HOST / QNX_TARGET are not set. Source qnxsdp-env.sh from the SDP first.")
endif()

set(WFS_QNX_ARCH "x86_64" CACHE STRING "QNX target architecture: x86_64 or aarch64le")
set(WFS_QNX_CXXLIB "cxx" CACHE STRING "C++ library: cxx (libc++) or gpp (libstdc++)")

if(WFS_QNX_ARCH STREQUAL "x86_64")
  set(_wfs_variant gcc_ntox86_64)
  set(CMAKE_SYSTEM_PROCESSOR x86_64)
elseif(WFS_QNX_ARCH STREQUAL "aarch64le")
  set(_wfs_variant gcc_ntoaarch64le)
  set(CMAKE_SYSTEM_PROCESSOR aarch64)
else()
  message(FATAL_ERROR "WFS_QNX_ARCH must be x86_64 or aarch64le, got '${WFS_QNX_ARCH}'")
endif()
if(NOT WFS_QNX_CXXLIB MATCHES "^(cxx|gpp)$")
  message(FATAL_ERROR "WFS_QNX_CXXLIB must be cxx or gpp, got '${WFS_QNX_CXXLIB}'")
endif()

set(CMAKE_SYSTEM_NAME QNX)
set(CMAKE_SYSTEM_VERSION 8.0.0)

set(CMAKE_C_COMPILER "$ENV{QNX_HOST}/usr/bin/qcc")
set(CMAKE_C_COMPILER_TARGET ${_wfs_variant})
set(CMAKE_CXX_COMPILER "$ENV{QNX_HOST}/usr/bin/q++")
set(CMAKE_CXX_COMPILER_TARGET ${_wfs_variant}_${WFS_QNX_CXXLIB})

# MuJoCo forces strict -std=c11 / -std=c++20 (CMAKE_*_EXTENSIONS OFF). In strict mode the QNX
# headers hide POSIX (stat, dirent, dlopen...) unless a feature macro asks for it; qcc's default
# gnu mode would define it for us. _QNX_SOURCE is QNX's own "expose everything" macro
# (sys/platform.h), the same thing the non-strict default gives.
set(CMAKE_C_FLAGS_INIT "-D_QNX_SOURCE")
set(CMAKE_CXX_FLAGS_INIT "-D_QNX_SOURCE")

# Never pick up Linux host libraries or headers; programs (git, patch) still come from the host.
set(CMAKE_FIND_ROOT_PATH "$ENV{QNX_TARGET}" "$ENV{QNX_TARGET}/${WFS_QNX_ARCH}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# try_compile keeps its default (link an executable): qcc cross-links on the host, and a
# compile-only probe would wrongly accept linker flags that the QNX linker does not have
# (MuJoCo's MujocoLinkOptions.cmake probes -fuse-ld=gold that way).
