# SPDX-License-Identifier: Apache-2.0
find_package(embree 4 CONFIG REQUIRED)

# Embree 4 for CPU ray tracing, private: no public header of engine names its types. Open Image
# Denoise arrives in M3.
cs_add_module(NAME engine DEPS core world light material assets PRIVATE_EXTERNAL embree)

if(TARGET cs_engine_tests)
    # The texture tests write their PNG files with stb_image_write (Stb::Stb, made by libs/core).
    target_link_libraries(cs_engine_tests PRIVATE Stb::Stb)
endif()
