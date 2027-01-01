cmake_minimum_required(VERSION 3.21)
project(listista VERSION 0.1.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Concurrent)

# Platform libraries for the native trash: the shell COM calls on Windows and
# the Foundation trash call in native_trash_mac.mm on macOS.
set(LISTISTA_PLATFORM_SOURCES)
if(WIN32)
    link_libraries(shell32 ole32 uuid advapi32)
endif()
if(APPLE)
    enable_language(OBJCXX)
    set(LISTISTA_PLATFORM_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/native_trash_mac.mm)
    find_library(FOUNDATION_FRAMEWORK Foundation REQUIRED)
    find_library(OBJC_LIBRARY objc REQUIRED)
    link_libraries(${FOUNDATION_FRAMEWORK} ${OBJC_LIBRARY})
endif()

# Qt's QtGui still declares a link dependency on the AGL framework, which
# Apple removed from the macOS SDK. The symbol set is unused, so provide an
# empty stub framework that satisfies the linker on modern macOS.
if(APPLE)
    set(_agl_stub "${CMAKE_BINARY_DIR}/agl-stub")
    set(_agl_fw "${_agl_stub}/AGL.framework")
    if(NOT EXISTS "${_agl_fw}/AGL")
        file(MAKE_DIRECTORY "${_agl_fw}")
        set(_agl_src "${CMAKE_BINARY_DIR}/agl_stub.cpp")
        file(WRITE "${_agl_src}" "extern \"C\" void agl_stub(){}\n")
        execute_process(COMMAND ${CMAKE_CXX_COMPILER} -c "${_agl_src}" -o "${_agl_fw}/agl_stub.o" RESULT_VARIABLE _rc1)
        execute_process(COMMAND ar rcs "${_agl_fw}/AGL" "${_agl_fw}/agl_stub.o" RESULT_VARIABLE _rc2)
    endif()
    add_link_options(-F${_agl_stub})
endif()

# Two C libraries carry the "everything is a folder" promise: libarchive reads
# every archive format worth naming, libcurl speaks FTP, FTPS and SFTP.
find_path(ARCHIVE_INCLUDE_DIR archive.h REQUIRED)
find_library(ARCHIVE_LIBRARY NAMES archive REQUIRED)
find_path(CURL_INCLUDE_DIR curl/curl.h REQUIRED)
find_library(CURL_LIBRARY NAMES curl REQUIRED)

# MACOSX_BUNDLE is ignored outside Apple platforms; on macOS it turns the
# program into Listista.app, the only form Finder gives an icon and a Dock
# entry to.
add_executable(listista MACOSX_BUNDLE
    src/main.cpp
    src/command.cpp
    src/commandpalette.cpp
    src/shortcutsheet.cpp
    src/dirworker.cpp
    src/dirmodel.cpp
    src/clipboardtofile.cpp
    src/archivepaths.cpp
    src/atomicfile.cpp
    src/checksummanifest.cpp
    src/destinationrules.cpp
    src/duplicatefinder.cpp
    src/diskusage.cpp
    src/externaltools.cpp
    src/filehash.cpp
    src/filelistexport.cpp
    src/temporarycopy.cpp
    src/fileshred.cpp
    src/flatscan.cpp
    src/folderviews.cpp
    src/folderwatcher.cpp
    src/imagedrop.cpp
    src/jobreport.cpp
    src/layoutstore.cpp
    src/millercolumns.cpp
    src/millercolumnsview.cpp
    src/shelf.cpp
    src/fileops.cpp
    src/filetask.cpp
    src/foldercompare.cpp
    src/listerdelegate.cpp
    src/listergrid.cpp
    src/listerview.cpp
    src/listerheader.cpp
    src/panel.cpp
    src/renamebatch.cpp
    src/searchscan.cpp
    src/findresults.cpp
    src/searchtask.cpp
    src/settingsmigration.cpp
    src/sessionstore.cpp
    src/settingsafety.cpp
    src/selectionstate.cpp
    src/sortstate.cpp
    src/shellsession.cpp
    src/shellwidget.cpp
    src/sshauth.cpp
    src/terminallauncher.cpp
    src/textdiff.cpp
    src/thumbnails.cpp
    src/transferplan.cpp
    src/treesnapshot.cpp
    src/undostack.cpp
    src/redo.cpp
    src/recoverybin.cpp
    src/mainwindow.cpp
    src/confirmeddelete.cpp
    src/moverecheck.cpp
    src/pathsafety.cpp
    src/propertiesbatch.cpp
    src/recentfolders.cpp
    src/recentfiles.cpp
    src/remoteuri.cpp
    src/operationdialog.cpp
    src/vfs.cpp
    src/vfs_local.cpp
    src/vfs_archive.cpp
    src/vfs_curl.cpp
    src/vfs_smb.cpp
    ${LISTISTA_PLATFORM_SOURCES}
)

