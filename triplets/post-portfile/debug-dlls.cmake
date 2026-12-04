# SPDX-License-Identifier: Apache-2.0
#
# Runs after the portfile of a release-only port on Windows (VCPKG_POST_PORTFILE_INCLUDES in
# x64-windows.cmake), and copies its release DLLs, with their PDBs, into debug/bin.
#
# A debug build links the port's release import library: the port's CMake package names only a
# Release configuration, which CMake then uses for every configuration. But vcpkg's toolchain
# copies a debug executable's DLLs beside it from vcpkg_installed/<triplet>/debug/bin only, and
# catch_discover_tests runs every test executable at build time, so without these copies a debug
# build fails at its first test executable, unable to load the DLL.
#
# A release DLL in a debug program is safe here because Embree's interface is C: no C++ object,
# allocation or iterator crosses it, so the two C runtimes never meet.
#
# This file is not a triplet: vcpkg reads triplets from this directory's parent only. vcpkg hashes
# it into the ABI of each port that includes it.
file(GLOB release_binaries "${CURRENT_PACKAGES_DIR}/bin/*.dll" "${CURRENT_PACKAGES_DIR}/bin/*.pdb")
if(release_binaries)
    file(COPY ${release_binaries} DESTINATION "${CURRENT_PACKAGES_DIR}/debug/bin")
    # The copies have no import library in debug/lib: the debug build links the release one.
    set(VCPKG_POLICY_DLLS_WITHOUT_LIBS enabled)
endif()
