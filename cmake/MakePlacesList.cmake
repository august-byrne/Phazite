# Makes the list that tools/read-crash.pl names the places of a crash report with: which function is where in a program's file.
# On Windows that is the map which the linker writes as it makes the program (/MAP). Elsewhere it is what nm finds in the
# program, as long as its symbols aren't stripped, after a line that says which build it is of, as the map does. Compressed, as
# it has a line for each function.
#   cmake -DMAP=<the linker's map> -DLIST=<list.gz> -P cmake/MakePlacesList.cmake
#   cmake -DPROGRAM=<program> -DVERSION=<version> -DLIST=<list.gz> -P cmake/MakePlacesList.cmake

if(NOT DEFINED LIST OR NOT (DEFINED MAP OR (DEFINED PROGRAM AND DEFINED VERSION)))
    message(FATAL_ERROR "MakePlacesList.cmake needs -DLIST=..., and -DMAP=... or -DPROGRAM=... and -DVERSION=...")
endif()

if(DEFINED MAP)
    if(NOT EXISTS "${MAP}")
        message(FATAL_ERROR "There is no map at ${MAP}: the linker writes it as it makes the program, but not in a Debug build.")
    endif()

    set(_places "${MAP}")
else()
    execute_process(COMMAND readelf --notes --wide "${PROGRAM}" OUTPUT_VARIABLE _notes COMMAND_ERROR_IS_FATAL ANY)

    if(NOT _notes MATCHES "Build ID: ([0-9a-f]+)")
        message(FATAL_ERROR "${PROGRAM} has no build ID, so that no report of a crash says which build it came from.")
    endif()

    string(SUBSTRING "${CMAKE_MATCH_1}" 0 10 _build) # as many digits as a report has (src/app/CrashWriter.cpp)
    execute_process(COMMAND nm --defined-only --demangle --numeric-sort "${PROGRAM}" OUTPUT_VARIABLE _names COMMAND_ERROR_IS_FATAL ANY)
    get_filename_component(_name "${PROGRAM}" NAME)
    set(_places "${LIST}.txt")
    file(WRITE "${_places}" "${_name} ${VERSION}, build ${_build}\n${_names}")
endif()

file(ARCHIVE_CREATE OUTPUT "${LIST}" PATHS "${_places}" FORMAT raw COMPRESSION GZip)

if(NOT DEFINED MAP)
    file(REMOVE "${_places}")
endif()

file(SIZE "${LIST}" _size)
message(STATUS "The places in Phazite's file, for its crash reports: ${LIST}, ${_size} bytes")
