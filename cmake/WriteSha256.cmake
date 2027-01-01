# Writes the SHA-256 of Phazite's installer beside it, as sha256sum checks it (<installer>.sha256): the installer target in
# CMakeLists.txt runs this after Inno Setup. The Linux archive's is written as it is made (cmake/MakeLinuxArchive.cmake).
#   cmake -DINSTALLER=<installer.exe> -P cmake/WriteSha256.cmake

if(NOT DEFINED INSTALLER)
    message(FATAL_ERROR "WriteSha256.cmake needs -DINSTALLER=...")
endif()

if(NOT EXISTS "${INSTALLER}")
    message(FATAL_ERROR "There is no installer at ${INSTALLER}.")
endif()

file(SHA256 "${INSTALLER}" _sha256)
file(SIZE "${INSTALLER}" _size)
get_filename_component(_name "${INSTALLER}" NAME)
file(WRITE "${INSTALLER}.sha256" "${_sha256}  ${_name}\n")
message(STATUS "Phazite's installer: ${INSTALLER}, ${_size} bytes, SHA-256 ${_sha256}")
