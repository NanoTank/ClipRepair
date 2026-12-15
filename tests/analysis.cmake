# SPDX-FileCopyrightText: 2026 NanoTank
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${SCRATCH}")
set(clip "${SCRATCH}/frames.mkv")
set(report "${SCRATCH}/report.json")
set(csv "${SCRATCH}/frames.csv")
file(REMOVE "${report}" "${csv}")

# Frames 0/1 and 3/4 match. Frame 2 differs from frame 1 in chroma only.
execute_process(
    COMMAND "${FFMPEG}" -v error -nostdin -y -f lavfi -i
        "nullsrc=s=34x18:r=4,format=yuv444p,geq=lum='if(lt(N,3),32,212)':cb='if(eq(N,2),160,128)':cr=128,setparams=range=full"
        -frames:v 5 -c:v ffv1 -threads 1 -color_range pc "${clip}"
    COMMAND_ERROR_IS_FATAL ANY
)
file(SHA256 "${clip}" original_hash)
execute_process(
    COMMAND "${CLI}" analyse "${clip}" --report "${report}" --csv "${csv}" --analysis-width 17 --quiet
    OUTPUT_VARIABLE standard_output
    ERROR_VARIABLE standard_error
    COMMAND_ERROR_IS_FATAL ANY
)
if(NOT standard_output STREQUAL "" OR NOT standard_error STREQUAL "")
    message(FATAL_ERROR "Quiet analysis emitted output: ${standard_output}${standard_error}")
endif()

file(READ "${report}" json)
function(expect_json expected)
    string(JSON actual GET "${json}" ${ARGN})
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "Expected '${expected}' for '${ARGN}', got '${actual}'")
    endif()
endfunction()

expect_json(1 schema_version)
expect_json("${VERSION}" program_version)
expect_json(17 analysis_parameters analysis_width)
expect_json(ffv1 source codec)
expect_json(34 source width)
expect_json(1000 source time_base denominator)
expect_json(5 summary decoded_frame_count)
expect_json(2 summary pixel_identical_pairs)
expect_json(cfr_hint summary timing_hint)

foreach(index RANGE 0 4)
    math(EXPR ticks "${index} * 250")
    expect_json("${index}" frames ${index} index)
    expect_json("${ticks}" frames ${index} pts)
    expect_json("${ticks}" frames ${index} best_effort_timestamp)
endforeach()
expect_json("" frames 0 pixel_identical)
expect_json("" frames 0 mean_luma_difference)
expect_json("" frames 0 delta_seconds)
expect_json(ON frames 1 pixel_identical)
expect_json(0 frames 1 mean_luma_difference)
expect_json(OFF frames 2 pixel_identical)
expect_json(0 frames 2 mean_luma_difference)
expect_json(OFF frames 3 pixel_identical)
expect_json(180 frames 3 mean_luma_difference)
expect_json(ON frames 4 pixel_identical)
expect_json(0.25 frames 4 delta_seconds)

file(STRINGS "${csv}" rows)
list(LENGTH rows row_count)
list(GET rows 0 header)
list(GET rows 1 first)
list(GET rows 3 chroma)
if(NOT row_count EQUAL 6 OR NOT header MATCHES "^index,pts,best_effort_timestamp,"
   OR NOT first MATCHES "^0,0,0,0,250,0[.]25,,false,false,false,[0-9]+,,,false$"
   OR NOT chroma MATCHES "^2,500,500,0[.]5,250,0[.]25,0[.]25,false,false,false,[0-9]+,false,0,false$")
    message(FATAL_ERROR "Unexpected frame CSV output")
endif()

execute_process(COMMAND "${CLI}" analyse "${clip}" --report "${clip}" --quiet
    RESULT_VARIABLE overwrite_status ERROR_QUIET)
file(SHA256 "${clip}" final_hash)
if(NOT overwrite_status EQUAL 1 OR NOT original_hash STREQUAL final_hash)
    message(FATAL_ERROR "Analysis must preserve the source, including when requested as the report destination")
endif()
