# SPDX-License-Identifier: Apache-2.0
#
# vcpkg's x64-linux triplet, as at the builtin-baseline in vcpkg.json, with one change: Embree
# and Slang are built in release only, and a debug build links their release libraries.
# vcpkg-configuration.json puts this directory before vcpkg's own triplets, so it is also the host
# triplet on Linux. docs/dependencies.md, "How the ports are built", says why.
#
# Any change here changes the ABI hash of every package built with this triplet: Linux then
# rebuilds them all.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)

set(VCPKG_CMAKE_SYSTEM_NAME Linux)

# The same list as in x64-windows.cmake.
if(PORT MATCHES "^(embree|shader-slang)$")
    set(VCPKG_BUILD_TYPE release)
endif()
