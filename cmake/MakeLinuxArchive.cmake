# Makes the archive of Phazite for Linux (the archive target in cmake/LinuxInstall.cmake runs this): Phazite installed by its
# rules into a folder of the archive's name, without the programs' symbols, with packaging/linux/install.sh beside it; packed
# as root's files, so that it doesn't say who made it; and its SHA-256, as sha256sum checks it (<archive>.sha256).
#   cmake -DBUILD_FOLDER=<build/preset> -DNAME=<archive's name> -P cmake/MakeLinuxArchive.cmake

foreach(_variable BUILD_FOLDER NAME)
    if(NOT DEFINED ${_variable})
        message(FATAL_ERROR "MakeLinuxArchive.cmake needs -D${_variable}=...")
    endif()
endforeach()

set(_folder "${BUILD_FOLDER}/archive")
set(_archive "${NAME}.tar.xz")
file(REMOVE_RECURSE "${_folder}")

execute_process(
    COMMAND "${CMAKE_COMMAND}" --install "${BUILD_FOLDER}" --component phazite --prefix "${_folder}/${NAME}" --strip
    OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../packaging/linux/install.sh" DESTINATION "${_folder}/${NAME}"
    FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
execute_process(
    COMMAND tar --create --xz --file "${_archive}" --sort=name --owner=0 --group=0 --numeric-owner "${NAME}"
    WORKING_DIRECTORY "${_folder}" COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE_RECURSE "${_folder}/${NAME}")

file(SHA256 "${_folder}/${_archive}" _sha256)
file(SIZE "${_folder}/${_archive}" _size)
file(WRITE "${_folder}/${_archive}.sha256" "${_sha256}  ${_archive}\n")
message(STATUS "Phazite's archive: ${_folder}/${_archive}, ${_size} bytes, SHA-256 ${_sha256}")
