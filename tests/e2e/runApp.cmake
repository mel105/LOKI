# =============================================================================
# tests/e2e/runApp.cmake
#
# End-to-end run of one LOKI program on the sample data in samples/.
# Invoked by CTest as:
#   cmake -DEXE=<program> -DCONFIG=<samples/config/x.json>
#         -DSAMPLES=<samples dir> -DWORK=<scratch dir> -P runApp.cmake
#
# Steps:
#   1. Fresh workspace WORK with a copy of samples/INPUT.
#   2. Copy of the config with workspace = WORK and all plot flags off
#      (gnuplot may be missing on the test machine).
#      With -DNO_GNUPLOT=ON the plot flags stay on and LOKI_GNUPLOT points to
#      a missing executable: the run must still succeed and log that plots
#      are skipped.
#   3. Run the program in WORK (with CMD first when set, e.g. "loki outlier"); it must exit with 0 and write at least one
#      file into one of OUTPUT_DIRS (default: PROTOCOLS;CSV).
# =============================================================================

cmake_minimum_required(VERSION 3.25)

foreach(var EXE CONFIG SAMPLES WORK)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "runApp.cmake: ${var} is not set")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
file(COPY "${SAMPLES}/INPUT" DESTINATION "${WORK}")

file(READ "${CONFIG}" cfg)

# Turn off every boolean in "plots" (top level and one nested level).
string(JSON plotsType ERROR_VARIABLE err TYPE "${cfg}" plots)
if(NO_GNUPLOT)
    set(ENV{LOKI_GNUPLOT} "${WORK}/no_such_gnuplot")
elseif(plotsType STREQUAL "OBJECT")
    string(JSON nPlots LENGTH "${cfg}" plots)
    if(nPlots GREATER 0)
        math(EXPR last "${nPlots} - 1")
        foreach(i RANGE ${last})
            string(JSON key MEMBER "${cfg}" plots ${i})
            string(JSON type TYPE "${cfg}" plots "${key}")
            if(type STREQUAL "BOOLEAN")
                string(JSON cfg SET "${cfg}" plots "${key}" false)
            elseif(type STREQUAL "OBJECT")
                string(JSON nSub LENGTH "${cfg}" plots "${key}")
                if(nSub GREATER 0)
                    math(EXPR lastSub "${nSub} - 1")
                    foreach(j RANGE ${lastSub})
                        string(JSON sub MEMBER "${cfg}" plots "${key}" ${j})
                        string(JSON subType TYPE "${cfg}" plots "${key}" "${sub}")
                        if(subType STREQUAL "BOOLEAN")
                            string(JSON cfg SET "${cfg}" plots "${key}" "${sub}" false)
                        endif()
                    endforeach()
                endif()
            endif()
        endforeach()
    endif()
endif()

string(JSON cfg SET "${cfg}" workspace "\"${WORK}\"")
file(WRITE "${WORK}/config.json" "${cfg}")

# The environment variable has priority over the JSON workspace; make sure
# a value from the caller's shell does not redirect the run.
set(ENV{LOKI_WORKSPACE} "${WORK}")

execute_process(
    COMMAND "${EXE}" ${CMD} config.json
    WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE  out)

if(NOT rc STREQUAL "0")
    message("${out}")
    message(FATAL_ERROR "${EXE} failed with exit code ${rc}")
endif()

if(NOT DEFINED OUTPUT_DIRS OR OUTPUT_DIRS STREQUAL "")
    set(OUTPUT_DIRS "PROTOCOLS;CSV")
endif()
set(patterns "")
foreach(d IN LISTS OUTPUT_DIRS)
    list(APPEND patterns "${WORK}/OUTPUT/${d}/*")
endforeach()
file(GLOB_RECURSE produced ${patterns})
list(LENGTH produced nProduced)
if(nProduced EQUAL 0)
    message("${out}")
    message(FATAL_ERROR "${EXE} wrote no file into OUTPUT/{${OUTPUT_DIRS}}")
endif()
if(NO_GNUPLOT AND NOT out MATCHES "plots are skipped")
    message("${out}")
    message(FATAL_ERROR "${EXE} did not report the missing gnuplot")
endif()
message(STATUS "${EXE}: ${nProduced} output file(s)")
