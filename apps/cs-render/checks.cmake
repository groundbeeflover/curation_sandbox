# SPDX-License-Identifier: Apache-2.0
#
# Checks of cs-render, registered in CMakeLists.txt. Of its GPU commands (M1-29, issue #90):
#
#   CHECK=device-report  `cs-render --device-report` exits with 0 and prints the device report
#                        (cs::gpu::DeviceReport::to_string): device, driver, Vulkan 1.3 or later,
#                        ray query and validation, then the name of the device's golden
#                        references. In a debug build under CS_REQUIRE_GPU=1, validation is on
#                        (ADR 0011). With anything after it, it is a usage error: exit 2.
#   CHECK=standard       `cs-render <skeleton> --tier standard` exits with 0 and writes
#                        <prefix>.exr (a 32-bit float EXR of the size asked for), <prefix>.png and
#                        <prefix>.lux.json, whose tier is "standard", with one frame, the device it
#                        rendered on, and the chart's lux from the engine.
#
# Without a Vulkan device each prints "cs-render check skipped: no Vulkan device", which CTest
# shows as skipped (SKIP_REGULAR_EXPRESSION), unless CS_REQUIRE_GPU=1 is set: then it fails.
#
# Of its lux report and command line, on the CPU (M2-55, issue #213):
#
#   CHECK=no-viewpoint   On a copy of the skeleton without its viewpoint, as every project made in
#                        the app is: exit 0, stderr says there is no image without a viewpoint, the
#                        lux report is written with the chart's lux, and no EXR or PNG (one an
#                        earlier run left is removed). --tier standard asks nothing of the GPU then,
#                        and reports the same lux.
#   CHECK=lux-seed       The report's luxSeed is 1 by default. --seed 7 changes the image and, in
#                        the report, only "seed"; --lux-seed 2 changes the lux and not the image.
#   CHECK=threads        The path tier at 32 x 18, 4 samples per pixel, on 1 and on 4 threads: the
#                        two lux reports are byte for byte the same apart from "threads", and so
#                        are the EXR and the PNG.
#   CHECK=usage          --size, --spp, --seed, --lux-seed and --lux-samples out of range: exit 2,
#                        each names its option, and nothing is written.
#
# cmake -D CS_RENDER=<cs-render> -D SCENE=<tests/scenes/skeleton> -D WORK_DIR=<scratch folder>
#       -D CONFIG=<Debug|Release|...>
#       -D CHECK=device-report|standard|no-viewpoint|lux-seed|threads|usage -P checks.cmake

cmake_minimum_required(VERSION 3.25)

foreach(var CS_RENDER SCENE WORK_DIR CONFIG CHECK)
    if(NOT DEFINED ${var} OR "${${var}}" STREQUAL "")
        message(FATAL_ERROR "checks.cmake: -D ${var}=... is required")
    endif()
endforeach()
if(NOT CHECK MATCHES "^(device-report|standard|no-viewpoint|lux-seed|threads|usage)$")
    message(FATAL_ERROR "checks.cmake: CHECK is device-report, standard, no-viewpoint, lux-seed, "
        "threads or usage, not '${CHECK}'")
endif()

function(fail text)
    message(FATAL_ERROR "FAIL (${CHECK}): ${text}")
endfunction()

# CS_REQUIRE_GPU=1, as gpu_test.hpp reads it: set, and neither empty nor "0".
set(gpu_required FALSE)
if(DEFINED ENV{CS_REQUIRE_GPU} AND NOT "$ENV{CS_REQUIRE_GPU}" STREQUAL ""
        AND NOT "$ENV{CS_REQUIRE_GPU}" STREQUAL "0")
    set(gpu_required TRUE)
endif()

