// SPDX-License-Identifier: Apache-2.0

#pragma once

namespace cs_bench {

// The source revision a result names (its git_revision): the commit's short hash, with "-dirty"
// when tracked files differ from it, or "unknown" without git. Defined in a file revision.cmake
// generates at every build, rewritten only when the revision changes.
extern const char* const git_revision;

} // namespace cs_bench