target_include_directories(listista PRIVATE src "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(listista PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Concurrent
    "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(listista PRIVATE LISTISTA_VERSION="${PROJECT_VERSION}")

# The window icon must be there even on a system with no icon theme or a
# package installed outside the XDG data dirs, so embed the same icons the
# package installs and use the resource as the primary window icon.
qt_add_resources(listista "app-icons"
    BASE "."
    PREFIX "/"
    FILES icons/listista-32.png icons/listista-48.png icons/listista-256.png)

# A macOS program is a .app bundle: Finder takes the icon from the bundle's
# Info.plist, and a bare executable has neither an icon nor a Dock entry. The
# bundle carries the same icon as every other edition, converted to .icns by
# tools/make-platform-icons.py, and the license and README travel with it.
if(APPLE)
    set_target_properties(listista PROPERTIES
        OUTPUT_NAME "Listista"
        MACOSX_BUNDLE_BUNDLE_NAME "Listista"
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.listista.Listista"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_ICON_FILE "Listista.icns"
        MACOSX_BUNDLE_INFO_STRING
            "Listista, a fan-made adaptation of the Listi file manager")
    set_source_files_properties(icons/listista.icns
        PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    target_sources(listista PRIVATE icons/listista.icns)
    install(FILES LICENSE README.md
        DESTINATION "Listista.app/Contents/Resources")
endif()

# BUNDLE is ignored outside Apple platforms and RUNTIME outside Windows and
# Unix ones, so one install() call describes every platform's payload.
install(TARGETS listista BUNDLE DESTINATION . RUNTIME DESTINATION bin)
# A freedesktop entry belongs to Unix desktops (Linux, the BSDs); Windows and
# macOS find the program through their own package formats. The entry's Exec and
# Icon must both name something this install tree provides, so the icons below
# are installed alongside it.
if(UNIX AND NOT APPLE)
    install(FILES listista.desktop DESTINATION share/applications)
    install(FILES icons/listista.svg
        DESTINATION share/icons/hicolor/scalable/apps)
    foreach(_size IN ITEMS 16 24 32 48 64 128 256)
        install(FILES "icons/listista-${_size}.png"
            DESTINATION "share/icons/hicolor/${_size}x${_size}/apps"
            RENAME listista.png)
    endforeach()
    install(FILES icons/listista-48.png DESTINATION share/pixmaps RENAME listista.png)
endif()

# A windowed program on Windows must not open a console window behind it.
# The .rc resource turns the packaged .ico into the icon Explorer shows for
# listista.exe, and the icon, license and README travel next to the program
# in the .zip so a shortcut can point at them.
if(WIN32)
    set_target_properties(listista PROPERTIES WIN32_EXECUTABLE TRUE)
    target_sources(listista PRIVATE windows/listista.rc)
    install(FILES windows/listista.ico LICENSE README.md DESTINATION .)
endif()

# `cmake --build build --target package` turns the install tree into a .deb on
# Debian and its derivatives, and into a .tar.gz everywhere else. No Debian
# helper scripts are involved, so the same command works on BSD and macOS.
set(CPACK_PACKAGE_NAME "listista")
set(CPACK_PACKAGE_VENDOR "Listista")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Fan-made adaptation of the Listi file manager")
string(CONCAT CPACK_PACKAGE_DESCRIPTION
    "Listista is a fan-made, independently developed, multi-platform Qt adaptation of Listi for Haiku. "
    "It is more inspired by Listi than a clone of it: it writes its own code and makes its own "
    "choices while striving to do the same things Listi does. Every platform edition is a proud "
    "member of the Listi fan club; it has nothing to do with Listi's development.")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/joddsus/listista")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "listista")
set(CPACK_PACKAGE_EXECUTABLES "listista" "Listista")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
# Automatic dependency discovery needs the libraries to live in the distro's
# own paths, which is not true for a Qt installed under a private prefix. The
# list below covers the Debian/Ubuntu names (with the 64-bit time_t aliases
# used since Ubuntu 24.04); distributors can override it with
# -DCPACK_DEBIAN_PACKAGE_DEPENDS=... or turn shlibdeps back on.
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)
set(CPACK_DEBIAN_PACKAGE_DEPENDS
    "libc6, libstdc++6, libqt6core6 (>= 6.4) | libqt6core6t64 (>= 6.4), libqt6gui6 (>= 6.4) | libqt6gui6t64 (>= 6.4), libqt6widgets6 (>= 6.4) | libqt6widgets6t64 (>= 6.4), libqt6concurrent6 (>= 6.4) | libqt6concurrent6t64 (>= 6.4), libarchive13 | libarchive13t64, libcurl4 | libcurl4t64"
    CACHE STRING "Debian dependencies for the Listista package")
# The old package was called lister. Replacing it keeps one menu entry and one
# executable after an upgrade; the settings path is independent of the package
# name and is handled by the application (see src/main.cpp).
set(CPACK_DEBIAN_PACKAGE_CONFLICTS "lister")
set(CPACK_DEBIAN_PACKAGE_REPLACES "lister")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Listista maintainers")
# Refresh the icon cache and desktop database after install/removal so the menu
# entry appears (and disappears) without waiting for another package to do it.
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
    "${CMAKE_SOURCE_DIR}/packaging/postinst;${CMAKE_SOURCE_DIR}/packaging/postrm")
# The Debian generator only exists on Debian-style systems. Everywhere else
# CPack still produces a portable archive, and Windows gets a ZIP that can be
# unpacked anywhere, so `--target package` works on every supported platform.
if(WIN32)
    set(CPACK_GENERATOR "ZIP")
elseif(CMAKE_SYSTEM_NAME MATCHES "Linux")
    set(CPACK_GENERATOR "DEB;TGZ")
else()
    set(CPACK_GENERATOR "TGZ")
endif()
include(CPack)

option(LISTISTA_BUILD_TESTS "Build unit tests" OFF)
if(LISTISTA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
