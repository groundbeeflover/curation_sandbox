# SPDX-License-Identifier: Apache-2.0
# Code vendored unmodified, added from the root CMakeLists.txt before the modules, so that any
# module can declare its targets (flip::flip). Every third_party/*/ with a CMakeLists.txt is added.
cs_add_subdirectories("${CMAKE_CURRENT_SOURCE_DIR}")