# Runs cs-render with ARGN and prints what it printed. Sets `exit_code`, `output` (stdout and
# stderr together, Windows line ends made \n) and `stderr` in the caller. A sanitizer report fails
# the check whatever the exit code. With no Vulkan device the check stops here: skipped, or failed
# under CS_REQUIRE_GPU=1.
function(run_cs_render what)
    string(JOIN " " shown ${ARGN})
    message(STATUS "${what}: cs-render ${shown}")
    execute_process(COMMAND "${CS_RENDER}" ${ARGN}
        RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
    string(REPLACE "\r" "" out "${out}")
    string(REPLACE "\r" "" err "${err}")
    message("  exit code: ${result}\n  stdout:\n${out}\n  stderr:\n${err}")
    if("${out}${err}" MATCHES
            "AddressSanitizer|LeakSanitizer|UndefinedBehaviorSanitizer|[0-9]: runtime error: ")
        fail("${what}: a sanitizer reported an error (above)")
    endif()
    if(NOT result EQUAL 0 AND "${err}" MATCHES "cs-render: no Vulkan device")
        if(gpu_required)
            fail("${what}: no Vulkan device, and CS_REQUIRE_GPU=1 requires one")
        endif()
        message("cs-render check skipped: no Vulkan device")
        # Stops the script without an error: CTest reads the line above as a skip.
        set(skipped TRUE PARENT_SCOPE)
        return()
    endif()
    set(skipped FALSE PARENT_SCOPE)
    set(exit_code "${result}" PARENT_SCOPE)
    set(output "${out}${err}" PARENT_SCOPE)
    set(stderr "${err}" PARENT_SCOPE)
endfunction()

function(expect_exit what expected)
    if(NOT "${exit_code}" STREQUAL "${expected}")
        fail("${what}: cs-render exited with '${exit_code}', expected ${expected}")
    endif()
endfunction()

function(expect_match what regex)
    if(NOT output MATCHES "${regex}")
        fail("${what}: the output does not match '${regex}'")
    endif()
endfunction()

# Sets `report` in the caller to the text of <prefix>.lux.json, or fails if there is none.
function(read_report what prefix)
    if(NOT EXISTS "${prefix}.lux.json")
        fail("${what}: ${prefix}.lux.json was not written")
    endif()
    file(READ "${prefix}.lux.json" text)
    set(report "${text}" PARENT_SCOPE)
endfunction()

# Sets `value` in the caller to the member at the path ARGN of the JSON `text`, or fails.
function(json_get what text)
    string(JSON found ERROR_VARIABLE error GET "${text}" ${ARGN})
    if(error)
        fail("${what}: the lux report: ${error}")
    endif()
    set(value "${found}" PARENT_SCOPE)
endfunction()

# Sets `out` to the report `text` without its top-level member `key`, a line of its own in
# cs-render's indented JSON: `  "key": <number>,`. Fails if there is no such line.
function(without_line what text key out)
    string(REGEX REPLACE "\n  \"${key}\": [0-9]+,?\n" "\n" stripped "${text}")
    if(stripped STREQUAL text)
        fail("${what}: the lux report has no line \"${key}\": <number>")
    endif()
    set(${out} "${stripped}" PARENT_SCOPE)
endfunction()

# Fails unless the files a and b hold the same bytes (or, with DIFFERENT, other bytes).
function(expect_same_file what a b)
    file(SHA256 "${a}" hash_a)
    file(SHA256 "${b}" hash_b)
    if(ARGN STREQUAL "DIFFERENT")
        if(hash_a STREQUAL hash_b)
            fail("${what}: ${a} and ${b} are the same")
        endif()
    elseif(NOT hash_a STREQUAL hash_b)
        fail("${what}: ${a} and ${b} differ")
    endif()
endfunction()

# A small path-tier render of the skeleton, for the checks on the CPU.
set(small_render --size 32x18 --spp 4)

# --- CHECK=device-report ---------------------------------------------------------------------------

if(CHECK STREQUAL "device-report")
    set(what "--device-report")
    run_cs_render("${what}" --device-report)
    if(skipped)
        return()
    endif()
    expect_exit("${what}" 0)
    # Each line of DeviceReport::to_string, in its order, and the references' name.
    expect_match("${what}" "device: [^\n]+\ndriver: [^\n]+\nVulkan: 1\\.([3-9]|[1-9][0-9])\\.[0-9]+\n")
    expect_match("${what}" "\nray query: (yes|no)\nvalidation: (on|off)\n")
    expect_match("${what}" "\ngolden references: ref\\.[a-z0-9]+(-[a-z0-9]+)*\\.exr\n")
    if(gpu_required AND CONFIG STREQUAL "Debug")
        expect_match("${what}" "\nvalidation: on\n")
        message(STATUS "ok: ${what}: validation is on, as a debug build under CS_REQUIRE_GPU=1 needs")
    endif()
    message(STATUS "ok: ${what} prints the device report")

    set(what "--device-report with a project folder after it")
    run_cs_render("${what}" --device-report "${SCENE}")
    expect_exit("${what}" 2)
    message(STATUS "ok: ${what} is a usage error")
endif()

# --- CHECK=standard --------------------------------------------------------------------------------

if(CHECK STREQUAL "standard")
    file(REMOVE_RECURSE "${WORK_DIR}")
    file(MAKE_DIRECTORY "${WORK_DIR}")
    set(prefix "${WORK_DIR}/skeleton")
    set(what "--tier standard")
    # --spp is the path tier's; the Standard tier draws one frame whatever it says.
    run_cs_render("${what}" "${SCENE}" --tier standard --size 64x36 --spp 16 --lux-samples 64
        --out "${prefix}")
    if(skipped)
        return()
    endif()
    expect_exit("${what}" 0)
    expect_match("${what}" "Standard tier")

    foreach(suffix .exr .png .lux.json)
        if(NOT EXISTS "${prefix}${suffix}")
            fail("${what}: ${prefix}${suffix} was not written")
        endif()
    endforeach()
    file(READ "${prefix}.png" magic LIMIT 8 HEX)
    if(NOT magic STREQUAL "89504e470d0a1a0a")
        fail("${what}: ${prefix}.png is not a PNG file: it starts with ${magic}")
    endif()
    # The EXR: its magic number, and its data window (x min, y min, x max, y max as 32-bit
    # little-endian integers after the attribute's name, type and size) 64 x 36.
    file(READ "${prefix}.exr" hex LIMIT 4096 HEX)
    if(NOT hex MATCHES "^762f3101")
        fail("${what}: ${prefix}.exr is not an EXR file")
    endif()
    # "dataWindow", NUL, "box2i", NUL, the size 16, then 0, 0, 63 and 35.
    string(HEX "dataWindow" name_hex)
    string(HEX "box2i" type_hex)
    set(window "10000000" "00000000" "00000000" "3f000000" "23000000")
    string(JOIN "" window ${window})
    if(NOT hex MATCHES "${name_hex}00${type_hex}00${window}")
        fail("${what}: ${prefix}.exr is not 64 x 36")
    endif()

    file(READ "${prefix}.lux.json" report)
    # Sets `value` to the report's member at the path ARGN, or fails.
    function(report_value)
        string(JSON found ERROR_VARIABLE error GET "${report}" ${ARGN})
        if(error)
            fail("${what}: ${prefix}.lux.json: ${error}")
        endif()
        set(value "${found}" PARENT_SCOPE)
    endfunction()
    report_value(tier)
    if(NOT value STREQUAL "standard")
        fail("${what}: the lux report's tier is '${value}', not standard")
    endif()
    report_value(image width)
    set(width "${value}")
    report_value(image height)
    if(NOT "${width}x${value}" STREQUAL "64x36")
        fail("${what}: the lux report's image is ${width} x ${value}, not 64 x 36")
    endif()
    report_value(image samplesPerPixel)
    if(NOT value STREQUAL "1")
        fail("${what}: the Standard tier draws one frame, but the report says ${value}")
    endif()
    report_value(device name)
    if(value STREQUAL "")
        fail("${what}: the lux report names no device")
    endif()
    # The skeleton's chart, from the engine: about 1,009 lux at its centre (its README), and a
    # few hundred over its grid on average.
    report_value(exhibits 0 direct mean_lx)
    if(NOT value GREATER 100)
        fail("${what}: the chart's mean direct lux is ${value}")
    endif()
    message(STATUS "ok: ${what} writes the EXR, the PNG and the lux report")
endif()

# --- CHECK=no-viewpoint ----------------------------------------------------------------------------

if(CHECK STREQUAL "no-viewpoint")
    file(REMOVE_RECURSE "${WORK_DIR}")
    set(scene "${WORK_DIR}/scene")
    file(MAKE_DIRECTORY "${scene}")
    file(COPY "${SCENE}/" DESTINATION "${scene}")
    # The copy without the entities that hold a viewpoint, as a project made in the app has none
    # (New room, Add painting and Add spot make no viewpoint).
    file(READ "${scene}/project.json" project)
    string(JSON count LENGTH "${project}" entities)
    math(EXPR i "${count} - 1")
    set(removed 0)
    while(i GREATER_EQUAL 0)
        string(JSON viewpoint ERROR_VARIABLE no_viewpoint GET "${project}" entities ${i} viewpoint)
        if(NOT no_viewpoint)
            string(JSON project REMOVE "${project}" entities ${i})
            math(EXPR removed "${removed} + 1")
        endif()
        math(EXPR i "${i} - 1")
    endwhile()
    if(removed EQUAL 0)
        fail("${SCENE}/project.json has no viewpoint to remove")
    endif()
    file(WRITE "${scene}/project.json" "${project}\n")

    set(prefix "${WORK_DIR}/out/skeleton")
    # An image an earlier run wrote, with its viewpoint: left beside the new report it would be
    # taken for the project's.
    file(WRITE "${prefix}.exr" "an earlier run's image")
    file(WRITE "${prefix}.png" "an earlier run's image")
    foreach(tier path standard)
        set(what "a project with no viewpoint, --tier ${tier}")
        run_cs_render("${what}" "${scene}" --tier ${tier} --lux-samples 64 --out "${prefix}")
        if(skipped)
            fail("${what}: looked for a Vulkan device with nothing to draw")
        endif()
        expect_exit("${what}" 0)
        if(NOT stderr MATCHES "no viewpoint" OR NOT stderr MATCHES "no image")
            fail("${what}: stderr does not say there is no image without a viewpoint")
        endif()
        foreach(suffix .exr .png)
            if(EXISTS "${prefix}${suffix}")
                fail("${what}: ${prefix}${suffix} is there, with no viewpoint to render")
            endif()
        endforeach()
        read_report("${what}" "${prefix}")
        json_get("${what}" "${report}" tier)
        if(NOT value STREQUAL tier)
            fail("${what}: the lux report's tier is '${value}'")
        endif()
        string(JSON image_type TYPE "${report}" image)
        if(NOT image_type STREQUAL "NULL")
            fail("${what}: the lux report's image is ${image_type}, not null")
        endif()
        # The chart's lux, as with the viewpoint (CHECK=standard).
        json_get("${what}" "${report}" exhibits 0 direct mean_lx)
        if(NOT value GREATER 100)
            fail("${what}: the chart's mean direct lux is ${value}")
        endif()
        json_get("${what}" "${report}" exhibits)
        set(exhibits_${tier} "${value}")
        message(STATUS "ok: ${what}: the lux report, and no image")
    endforeach()
    if(NOT exhibits_path STREQUAL exhibits_standard)
        fail("the lux of a project with no viewpoint depends on --tier")
    endif()
    message(STATUS "ok: the same lux from --tier path and --tier standard")
endif()

# --- CHECK=lux-seed --------------------------------------------------------------------------------

if(CHECK STREQUAL "lux-seed")
    file(REMOVE_RECURSE "${WORK_DIR}")
    set(base "${WORK_DIR}/default")
    set(seed7 "${WORK_DIR}/seed-7")
    set(lux2 "${WORK_DIR}/lux-seed-2")

    set(what "the defaults")
    run_cs_render("${what}" "${SCENE}" ${small_render} --lux-samples 64 --out "${base}")
    expect_exit("${what}" 0)
    read_report("${what}" "${base}")
    set(base_report "${report}")
    json_get("${what}" "${report}" luxSeed)
    if(NOT value STREQUAL "1")
        fail("${what}: the lux report's luxSeed is '${value}', not 1")
    endif()

    # The image's seed: the image changes, the lux does not. The skeleton's viewpoint has its own
    # EV100, so nothing else in the report may change either.
    set(what "--seed 7")
    run_cs_render("${what}" "${SCENE}" ${small_render} --lux-samples 64 --seed 7 --out "${seed7}")
    expect_exit("${what}" 0)
    read_report("${what}" "${seed7}")
    json_get("${what}" "${report}" seed)
    if(NOT value STREQUAL "7")
        fail("${what}: the lux report's seed is '${value}', not 7")
    endif()
    without_line("${what}" "${base_report}" seed base_without_seed)
    without_line("${what}" "${report}" seed seed7_without_seed)
    if(NOT base_without_seed STREQUAL seed7_without_seed)
        fail("${what}: the lux report changed in more than its seed")
    endif()
    expect_same_file("${what}" "${base}.exr" "${seed7}.exr" DIFFERENT)
    message(STATUS "ok: ${what} changes the image, and in the lux report only its seed")

    # The meter's seed: the lux changes, the image does not.
    set(what "--lux-seed 2")
    run_cs_render("${what}" "${SCENE}" ${small_render} --lux-samples 64 --lux-seed 2
        --out "${lux2}")
    expect_exit("${what}" 0)
    read_report("${what}" "${lux2}")
    json_get("${what}" "${report}" luxSeed)
    if(NOT value STREQUAL "2")
        fail("${what}: the lux report's luxSeed is '${value}', not 2")
    endif()
    json_get("${what}" "${report}" exhibits)
    set(lux2_exhibits "${value}")
    json_get("${what}" "${base_report}" exhibits)
    if(lux2_exhibits STREQUAL value)
        fail("${what}: the lux is the same as with the meter's default seed")
    endif()
    expect_same_file("${what}" "${base}.exr" "${lux2}.exr")
    message(STATUS "ok: ${what} changes the lux, and not the image")
endif()

# --- CHECK=threads ---------------------------------------------------------------------------------

if(CHECK STREQUAL "threads")
    file(REMOVE_RECURSE "${WORK_DIR}")
    # The meter's default samples, 1024: 16 chunks of 64 (cs/engine/lux.hpp), shared among the
    # threads, so that the order of their sums is what is checked.
    foreach(threads 1 4)
        set(what "--threads ${threads}")
        run_cs_render("${what}" "${SCENE}" --tier path ${small_render} --threads ${threads}
            --out "${WORK_DIR}/threads-${threads}")
        expect_exit("${what}" 0)
        read_report("${what}" "${WORK_DIR}/threads-${threads}")
        json_get("${what}" "${report}" threads)
        if(NOT value STREQUAL threads)
            fail("${what}: the lux report's threads is '${value}'")
        endif()
        without_line("${what}" "${report}" threads report_${threads})
    endforeach()
    set(what "1 and 4 threads")
    if(NOT report_1 STREQUAL report_4)
        fail("${what}: the lux reports differ in more than their threads")
    endif()
    foreach(suffix .exr .png)
        expect_same_file("${what}" "${WORK_DIR}/threads-1${suffix}" "${WORK_DIR}/threads-4${suffix}")
    endforeach()
    message(STATUS "ok: ${what} write the same files, apart from the report's threads")
endif()

# --- CHECK=usage -----------------------------------------------------------------------------------

if(CHECK STREQUAL "usage")
    file(REMOVE_RECURSE "${WORK_DIR}")
    file(MAKE_DIRECTORY "${WORK_DIR}")
    # One number out of range for each option: below its least, or 2^64, one more than the largest
    # seed.
    set(cases "--size=0x18" "--spp=0" "--seed=18446744073709551616"
        "--lux-seed=18446744073709551616" "--lux-samples=1")
    foreach(case IN LISTS cases)
        string(REPLACE "=" ";" option_value "${case}")
        list(GET option_value 0 option)
        list(GET option_value 1 number)
        set(what "${option} ${number}")
        run_cs_render("${what}" "${SCENE}" ${option} ${number} --out "${WORK_DIR}/out")
        expect_exit("${what}" 2)
        expect_match("${what}" "${option} takes a whole number from")
        file(GLOB written "${WORK_DIR}/*")
        if(written)
            fail("${what}: wrote ${written}")
        endif()
        message(STATUS "ok: ${what} is a usage error that names ${option}")
    endforeach()
endif()

message(STATUS "ok: every ${CHECK} check passed")
