# SPDX-License-Identifier: Apache-2.0
find_package(glm CONFIG REQUIRED)
find_package(tinyexr CONFIG REQUIRED)

# stb is header-only and its port defines no target, only the include directory, so the target is
# made here. GLOBAL, so that every module that includes stb can declare it (assets for stb_image,
# engine's and the integration tests for stb_image_write), and cmake/CsVcpkgPackages.cmake can
# check it.
find_package(Stb REQUIRED)
add_library(Stb::Stb INTERFACE IMPORTED GLOBAL)
set_target_properties(Stb::Stb PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${Stb_INCLUDE_DIR}")

# glm is public: its types are in core's headers (math.hpp). The rest is private: EXR (tinyexr)
# and PNG (stb_image_write) files, and image comparison (NVIDIA FLIP, vendored in
# third_party/flip/).
cs_add_module(NAME core EXTERNAL glm::glm
    PRIVATE_EXTERNAL unofficial::tinyexr::tinyexr Stb::Stb flip::flip)
