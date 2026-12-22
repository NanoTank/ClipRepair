# SPDX-FileCopyrightText: 2026 NanoTank
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(check_cli expected_status expected_output expected_error)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env --unset=NO_COLOR TERM=xterm "${CLI}" ${ARGN}
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
    )
    if(NOT status STREQUAL expected_status OR NOT output STREQUAL expected_output
       OR NOT error STREQUAL expected_error)
        message(FATAL_ERROR "Unexpected result for '${ARGN}' (status ${status})\n${output}${error}")
    endif()
endfunction()

set(banner [=[
   ____ _ _       ____                  _
  / ___| (_)_ __ |  _ \ ___ _ __   __ _(_)_ __
 | |   | | | '_ \| |_) / _ \ '_ \ / _` | | '__|
 | |___| | | |_) |  _ <  __/ |_) | (_| | | |
  \____|_|_| .__/|_| \_\___| .__/ \__,_|_|_|
           |_|             |_|

  N A N O T A N K                        v@VERSION@
  Temporal Video Analysis & Repair Engine
  Licensed under GPL-3.0-or-later

]=])
string(CONFIGURE "${banner}" banner @ONLY)
set(help [=[
Usage: cliprepair [--help | --about | --version] [--no-color] [--no-banner]
       cliprepair analyze INPUT [OPTION VALUE] ...
       cliprepair repair INPUT --analysis-file PATH --destination PATH [OPTION VALUE] ...
       cliprepair analyse INPUT [--report REPORT.json] [--csv FRAMES.csv]
                          [--analysis-width PIXELS] [--threads auto|N] [--quiet]

  --help       Show this help
  --about      Show copyright and license information
  --version    Print the version number
  --no-color   Disable terminal colors
  --no-banner  Hide the banner
]=])
set(about [=[
NanoTank ClipRepair
Copyright (C) 2026 NanoTank
The core library and CLI are licensed under GPL-3.0-or-later.
See COPYING (GNU GPL v3).
]=])

check_cli(0 "${banner}${help}" "" --help)
check_cli(0 "${banner}${about}" "" --about)
check_cli(0 "${VERSION}\n" "" --version)
check_cli(0 "${banner}${help}" "" --no-color)
check_cli(0 "${help}" "" --no-banner)
check_cli(0 "${about}" "" --about --no-banner)
check_cli(2 "" "cliprepair: unknown argument '--invalid'. See --help.\n" --help --invalid)
check_cli(2 "" "cliprepair: use only one of --help, --about, or --version.\n" --about --version)
