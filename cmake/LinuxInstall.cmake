# Phazite installed on Linux: what goes where under a prefix (/usr/local, a package's, or the archive's), and the archive
# that people download, made with the same rules (the archive target). CMakeLists.txt includes this after the app's targets.
#   cmake --build --preset linux-release --target archive
#       makes build/linux-release/archive/Phazite-<version>-linux-<processor>.tar.xz with its SHA-256 beside it: Phazite as the
#       rules install it, and packaging/linux/install.sh, which installs it for one user. tools/test-linux-archive.sh tries it.
#       Beside it too, by its name and "-places.gz": the list that a crash report of that Phazite is read with
#       (cmake/MakePlacesList.cmake), as what is installed has no symbols.
#   cmake --install build/linux-release --component phazite --prefix <prefix> --strip
#       installs it there, for every user or into a package

# Phazite's bundle ID with an underscore for the hyphen (packaging/linux/io.github.august_byrne.phazite.desktop says why).
set(_phazite_id "io.github.august_byrne.phazite")

# The app's folder whole, as the build makes it next to the app (the phazite_app_folder target), which Phazite finds its files
# in however it is started; the two programs as targets, which --strip strips.
install(TARGETS Phazite PhaziteHost RUNTIME DESTINATION lib/phazite COMPONENT phazite)
install(DIRECTORY "$<TARGET_FILE_DIR:Phazite>/" DESTINATION lib/phazite COMPONENT phazite
    REGEX "_artefacts/[^/]+/Phazite(Host)?$" EXCLUDE)

# Its command: a link, relative, so that the prefix can move.
install(CODE [[
    set(_bin "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/bin")
    message(STATUS "Installing: ${_bin}/phazite")
    file(MAKE_DIRECTORY "${_bin}")
    file(CREATE_LINK ../lib/phazite/Phazite "${_bin}/phazite" SYMBOLIC)
]] COMPONENT phazite)

# Its place in the desktop's menu, its icon and the files it opens.
install(FILES "packaging/linux/${_phazite_id}.desktop" DESTINATION share/applications COMPONENT phazite)
install(FILES "packaging/linux/${_phazite_id}.xml" DESTINATION share/mime/packages COMPONENT phazite)
install(FILES resources/logo/phazite.svg DESTINATION share/icons/hicolor/scalable/apps RENAME "${_phazite_id}.svg" COMPONENT phazite)

set(_phazite_archive_name "Phazite-${PROJECT_VERSION}-linux-${CMAKE_SYSTEM_PROCESSOR}")
add_custom_target(archive
    COMMAND "${CMAKE_COMMAND}" "-DBUILD_FOLDER=${CMAKE_BINARY_DIR}" "-DNAME=${_phazite_archive_name}"
            -P "${CMAKE_CURRENT_LIST_DIR}/MakeLinuxArchive.cmake"
    COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:Phazite>" "-DVERSION=${PROJECT_VERSION}"
            "-DLIST=${CMAKE_BINARY_DIR}/archive/${_phazite_archive_name}-places.gz"
            -P "${CMAKE_CURRENT_LIST_DIR}/MakePlacesList.cmake"
    COMMENT "Making the archive of Phazite for Linux"
    VERBATIM)
add_dependencies(archive Phazite) # and so PhaziteHost, which goes next to it
