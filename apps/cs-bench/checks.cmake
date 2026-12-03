# SPDX-License-Identifier: Apache-2.0
#
# Checks of cs-bench's command line (M1-28, issue #83), registered in CMakeLists.txt:
#
#   CHECK=usage          mistakes on the command line exit with 2 and print the usage, and a
#                        scene folder that does not exist exits with 1, all before any device is
#                        made: it needs none, and never skips.
#   CHECK=device-report  `cs-bench --device-report` exits with 0 and prints the device report
#                        (cs::gpu::DeviceReport::to_string), then the machine's slug and the CPU's
#                        slug and name, each slug as perf-compare.py reads one.
#   CHECK=run            `cs-bench <empty-room> --tier standard --size 320x180 --frames 10
#                        --out <result>.json` exits with 0 and writes the result schema of
#                        scripts/perf-compare.py; then `perf-compare.py <result> --milestone M1
#                        --baseline <result>` exits with 0. No budget applies at 320x180 on
#                        lavapipe, and without a baseline perf-compare exits with 3 (nothing was
#                        checked), so the result is its own baseline: that checks only that
#                        perf-compare reads what cs-bench writes.
#
# Without a Vulkan device the GPU checks print "cs-bench check skipped: no Vulkan device", which
# CTest shows as skipped (SKIP_REGULAR_EXPRESSION), unless CS_REQUIRE_GPU=1 is set: then they fail.
#
# cmake -D CS_BENCH=<cs-bench> -D SCENE=<bench/scenes/empty-room> -D PERF_COMPARE=<script>
#       -D PYTHON=<python3> -D WORK_DIR=<scratch folder> -D CHECK=usage|device-report|run
#       -P checks.cmake

cmake_minimum_required(VERSION 3.25)

foreach(var CS_BENCH SCENE PERF_COMPARE WORK_DIR CHECK)
    if(NOT DEFINED ${var} OR "${${var}}" STREQUAL "")
        message(FATAL_ERROR "checks.cmake: -D ${var}=... is required")
    endif()
endforeach()
function(fail text)
    message(FATAL_ERROR "FAIL (${CHECK}): ${text}")
endfunction()

# CS_REQUIRE_GPU=1, as cs::gpu::gpu_required() reads it: set, and neither empty nor "0".
set(gpu_required FALSE)
if(DEFINED ENV{CS_REQUIRE_GPU} AND NOT "$ENV{CS_REQUIRE_GPU}" STREQUAL ""
        AND NOT "$ENV{CS_REQUIRE_GPU}" STREQUAL "0")
    set(gpu_required TRUE)
endif()

