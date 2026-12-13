# SPDX-License-Identifier: Apache-2.0
# A small project of modules built with the repository's cs_add_module, driven by
# ../module_glob.cmake. It is copied into the build tree before it is configured.
cmake_minimum_required(VERSION 3.25)
project(CsModuleGlobFixture LANGUAGES CXX)

include("${CS_REPO_DIR}/cmake/CsOptions.cmake")
include("${CS_REPO_DIR}/cmake/CsModule.cmake")

add_subdirectory(third_party)
cs_add_subdirectories("${PROJECT_SOURCE_DIR}/libs")

# Every compiled module lists its public headers among its sources, so that AUTOMOC sees the
# Q_OBJECT classes there.
get_target_property(alpha_sources cs_alpha SOURCES)
if(NOT "${PROJECT_SOURCE_DIR}/libs/alpha/include/cs/alpha/alpha.hpp" IN_LIST alpha_sources)
    message(FATAL_ERROR "FAIL: cs_alpha's sources do not list its public header alpha.hpp: "
        "${alpha_sources}")
endif()
