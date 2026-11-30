# SPDX-License-Identifier: Apache-2.0
# cs-bench: runs a benchmark scene and writes its timings and memory as JSON, for
# scripts/perf-compare.py (blueprint section 9); `cs-bench --device-report` prints the slugs that
# name baselines.
find_package(nlohmann_json CONFIG REQUIRED)

# Everything but main.cpp is a library, so that the tests link what cs-bench runs.
file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(REMOVE_ITEM sources "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")
add_library(cs_bench_lib STATIC ${sources})
target_include_directories(cs_bench_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
# world's public headers name light and material types, so its users declare both; gpu's name
# world and assets types, which it exports.
target_link_libraries(cs_bench_lib PUBLIC cs::core cs::doc cs::world cs::light cs::material
    cs::assets cs::gpu PRIVATE cs_options)
if(WIN32)
    target_link_libraries(cs_bench_lib PRIVATE psapi) # GetProcessMemoryInfo
endif()

# The source revision a result names (revision.hpp), generated at every build (revision.cmake).
set(revision_cpp "${CMAKE_CURRENT_BINARY_DIR}/generated/revision.cpp")
add_custom_target(cs_bench_revision
    COMMAND "${CMAKE_COMMAND}" -D "SOURCE_DIR=${PROJECT_SOURCE_DIR}" -D "OUTPUT=${revision_cpp}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/revision.cmake"
    BYPRODUCTS "${revision_cpp}"
    COMMENT "cs-bench: the source revision"
    VERBATIM)

add_executable(cs-bench main.cpp "${revision_cpp}")
add_dependencies(cs-bench cs_bench_revision)
target_link_libraries(cs-bench PRIVATE cs_bench_lib nlohmann_json::nlohmann_json cs_options)

if(CS_BUILD_TESTS)
    # The slugs and percentiles, without a device: Catch2, tagged [bench].
    file(GLOB tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    add_executable(cs_bench_tests ${tests})
    target_link_libraries(cs_bench_tests PRIVATE cs_bench_lib cs_options Catch2::Catch2WithMain)
    catch_discover_tests(cs_bench_tests
        TEST_PREFIX "cs-bench: "
        ADD_TAGS_AS_LABELS
        DISCOVERY_MODE PRE_TEST)

    # The command line (checks.cmake). The run check needs a Vulkan device: without one it
    # skips, unless CS_REQUIRE_GPU=1 is set, when it fails. It also runs perf-compare.py on what
    # cs-bench wrote.
    find_package(Python3 COMPONENTS Interpreter)
    function(cs_bench_check check description labels)
        set(name "cs-bench: ${description}")
        add_test(NAME "${name}"
            COMMAND ${CMAKE_COMMAND}
                -D "CS_BENCH=$<TARGET_FILE:cs-bench>"
                -D "SCENE=${PROJECT_SOURCE_DIR}/bench/scenes/empty-room"
                -D "PERF_COMPARE=${PROJECT_SOURCE_DIR}/scripts/perf-compare.py"
                -D "PYTHON=${Python3_EXECUTABLE}"
                -D "WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/check-${check}"
                -D "CHECK=${check}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/checks.cmake")
        set_tests_properties("${name}" PROPERTIES LABELS "${labels}" TIMEOUT 120)
        if("gpu" IN_LIST labels)
            set_tests_properties("${name}" PROPERTIES
                SKIP_REGULAR_EXPRESSION "cs-bench check skipped: no Vulkan device")
        endif()
    endfunction()
    cs_bench_check(usage "a mistaken command line is a usage error" "bench")
    cs_bench_check(device-report "--device-report prints the device and the slugs" "bench;gpu")
    cs_bench_check(run "10 frames of empty-room give a result perf-compare.py reads" "bench;gpu")
endif()
