# SPDX-License-Identifier: Apache-2.0
#
# vcpkg's x64-windows triplet, as at the builtin-baseline in vcpkg.json, with one change: Embree
# and Slang are built in release only, and a debug build links their release libraries.
# vcpkg-configuration.json puts this directory before vcpkg's own triplets, so it is also the host
# triplet on Windows. docs/dependencies.md, "How the ports are built", says why.
#
# Any change here, or in post-portfile/, changes the ABI hash of the packages built with this
# triplet: Windows then rebuilds them, Embree taking about an hour.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_PROVIDED_FORTRAN ON)

# The same list as in x64-linux.cmake.
if(PORT MATCHES "^(embree|shader-slang)$")
    set(VCPKG_BUILD_TYPE release)
endif()

# Embree is the one release-only port a debug build links (Slang's slangc only runs at build
# time), so its DLL is copied to debug/bin, where vcpkg deploys a debug executable's DLLs from.
if(PORT STREQUAL "embree")
    set(VCPKG_POST_PORTFILE_INCLUDES "${CMAKE_CURRENT_LIST_DIR}/post-portfile/debug-dlls.cmake")
endif()