# Runs cs-bench with ARGN and prints what it printed. Sets `exit_code` and `output` (stdout and
# stderr together, Windows line ends made \n) in the caller. A sanitizer report fails
# the check whatever the exit code. With no Vulkan device the check stops here: skipped, or failed
# under CS_REQUIRE_GPU=1.
function(run_cs_bench what)
    string(JOIN " " shown ${ARGN})
    message(STATUS "${what}: cs-bench ${shown}")
    execute_process(COMMAND "${CS_BENCH}" ${ARGN}
        RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
    string(REPLACE "\r" "" out "${out}")
    string(REPLACE "\r" "" err "${err}")
    message("  exit code: ${result}\n  stdout:\n${out}\n  stderr:\n${err}")
    if("${out}${err}" MATCHES
            "AddressSanitizer|LeakSanitizer|UndefinedBehaviorSanitizer|[0-9]: runtime error: ")
        fail("${what}: a sanitizer reported an error (above)")
    endif()
    set(skipped FALSE PARENT_SCOPE)
    if(NOT result EQUAL 0 AND "${err}" MATCHES "cs-bench: no Vulkan device")
        if(gpu_required)
            fail("${what}: no Vulkan device, and CS_REQUIRE_GPU=1 requires one")
        endif()
        message("cs-bench check skipped: no Vulkan device")
        set(skipped TRUE PARENT_SCOPE)
    endif()
    set(exit_code "${result}" PARENT_SCOPE)
    set(output "${out}${err}" PARENT_SCOPE)
endfunction()

function(expect_exit what expected)
    if(NOT "${exit_code}" STREQUAL "${expected}")
        fail("${what}: cs-bench exited with '${exit_code}', expected ${expected}")
    endif()
endfunction()

function(expect_match what regex)
    if(NOT output MATCHES "${regex}")
        fail("${what}: the output does not match '${regex}'")
    endif()
endfunction()

# A slug as perf-compare.py reads one, and a device type as DeviceReport names it.
set(slug "[a-z0-9][a-z0-9.-]*")
set(device_type "(discrete|integrated|virtual|cpu|other)")

# --- CHECK=usage -----------------------------------------------------------------------------------

if(CHECK STREQUAL "usage")
    set(out "${WORK_DIR}/never.json")
    file(REMOVE "${out}") # left by an earlier, broken build, it would fail every later run
    foreach(case
            "a single-dash option|${SCENE};-o;${out}"
            "no --out|${SCENE}"
            "no scene folder|--out;${out}"
            "two scene folders|${SCENE};${SCENE};--out;${out}"
            "the Ray-traced tier|${SCENE};--tier;raytraced;--out;${out}"
            "an unknown tier|${SCENE};--tier;path;--out;${out}"
            "a size of 0|${SCENE};--size;0x180;--out;${out}"
            "a size without x|${SCENE};--size;320;--out;${out}"
            "0 frames|${SCENE};--frames;0;--out;${out}"
            "too many frames|${SCENE};--frames;100001;--out;${out}"
            "an unknown option|${SCENE};--spp;64;--out;${out}"
            "--device-report with a scene|--device-report;${SCENE}"
            "a scene folder whose name is not a slug|${WORK_DIR}/Empty Room;--out;${out}")
        string(REGEX MATCH "^([^|]*)\\|(.*)$" ignored "${case}")
        set(what "${CMAKE_MATCH_1}")
        run_cs_bench("${what}" ${CMAKE_MATCH_2})
        expect_exit("${what}" 2)
        expect_match("${what}" "usage: cs-bench")
        message(STATUS "ok: ${what} is a usage error")
    endforeach()
    if(EXISTS "${out}")
        fail("a usage error wrote ${out}")
    endif()

    # A missing folder is not a usage error, and is reported before the device is made.
    set(what "a scene folder that does not exist")
    run_cs_bench("${what}" "${WORK_DIR}/no-such-scene" --out "${out}")
    expect_exit("${what}" 1)
    expect_match("${what}" "no scene folder at ")
    if(EXISTS "${out}")
        fail("${what}: wrote ${out}")
    endif()
    message(STATUS "ok: ${what} fails with exit code 1")

# --- CHECK=device-report ---------------------------------------------------------------------------

elseif(CHECK STREQUAL "device-report")
    set(what "--device-report")
    run_cs_bench("${what}" --device-report)
    if(skipped)
        return()
    endif()
    expect_exit("${what}" 0)
    # DeviceReport::to_string, then the slugs: the GPU, its driver, the API version and the type.
    expect_match("${what}" "device: [^\n]+\ndriver: [^\n]+\nVulkan: 1\\.([3-9]|[1-9][0-9])\\.[0-9]+\n")
    expect_match("${what}" "\ntype: ${device_type}\n")
    expect_match("${what}" "\nmachine: ${slug}\ncpu: ${slug} \\([^\n]+\\)\n")
    message(STATUS "ok: ${what} prints the device, the machine's slug and the CPU's")

# --- CHECK=run -------------------------------------------------------------------------------------

elseif(CHECK STREQUAL "run")
    file(REMOVE_RECURSE "${WORK_DIR}")
    file(MAKE_DIRECTORY "${WORK_DIR}")
    # In a folder that does not exist yet: cs-bench makes it.
    set(result_file "${WORK_DIR}/out/empty-room.json")
    set(what "10 frames of empty-room at 320x180")
    run_cs_bench("${what}" "${SCENE}" --tier standard --size 320x180 --frames 10
        --out "${result_file}")
    if(skipped)
        return()
    endif()
    expect_exit("${what}" 0)
    if(NOT EXISTS "${result_file}")
        fail("${what}: ${result_file} was not written")
    endif()

    file(READ "${result_file}" result)
    # Sets `value` to the result's member at the path ARGN, or fails.
    function(result_value)
        string(JSON found ERROR_VARIABLE error GET "${result}" ${ARGN})
        if(error)
            fail("${what}: ${result_file}: ${error}")
        endif()
        set(value "${found}" PARENT_SCOPE)
    endfunction()
    function(expect_value expected)
        result_value(${ARGN})
        if(NOT "${value}" STREQUAL "${expected}")
            string(JOIN "." path ${ARGN})
            fail("${what}: ${path} is '${value}', expected '${expected}'")
        endif()
    endfunction()
    expect_value(1 schema)
    expect_value(empty-room scene)
    expect_value(standard tier)
    expect_value(320 size 0)
    expect_value(180 size 1)
    expect_value(10 frames)
    foreach(key machine cpu git_revision)
        result_value(${key})
        if(NOT value MATCHES "^${slug}$")
            fail("${what}: ${key} '${value}' is not a lower-case slug")
        endif()
    endforeach()
    result_value(device type)
    if(NOT value MATCHES "^${device_type}$")
        fail("${what}: device.type is '${value}'")
    endif()
    foreach(key name driver api_version)
        result_value(device ${key})
        if(value STREQUAL "")
            fail("${what}: device.${key} is empty")
        endif()
    endforeach()
    # Every metric a run of the Standard tier measures, positive (process memory may be 0 only
    # where it cannot be read). Their names are perf-compare.py's; it rejects any other.
    foreach(metric frame_time_p50_s frame_time_p95_s frame_time_p99_s gpu_time_p50_s
            gpu_time_p95_s gpu_time_p99_s gpu_memory_bytes load_time_s)
        result_value(metrics ${metric})
        if(NOT value GREATER 0)
            fail("${what}: metrics.${metric} is '${value}', not above 0")
        endif()
    endforeach()
    result_value(metrics process_memory_bytes)
    string(JSON count LENGTH "${result}" metrics)
    if(NOT count EQUAL 9)
        fail("${what}: metrics has ${count} members, expected the 9 above")
    endif()
    message(STATUS "ok: ${what} writes the result schema")

    if("${PYTHON}" STREQUAL "" OR "${PYTHON}" MATCHES "NOTFOUND")
        fail("python3 is needed to run perf-compare.py, and CMake found none")
    endif()
    set(what "perf-compare.py <result> --milestone M1 --baseline <result>")
    message(STATUS "${what}")
    execute_process(COMMAND "${PYTHON}" "${PERF_COMPARE}" "${result_file}" --milestone M1
        --baseline "${result_file}"
        RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
    message("  exit code: ${result}\n  stdout:\n${out}\n  stderr:\n${err}")
    if(NOT result EQUAL 0)
        fail("${what} exited with '${result}', expected 0")
    endif()
    message(STATUS "ok: ${what} reads the result and passes")

else()
    message(FATAL_ERROR "checks.cmake: CHECK is usage, device-report or run, not '${CHECK}'")
endif()

message(STATUS "ok: every ${CHECK} check passed")
