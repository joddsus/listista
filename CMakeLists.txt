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

# Qt's QtGui still declares a link dependency on the AGL framework, which
# Apple removed from the macOS SDK. The symbol set is unused, so drop the
# stale -framework AGL entry from Qt6::Gui's link interface on macOS.
if(APPLE AND TARGET Qt6::Gui)
    foreach(_prop IN ITEMS INTERFACE_LINK_OPTIONS INTERFACE_LINK_LIBRARIES)
        get_target_property(_vals Qt6::Gui ${_prop})
        if(_vals)
            set(_filtered "")
            set(_i 0)
            list(LENGTH _vals _n)
            while(_i LESS _n)
                list(GET _vals ${_i} _cur)
                if(_cur STREQUAL "-framework AGL")
                    math(EXPR _i "${_i}+1")
                elseif(_cur STREQUAL "-framework" AND ${_i} LESS ${_n})
                    math(EXPR _j "${_i}+1")
                    if(_j LESS _n)
                        list(GET _vals ${_j} _next)
                        if(_next STREQUAL "AGL")
                            math(EXPR _i "${_i}+2")
                            continue()
                        endif()
                    endif()
                    list(APPEND _filtered "${_cur}")
                    math(EXPR _i "${_i}+1")
                elseif(_cur STREQUAL "AGL")
                    math(EXPR _i "${_i}+1")
                else()
                    list(APPEND _filtered "${_cur}")
                    math(EXPR _i "${_i}+1")
                endif()
            endwhile()
            set_target_properties(Qt6::Gui PROPERTIES ${_prop} "${_filtered}")
        endif()
    endforeach()
endif()

# Two C libraries carry the "everything is a folder" promise: libarchive reads
# every archive format worth naming, libcurl speaks FTP, FTPS and SFTP.
find_path(ARCHIVE_INCLUDE_DIR archive.h REQUIRED)
find_library(ARCHIVE_LIBRARY NAMES archive REQUIRED)
find_path(CURL_INCLUDE_DIR curl/curl.h REQUIRED)
find_library(CURL_LIBRARY NAMES curl REQUIRED)

add_executable(listista
    src/main.cpp
    src/command.cpp
    src/commandpalette.cpp
    src/shortcutsheet.cpp
    src/dirworker.cpp
    src/dirmodel.cpp
    src/clipboardtofile.cpp
    src/archivepaths.cpp
    src/atomicfile.cpp
    src/duplicatefinder.cpp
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
    src/moverecheck.cpp
    src/pathsafety.cpp
    src/propertiesbatch.cpp
    src/recentfolders.cpp
    src/remoteuri.cpp
    src/operationdialog.cpp
    src/vfs.cpp
    src/vfs_local.cpp
    src/vfs_archive.cpp
    src/vfs_curl.cpp
    src/vfs_smb.cpp
)

target_include_directories(listista PRIVATE src "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(listista PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Concurrent
    "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(listista PRIVATE LISTISTA_VERSION="${PROJECT_VERSION}")

install(TARGETS listista RUNTIME DESTINATION bin)
# A freedesktop entry belongs to Unix desktops (Linux, the BSDs); Windows and
# macOS find the program through their own package formats.
if(UNIX AND NOT APPLE)
    install(FILES listista.desktop DESTINATION share/applications)
endif()

# A windowed program on Windows must not open a console window behind it.
if(WIN32)
    set_target_properties(listista PROPERTIES WIN32_EXECUTABLE TRUE)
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
