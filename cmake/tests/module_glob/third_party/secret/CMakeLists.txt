# SPDX-License-Identifier: Apache-2.0
# A header-only "third-party library", which iota and lambda declare PRIVATE_EXTERNAL.
add_library(fixture_secret INTERFACE)
target_include_directories(fixture_secret INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
add_library(fixture::secret ALIAS fixture_secret)
