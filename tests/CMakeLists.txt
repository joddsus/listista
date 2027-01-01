find_package(Qt6 REQUIRED COMPONENTS Test)
# Every test writes its own QTest log beside the binary and still prints to
# stdout. On Windows a test binary has no console, so ctest's
# --output-on-failure shows nothing for a failure or a crash; the log file
# is the only record, and the workflow uploads it.

add_executable(test_vfsuri test_vfsuri.cpp ../src/vfs.cpp)
target_include_directories(test_vfsuri PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_vfsuri PRIVATE Qt6::Core Qt6::Test)
add_test(NAME VfsUri COMMAND test_vfsuri -o -,txt -o test_vfsuri.log,txt)

add_executable(test_foldercompare test_foldercompare.cpp ../src/foldercompare.cpp)
target_include_directories(test_foldercompare PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_foldercompare PRIVATE Qt6::Core Qt6::Test Qt6::Concurrent)

find_path(ARCHIVE_INCLUDE_DIR2 archive.h)
find_library(ARCHIVE_LIBRARY2 NAMES archive)
add_executable(test_archive test_archive.cpp ../src/vfs.cpp ../src/vfs_archive.cpp ../src/archivepaths.cpp ../src/atomicfile.cpp)
target_include_directories(test_archive PRIVATE ${CMAKE_SOURCE_DIR}/src ${ARCHIVE_INCLUDE_DIR2})
target_link_libraries(test_archive PRIVATE Qt6::Core Qt6::Test ${ARCHIVE_LIBRARY2})
add_test(NAME Archive COMMAND test_archive -o -,txt -o test_archive.log,txt)
add_test(NAME FolderCompare COMMAND test_foldercompare -o -,txt -o test_foldercompare.log,txt)

add_executable(test_renamebatch test_renamebatch.cpp ../src/renamebatch.cpp ../src/pathsafety.cpp)
target_include_directories(test_renamebatch PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_renamebatch PRIVATE Qt6::Core Qt6::Test)
add_test(NAME RenameBatch COMMAND test_renamebatch -o -,txt -o test_renamebatch.log,txt)

add_executable(test_rawname test_rawname.cpp)
target_include_directories(test_rawname PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_rawname PRIVATE Qt6::Core Qt6::Test)
add_test(NAME RawName COMMAND test_rawname -o -,txt -o test_rawname.log,txt)

add_executable(test_sessionstore test_sessionstore.cpp ../src/sessionstore.cpp)
target_include_directories(test_sessionstore PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sessionstore PRIVATE Qt6::Core Qt6::Test)
add_test(NAME SessionStore COMMAND test_sessionstore -o -,txt -o test_sessionstore.log,txt)

add_executable(test_fileops test_fileops.cpp ../src/fileops.cpp ../src/filehash.cpp ../src/moverecheck.cpp ../src/pathsafety.cpp ../src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ../src/atomicfile.cpp ../src/transferplan.cpp ../src/treesnapshot.cpp)
target_include_directories(test_fileops PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_fileops PRIVATE Qt6::Core Qt6::Test)
add_test(NAME FileOps COMMAND test_fileops -o -,txt -o test_fileops.log,txt)

add_executable(test_transferplan test_transferplan.cpp ../src/transferplan.cpp)
target_include_directories(test_transferplan PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_transferplan PRIVATE Qt6::Core Qt6::Test)
add_test(NAME TransferPlan COMMAND test_transferplan -o -,txt -o test_transferplan.log,txt)

add_executable(test_treesnapshot test_treesnapshot.cpp ../src/treesnapshot.cpp ../src/filehash.cpp)
target_include_directories(test_treesnapshot PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_treesnapshot PRIVATE Qt6::Core Qt6::Test)
add_test(NAME TreeSnapshot COMMAND test_treesnapshot -o -,txt -o test_treesnapshot.log,txt)

add_executable(test_atomicfile test_atomicfile.cpp ../src/atomicfile.cpp)
target_include_directories(test_atomicfile PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_atomicfile PRIVATE Qt6::Core Qt6::Test)
add_test(NAME AtomicFile COMMAND test_atomicfile -o -,txt -o test_atomicfile.log,txt)

add_executable(test_archivecopy test_archivecopy.cpp ../src/fileops.cpp ../src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ../src/moverecheck.cpp ../src/pathsafety.cpp ../src/vfs.cpp ../src/vfs_archive.cpp
    ../src/archivepaths.cpp ../src/atomicfile.cpp ../src/transferplan.cpp ../src/treesnapshot.cpp)
target_include_directories(test_archivecopy PRIVATE ${CMAKE_SOURCE_DIR}/src ${ARCHIVE_INCLUDE_DIR2})
target_link_libraries(test_archivecopy PRIVATE Qt6::Core Qt6::Test ${ARCHIVE_LIBRARY2})
add_test(NAME ArchiveCopy COMMAND test_archivecopy -o -,txt -o test_archivecopy.log,txt)

add_executable(test_upload test_upload.cpp ../src/fileops.cpp ../src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ../src/moverecheck.cpp ../src/pathsafety.cpp ../src/vfs.cpp ../src/vfs_local.cpp
    ../src/vfs_archive.cpp
    ../src/archivepaths.cpp ../src/atomicfile.cpp ../src/transferplan.cpp ../src/treesnapshot.cpp)
target_include_directories(test_upload PRIVATE ${CMAKE_SOURCE_DIR}/src ${ARCHIVE_INCLUDE_DIR2})
target_link_libraries(test_upload PRIVATE Qt6::Core Qt6::Test ${ARCHIVE_LIBRARY2})
add_test(NAME Upload COMMAND test_upload -o -,txt -o test_upload.log,txt)

add_executable(test_moveout test_moveout.cpp ../src/fileops.cpp ../src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ../src/moverecheck.cpp ../src/pathsafety.cpp ../src/vfs.cpp ../src/vfs_local.cpp
    ../src/vfs_archive.cpp ../src/archivepaths.cpp ../src/atomicfile.cpp
    ../src/transferplan.cpp ../src/treesnapshot.cpp)
target_include_directories(test_moveout PRIVATE ${CMAKE_SOURCE_DIR}/src ${ARCHIVE_INCLUDE_DIR2})
target_link_libraries(test_moveout PRIVATE Qt6::Core Qt6::Test ${ARCHIVE_LIBRARY2})
add_test(NAME MoveOut COMMAND test_moveout -o -,txt -o test_moveout.log,txt)

add_executable(test_recoverybin test_recoverybin.cpp ../src/recoverybin.cpp ../src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ../src/filehash.cpp ../src/moverecheck.cpp ../src/pathsafety.cpp ../src/vfs.cpp
    ../src/vfs_local.cpp ../src/vfs_archive.cpp ../src/archivepaths.cpp ../src/atomicfile.cpp
    ../src/transferplan.cpp ../src/treesnapshot.cpp)
target_include_directories(test_recoverybin PRIVATE ${CMAKE_SOURCE_DIR}/src ${ARCHIVE_INCLUDE_DIR2})
target_link_libraries(test_recoverybin PRIVATE Qt6::Core Qt6::Test ${ARCHIVE_LIBRARY2})
add_test(NAME RecoveryBin COMMAND test_recoverybin -o -,txt -o test_recoverybin.log,txt)

add_executable(test_redo test_redo.cpp ../src/redo.cpp ../src/recoverybin.cpp ../src/undostack.cpp ../src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ../src/filehash.cpp ../src/moverecheck.cpp ../src/pathsafety.cpp ../src/vfs.cpp
    ../src/vfs_local.cpp ../src/vfs_archive.cpp ../src/archivepaths.cpp ../src/atomicfile.cpp
    ../src/transferplan.cpp ../src/treesnapshot.cpp)
target_include_directories(test_redo PRIVATE ${CMAKE_SOURCE_DIR}/src ${ARCHIVE_INCLUDE_DIR2})
target_link_libraries(test_redo PRIVATE Qt6::Core Qt6::Test ${ARCHIVE_LIBRARY2})
add_test(NAME Redo COMMAND test_redo -o -,txt -o test_redo.log,txt)

add_executable(test_confirmeddelete test_confirmeddelete.cpp ../src/confirmeddelete.cpp ../src/vfs.cpp)
target_include_directories(test_confirmeddelete PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_confirmeddelete PRIVATE Qt6::Core Qt6::Test)
add_test(NAME ConfirmedDelete COMMAND test_confirmeddelete -o -,txt -o test_confirmeddelete.log,txt)

add_executable(test_remotemove test_remotemove.cpp ../src/fileops.cpp ../src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ../src/moverecheck.cpp ../src/pathsafety.cpp ../src/vfs.cpp ../src/vfs_local.cpp
    ../src/vfs_archive.cpp ../src/archivepaths.cpp ../src/atomicfile.cpp
    ../src/transferplan.cpp ../src/treesnapshot.cpp)
target_include_directories(test_remotemove PRIVATE ${CMAKE_SOURCE_DIR}/src ${ARCHIVE_INCLUDE_DIR2})
target_link_libraries(test_remotemove PRIVATE Qt6::Core Qt6::Test ${ARCHIVE_LIBRARY2})
add_test(NAME RemoteMove COMMAND test_remotemove -o -,txt -o test_remotemove.log,txt)

add_executable(test_uploadundo test_uploadundo.cpp ../src/fileops.cpp ../src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ../src/moverecheck.cpp ../src/pathsafety.cpp ../src/vfs.cpp ../src/vfs_local.cpp
    ../src/vfs_archive.cpp ../src/archivepaths.cpp ../src/atomicfile.cpp
    ../src/transferplan.cpp ../src/treesnapshot.cpp)
target_include_directories(test_uploadundo PRIVATE ${CMAKE_SOURCE_DIR}/src ${ARCHIVE_INCLUDE_DIR2})
target_link_libraries(test_uploadundo PRIVATE Qt6::Core Qt6::Test ${ARCHIVE_LIBRARY2})
add_test(NAME UploadUndo COMMAND test_uploadundo -o -,txt -o test_uploadundo.log,txt)

add_executable(test_searchscan test_searchscan.cpp ../src/searchscan.cpp ../src/vfs.cpp
    ../src/vfs_local.cpp ../src/vfs_archive.cpp ../src/pathsafety.cpp ../src/atomicfile.cpp
    ../src/archivepaths.cpp)
target_include_directories(test_searchscan PRIVATE ${CMAKE_SOURCE_DIR}/src ${ARCHIVE_INCLUDE_DIR2})
target_link_libraries(test_searchscan PRIVATE Qt6::Core Qt6::Test ${ARCHIVE_LIBRARY2})
add_test(NAME SearchScan COMMAND test_searchscan -o -,txt -o test_searchscan.log,txt)

add_executable(test_searchtask test_searchtask.cpp ../src/searchscan.cpp ../src/searchtask.cpp
    ../src/vfs.cpp ../src/vfs_local.cpp ../src/pathsafety.cpp ../src/atomicfile.cpp)
target_include_directories(test_searchtask PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_searchtask PRIVATE Qt6::Core Qt6::Test Qt6::Concurrent)
add_test(NAME SearchTask COMMAND test_searchtask -o -,txt -o test_searchtask.log,txt)

add_executable(test_moverecheck test_moverecheck.cpp ../src/moverecheck.cpp)
target_include_directories(test_moverecheck PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_moverecheck PRIVATE Qt6::Core Qt6::Test)
add_test(NAME MoveRecheck COMMAND test_moverecheck -o -,txt -o test_moverecheck.log,txt)

add_executable(test_settingsmigration test_settingsmigration.cpp ../src/settingsmigration.cpp)
target_include_directories(test_settingsmigration PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_settingsmigration PRIVATE Qt6::Core Qt6::Test)
add_test(NAME SettingsMigration COMMAND test_settingsmigration -o -,txt -o test_settingsmigration.log,txt)

add_executable(test_clipboardtofile test_clipboardtofile.cpp ../src/clipboardtofile.cpp)
target_include_directories(test_clipboardtofile PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_clipboardtofile PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME ClipboardToFile COMMAND test_clipboardtofile -o -,txt -o test_clipboardtofile.log,txt)
set_tests_properties(ClipboardToFile PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_jobreport test_jobreport.cpp ../src/jobreport.cpp)
target_include_directories(test_jobreport PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_jobreport PRIVATE Qt6::Core Qt6::Test)
add_test(NAME JobReport COMMAND test_jobreport -o -,txt -o test_jobreport.log,txt)

add_executable(test_shelf test_shelf.cpp ../src/shelf.cpp ../src/vfs.cpp)
target_include_directories(test_shelf PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_shelf PRIVATE Qt6::Core Qt6::Test)
add_test(NAME Shelf COMMAND test_shelf -o -,txt -o test_shelf.log,txt)

add_executable(test_layoutstore test_layoutstore.cpp ../src/layoutstore.cpp ../src/vfs.cpp)
target_include_directories(test_layoutstore PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_layoutstore PRIVATE Qt6::Core Qt6::Test)
add_test(NAME LayoutStore COMMAND test_layoutstore -o -,txt -o test_layoutstore.log,txt)

add_executable(test_imagedrop test_imagedrop.cpp ../src/imagedrop.cpp)
target_include_directories(test_imagedrop PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_imagedrop PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME ImageDrop COMMAND test_imagedrop -o -,txt -o test_imagedrop.log,txt)
set_tests_properties(ImageDrop PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_externaltools test_externaltools.cpp ../src/externaltools.cpp)
target_include_directories(test_externaltools PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_externaltools PRIVATE Qt6::Core Qt6::Test)
add_test(NAME ExternalTools COMMAND test_externaltools -o -,txt -o test_externaltools.log,txt)

add_executable(test_commandregistry test_commandregistry.cpp ../src/command.cpp)
target_include_directories(test_commandregistry PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_commandregistry PRIVATE Qt6::Core Qt6::Test Qt6::Gui)
add_test(NAME CommandRegistry COMMAND test_commandregistry -o -,txt -o test_commandregistry.log,txt)
set_tests_properties(CommandRegistry PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_duplicatefinder test_duplicatefinder.cpp ../src/duplicatefinder.cpp ../src/filehash.cpp)
target_include_directories(test_duplicatefinder PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_duplicatefinder PRIVATE Qt6::Core Qt6::Test)
add_test(NAME DuplicateFinder COMMAND test_duplicatefinder -o -,txt -o test_duplicatefinder.log,txt)

add_executable(test_filehash test_filehash.cpp ../src/filehash.cpp)
target_include_directories(test_filehash PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_filehash PRIVATE Qt6::Core Qt6::Test)
add_test(NAME FileHash COMMAND test_filehash -o -,txt -o test_filehash.log,txt)

add_executable(test_checksummanifest test_checksummanifest.cpp
    ../src/checksummanifest.cpp ../src/filehash.cpp)
target_include_directories(test_checksummanifest PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_checksummanifest PRIVATE Qt6::Core Qt6::Test)
add_test(NAME ChecksumManifest COMMAND test_checksummanifest -o -,txt -o test_checksummanifest.log,txt)

add_executable(test_fileshred test_fileshred.cpp ../src/fileshred.cpp)
target_include_directories(test_fileshred PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_fileshred PRIVATE Qt6::Core Qt6::Test)
add_test(NAME FileShred COMMAND test_fileshred -o -,txt -o test_fileshred.log,txt)

add_executable(test_archivepaths test_archivepaths.cpp ../src/archivepaths.cpp)
target_include_directories(test_archivepaths PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_archivepaths PRIVATE Qt6::Core Qt6::Test)
add_test(NAME ArchivePaths COMMAND test_archivepaths -o -,txt -o test_archivepaths.log,txt)

add_executable(test_recentfolders test_recentfolders.cpp ../src/recentfolders.cpp)
target_include_directories(test_recentfolders PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_recentfolders PRIVATE Qt6::Core Qt6::Test)
add_test(NAME RecentFolders COMMAND test_recentfolders -o -,txt -o test_recentfolders.log,txt)

add_executable(test_flatscan test_flatscan.cpp ../src/flatscan.cpp)
target_include_directories(test_flatscan PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_flatscan PRIVATE Qt6::Core Qt6::Test)
add_test(NAME FlatScan COMMAND test_flatscan -o -,txt -o test_flatscan.log,txt)

add_executable(test_filelistexport test_filelistexport.cpp ../src/filelistexport.cpp ../src/vfs.cpp)

add_executable(test_temporarycopy test_temporarycopy.cpp ../src/temporarycopy.cpp ../src/vfs.cpp
    ../src/vfs_archive.cpp ../src/archivepaths.cpp ../src/atomicfile.cpp ../src/pathsafety.cpp)
target_include_directories(test_temporarycopy PRIVATE ${CMAKE_SOURCE_DIR}/src ${ARCHIVE_INCLUDE_DIR2})
target_link_libraries(test_temporarycopy PRIVATE Qt6::Core Qt6::Test ${ARCHIVE_LIBRARY2})
add_test(NAME TemporaryCopy COMMAND test_temporarycopy -o -,txt -o test_temporarycopy.log,txt)
target_include_directories(test_filelistexport PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_filelistexport PRIVATE Qt6::Core Qt6::Test)
add_test(NAME FileListExport COMMAND test_filelistexport -o -,txt -o test_filelistexport.log,txt)

add_executable(test_terminallauncher test_terminallauncher.cpp ../src/terminallauncher.cpp)
target_include_directories(test_terminallauncher PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_terminallauncher PRIVATE Qt6::Core Qt6::Test)
add_test(NAME TerminalLauncher COMMAND test_terminallauncher -o -,txt -o test_terminallauncher.log,txt)

add_executable(test_remoteuri test_remoteuri.cpp ../src/remoteuri.cpp)
target_include_directories(test_remoteuri PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_remoteuri PRIVATE Qt6::Core Qt6::Test)
add_test(NAME RemoteUri COMMAND test_remoteuri -o -,txt -o test_remoteuri.log,txt)

add_executable(test_pathsafety test_pathsafety.cpp ../src/pathsafety.cpp)
target_include_directories(test_pathsafety PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_pathsafety PRIVATE Qt6::Core Qt6::Test)
add_test(NAME PathSafety COMMAND test_pathsafety -o -,txt -o test_pathsafety.log,txt)

add_executable(test_textdiff test_textdiff.cpp ../src/textdiff.cpp)

add_executable(test_undostack test_undostack.cpp ../src/undostack.cpp)
target_include_directories(test_undostack PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_undostack PRIVATE Qt6::Core Qt6::Test)
add_test(NAME UndoStack COMMAND test_undostack -o -,txt -o test_undostack.log,txt)
target_include_directories(test_textdiff PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_textdiff PRIVATE Qt6::Core Qt6::Test)
add_test(NAME TextDiff COMMAND test_textdiff -o -,txt -o test_textdiff.log,txt)

add_executable(test_millercolumns test_millercolumns.cpp ../src/millercolumns.cpp)
target_include_directories(test_millercolumns PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_millercolumns PRIVATE Qt6::Core Qt6::Test)
add_test(NAME MillerColumns COMMAND test_millercolumns -o -,txt -o test_millercolumns.log,txt)

add_executable(test_settingsafety test_settingsafety.cpp ../src/settingsafety.cpp)
target_include_directories(test_settingsafety PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_settingsafety PRIVATE Qt6::Core Qt6::Test)
add_test(NAME SettingsSafety COMMAND test_settingsafety -o -,txt -o test_settingsafety.log,txt)

add_executable(test_shellsession test_shellsession.cpp ../src/shellsession.cpp)
target_include_directories(test_shellsession PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_shellsession PRIVATE Qt6::Core Qt6::Test)
add_test(NAME ShellSession COMMAND test_shellsession -o -,txt -o test_shellsession.log,txt)

add_executable(test_sshauth test_sshauth.cpp ../src/sshauth.cpp)
target_include_directories(test_sshauth PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sshauth PRIVATE Qt6::Core Qt6::Test)
add_test(NAME SshAuth COMMAND test_sshauth -o -,txt -o test_sshauth.log,txt)

# SFTP host-key verification against a local test server (127.0.0.1 only).
add_executable(test_sftp test_sftp.cpp ../src/vfs_curl.cpp ../src/vfs.cpp
    ../src/sshauth.cpp ../src/atomicfile.cpp ../src/pathsafety.cpp)
target_include_directories(test_sftp PRIVATE ${CMAKE_SOURCE_DIR}/src "${CURL_INCLUDE_DIR}")
target_link_libraries(test_sftp PRIVATE Qt6::Core Qt6::Test "${CURL_LIBRARY}")
target_compile_definitions(test_sftp PRIVATE
    TEST_SERVER_SCRIPT="${CMAKE_SOURCE_DIR}/tests/sftp_test_server.py")
add_test(NAME SftpHostKey COMMAND test_sftp -o -,txt -o test_sftp.log,txt)
set_tests_properties(SftpHostKey PROPERTIES TIMEOUT 120)

# WebDAV against a local test server (127.0.0.1 only).
add_executable(test_webdav test_webdav.cpp ../src/vfs_curl.cpp ../src/vfs.cpp
    ../src/sshauth.cpp ../src/atomicfile.cpp ../src/pathsafety.cpp)
target_include_directories(test_webdav PRIVATE ${CMAKE_SOURCE_DIR}/src "${CURL_INCLUDE_DIR}")
target_link_libraries(test_webdav PRIVATE Qt6::Core Qt6::Test "${CURL_LIBRARY}")
target_compile_definitions(test_webdav PRIVATE
    TEST_WEBDAV_SERVER_SCRIPT="${CMAKE_SOURCE_DIR}/tests/webdav_test_server.py")
add_test(NAME WebDav COMMAND test_webdav -o -,txt -o test_webdav.log,txt)
set_tests_properties(WebDav PROPERTIES TIMEOUT 120)

add_executable(test_propertiesbatch test_propertiesbatch.cpp ../src/propertiesbatch.cpp)
target_include_directories(test_propertiesbatch PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_propertiesbatch PRIVATE Qt6::Core Qt6::Test)
add_test(NAME PropertiesBatch COMMAND test_propertiesbatch -o -,txt -o test_propertiesbatch.log,txt)

add_executable(test_folderwatcher test_folderwatcher.cpp ../src/folderwatcher.cpp)
target_include_directories(test_folderwatcher PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_folderwatcher PRIVATE Qt6::Core Qt6::Test)
add_test(NAME FolderWatcher COMMAND test_folderwatcher -o -,txt -o test_folderwatcher.log,txt)

add_executable(test_folderviews test_folderviews.cpp ../src/folderviews.cpp)
target_include_directories(test_folderviews PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_folderviews PRIVATE Qt6::Core Qt6::Test)
add_test(NAME FolderViews COMMAND test_folderviews -o -,txt -o test_folderviews.log,txt)

add_executable(test_listergrid test_listergrid.cpp ../src/listergrid.cpp ../src/folderviews.cpp)
target_include_directories(test_listergrid PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_listergrid PRIVATE Qt6::Core Qt6::Test)
add_test(NAME ListerGrid COMMAND test_listergrid -o -,txt -o test_listergrid.log,txt)

# Painting the real delegate needs a window system; the offscreen platform keeps
# the test headless and identical on a desktop and in CI.
add_executable(test_listerrender test_listerrender.cpp ../src/listerdelegate.cpp
    ../src/listergrid.cpp ../src/listerview.cpp ../src/selectionstate.cpp ../src/command.cpp
    ../src/thumbnails.cpp ../src/vfs.cpp)
target_include_directories(test_listerrender PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_listerrender PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test)
add_test(NAME ListerRender COMMAND test_listerrender -o -,txt -o test_listerrender.log,txt)
set_tests_properties(ListerRender PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_sortstate test_sortstate.cpp ../src/sortstate.cpp)
target_include_directories(test_sortstate PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sortstate PRIVATE Qt6::Core Qt6::Test)
add_test(NAME SortState COMMAND test_sortstate -o -,txt -o test_sortstate.log,txt)

add_executable(test_selectionstate test_selectionstate.cpp ../src/selectionstate.cpp)
target_include_directories(test_selectionstate PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_selectionstate PRIVATE Qt6::Core Qt6::Test)
add_test(NAME SelectionState COMMAND test_selectionstate -o -,txt -o test_selectionstate.log,txt)

# The sort must be observable on the real panel, including in a grid where the
# column header is not on screen.
add_executable(test_sorting test_sorting.cpp ../src/panel.cpp ../src/dirmodel.cpp
    ../src/dirworker.cpp ../src/flatscan.cpp ../src/listerview.cpp ../src/listerheader.cpp
    ../src/listerdelegate.cpp ../src/listergrid.cpp ../src/millercolumnsview.cpp
    ../src/millercolumns.cpp ../src/thumbnails.cpp ../src/vfs.cpp ../src/vfs_local.cpp
    ../src/clipboardtofile.cpp ../src/folderwatcher.cpp ../src/folderviews.cpp
    ../src/recentfolders.cpp ../src/command.cpp ../src/selectionstate.cpp
    ../src/sortstate.cpp ../src/atomicfile.cpp ../src/diskusage.cpp)
target_include_directories(test_sorting PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sorting PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test)
add_test(NAME Sorting COMMAND test_sorting -o -,txt -o test_sorting.log,txt)
set_tests_properties(Sorting PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The listing meets the filesystem here: a 20,000-row folder, Unicode names, a
# missing folder, one without read bits, and links to a file, a folder and
# nothing. It drives DirModel directly, so it needs the same model stack as the
# sorting suite and no window.
add_executable(test_listingedge test_listingedge.cpp ../src/dirmodel.cpp
    ../src/dirworker.cpp ../src/flatscan.cpp ../src/thumbnails.cpp ../src/vfs.cpp
    ../src/vfs_local.cpp ../src/clipboardtofile.cpp ../src/folderviews.cpp
    ../src/sortstate.cpp ../src/atomicfile.cpp ../src/folderwatcher.cpp
    ../src/fileops.cpp ../src/filehash.cpp ../src/moverecheck.cpp
    ../src/pathsafety.cpp ../src/destinationrules.cpp ../src/transferplan.cpp
    ../src/treesnapshot.cpp ../src/diskusage.cpp)
target_include_directories(test_listingedge PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_listingedge PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME ListingEdge COMMAND test_listingedge -o -,txt -o test_listingedge.log,txt)

# Recursive folder sizes in the main listing: the Size column, the size sort,
# cancellation on navigation and on a worker token change.
add_executable(test_foldersizes test_foldersizes.cpp ../src/dirmodel.cpp
    ../src/dirworker.cpp ../src/diskusage.cpp ../src/flatscan.cpp ../src/thumbnails.cpp
    ../src/vfs.cpp ../src/vfs_local.cpp ../src/clipboardtofile.cpp ../src/folderviews.cpp
    ../src/sortstate.cpp ../src/atomicfile.cpp ../src/folderwatcher.cpp
    ../src/fileops.cpp ../src/filehash.cpp ../src/moverecheck.cpp
    ../src/pathsafety.cpp ../src/destinationrules.cpp ../src/transferplan.cpp
    ../src/treesnapshot.cpp)
target_include_directories(test_foldersizes PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_foldersizes PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME FolderSizes COMMAND test_foldersizes -o -,txt -o test_foldersizes.log,txt)

# The listing benchmark. It is deliberately not a ctest test: it is a
# measurement, and each CI job runs the binary so the numbers for that platform
# are kept in the log. Same model stack and folder fixtures as the listing suite.
add_executable(bench_listing bench_listing.cpp ../src/dirmodel.cpp
    ../src/dirworker.cpp ../src/flatscan.cpp ../src/thumbnails.cpp ../src/vfs.cpp
    ../src/vfs_local.cpp ../src/clipboardtofile.cpp ../src/folderviews.cpp
    ../src/sortstate.cpp ../src/atomicfile.cpp ../src/folderwatcher.cpp
    ../src/fileops.cpp ../src/filehash.cpp ../src/moverecheck.cpp
    ../src/pathsafety.cpp ../src/destinationrules.cpp ../src/transferplan.cpp
    ../src/treesnapshot.cpp ../src/diskusage.cpp)
target_include_directories(bench_listing PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(bench_listing PRIVATE Qt6::Core Qt6::Gui Qt6::Test)

# The competitor comparison: listing, sort, filter, deep path and file
# operations through the same classes the window uses. Like bench_listing it is
# a measurement, not a ctest test, so a slow machine records slow numbers.
add_executable(bench_paths bench_paths.cpp ../src/dirmodel.cpp
    ../src/dirworker.cpp ../src/flatscan.cpp ../src/thumbnails.cpp ../src/vfs.cpp
    ../src/vfs_local.cpp ../src/clipboardtofile.cpp ../src/folderviews.cpp
    ../src/sortstate.cpp ../src/atomicfile.cpp ../src/folderwatcher.cpp
    ../src/fileops.cpp ../src/filehash.cpp ../src/moverecheck.cpp
    ../src/pathsafety.cpp ../src/destinationrules.cpp ../src/transferplan.cpp
    ../src/treesnapshot.cpp ../src/diskusage.cpp)
target_include_directories(bench_paths PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(bench_paths PRIVATE Qt6::Core Qt6::Gui Qt6::Test)

# The workload benchmark behind docs/BENCHMARKS.md: directory enumeration,
# recursive name search and bulk copy through the same classes the window uses.
# Not a ctest test, for the same reason as the two above.
add_executable(bench_workload bench_workload.cpp ../src/searchscan.cpp ../src/vfs.cpp
    ../src/vfs_local.cpp ../src/fileops.cpp ../src/filehash.cpp ../src/moverecheck.cpp
    ../src/pathsafety.cpp ../src/destinationrules.cpp ../src/transferplan.cpp
    ../src/treesnapshot.cpp ../src/atomicfile.cpp)
target_include_directories(bench_workload PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(bench_workload PRIVATE Qt6::Core Qt6::Test)

add_executable(bench_duplicates bench_duplicates.cpp ../src/duplicatefinder.cpp
    ../src/filehash.cpp)
target_include_directories(bench_duplicates PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(bench_duplicates PRIVATE Qt6::Core Qt6::Test)

add_executable(test_diskusage test_diskusage.cpp ../src/diskusage.cpp ../src/filetask.cpp)
target_include_directories(test_diskusage PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_diskusage PRIVATE Qt6::Core Qt6::Concurrent Qt6::Test)
add_test(NAME DiskUsage COMMAND test_diskusage -o -,txt -o test_diskusage.log,txt)

add_executable(bench_diskusage bench_diskusage.cpp ../src/diskusage.cpp ../src/filetask.cpp)
target_include_directories(bench_diskusage PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(bench_diskusage PRIVATE Qt6::Core Qt6::Concurrent)

# The copy that tools/crashcopy.py kills mid-job and after success. It is a
# driver, not a test: the script decides when to send SIGKILL, so it is not
# registered with ctest.
add_executable(copy_job copy_job.cpp ../src/fileops.cpp ../src/filehash.cpp
    ../src/moverecheck.cpp ../src/pathsafety.cpp ../src/destinationrules.cpp
    ../src/transferplan.cpp ../src/treesnapshot.cpp ../src/atomicfile.cpp
    ../src/vfs.cpp ../src/vfs_local.cpp)
target_include_directories(copy_job PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(copy_job PRIVATE Qt6::Core)

# The real window, so the sort commands are exercised through the command ids
# the View menu and palette use rather than only through Panel's API.
add_executable(test_sortcommands test_sortcommands.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_sortcommands PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_sortcommands PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_sortcommands PRIVATE LISTISTA_VERSION="test")
add_test(NAME SortCommands COMMAND test_sortcommands -o -,txt -o test_sortcommands.log,txt)
set_tests_properties(SortCommands PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_windowui test_windowui.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_windowui PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_windowui PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_windowui PRIVATE LISTISTA_VERSION="test")
add_test(NAME WindowUi COMMAND test_windowui -o -,txt -o test_windowui.log,txt)
set_tests_properties(WindowUi PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# All/None/Invert through the real window, in both the lister and Miller columns.
add_executable(test_selectioncommands test_selectioncommands.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_selectioncommands PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_selectioncommands PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_selectioncommands PRIVATE LISTISTA_VERSION="test")
add_test(NAME SelectionCommands COMMAND test_selectioncommands -o -,txt -o test_selectioncommands.log,txt)
set_tests_properties(SelectionCommands PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The preview under each panel: folder contents, text, type, and its toggle.
add_executable(test_previewpane test_previewpane.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_previewpane PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_previewpane PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_previewpane PRIVATE LISTISTA_VERSION="test")
add_test(NAME PreviewPane COMMAND test_previewpane -o -,txt -o test_previewpane.log,txt)
set_tests_properties(PreviewPane PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The same preview through the real window: navigation, rename, delete and paint.
add_executable(test_previewwindow test_previewwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_previewwindow PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_previewwindow PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_previewwindow PRIVATE LISTISTA_VERSION="test")
add_test(NAME PreviewWindow COMMAND test_previewwindow -o -,txt -o test_previewwindow.log,txt)
set_tests_properties(PreviewWindow PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Back, Forward and Up restore the cursor and selection in the real window.
add_executable(test_navigationhistory test_navigationhistory.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_navigationhistory PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_navigationhistory PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_navigationhistory PRIVATE LISTISTA_VERSION="test")
add_test(NAME NavigationHistory COMMAND test_navigationhistory -o -,txt -o test_navigationhistory.log,txt)
set_tests_properties(NavigationHistory PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The panel footer splits the visible listing into its row kinds.
add_executable(test_statuscounts test_statuscounts.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_statuscounts PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_statuscounts PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_statuscounts PRIVATE LISTISTA_VERSION="test")
add_test(NAME StatusCounts COMMAND test_statuscounts -o -,txt -o test_statuscounts.log,txt)
set_tests_properties(StatusCounts PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# Go > Same folder in other panel opens the active folder on the other side.
add_executable(test_samefolder test_samefolder.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_samefolder PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_samefolder PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_samefolder PRIVATE LISTISTA_VERSION="test")
add_test(NAME SameFolder COMMAND test_samefolder -o -,txt -o test_samefolder.log,txt)
set_tests_properties(SameFolder PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The selection summary splits selected rows into folders, files, links, sizes.
add_executable(test_selectionsummary test_selectionsummary.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_selectionsummary PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_selectionsummary PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_selectionsummary PRIVATE LISTISTA_VERSION="test")
add_test(NAME SelectionSummary COMMAND test_selectionsummary -o -,txt -o test_selectionsummary.log,txt)
set_tests_properties(SelectionSummary PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# Select files of same type treats compound suffixes as one type.
add_executable(test_typeselection test_typeselection.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_typeselection PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_typeselection PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_typeselection PRIVATE LISTISTA_VERSION="test")
add_test(NAME TypeSelection COMMAND test_typeselection -o -,txt -o test_typeselection.log,txt)
set_tests_properties(TypeSelection PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# Go to root, desktop and trash from the Navigation menu.
add_executable(test_golocations test_golocations.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_golocations PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_golocations PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_golocations PRIVATE LISTISTA_VERSION="test")
add_test(NAME GoLocations COMMAND test_golocations -o -,txt -o test_golocations.log,txt)
set_tests_properties(GoLocations PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# Extraction puts members into their own new folder instead of merging.
add_executable(test_archiveextract test_archiveextract.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_archiveextract PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_archiveextract PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_archiveextract PRIVATE LISTISTA_VERSION="test")
add_test(NAME ArchiveExtract COMMAND test_archiveextract -o -,txt -o test_archiveextract.log,txt)
set_tests_properties(ArchiveExtract PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_destinationrules test_destinationrules.cpp ../src/destinationrules.cpp)
target_include_directories(test_destinationrules PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_destinationrules PRIVATE Qt6::Core Qt6::Test)
add_test(NAME DestinationRules COMMAND test_destinationrules -o -,txt -o test_destinationrules.log,txt)

add_executable(test_transferpreflight test_transferpreflight.cpp ../src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ../src/filehash.cpp ../src/moverecheck.cpp ../src/pathsafety.cpp ../src/vfs.cpp
    ../src/atomicfile.cpp ../src/transferplan.cpp ../src/treesnapshot.cpp)
target_include_directories(test_transferpreflight PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_transferpreflight PRIVATE Qt6::Core Qt6::Test)
add_test(NAME TransferPreflight COMMAND test_transferpreflight -o -,txt -o test_transferpreflight.log,txt)

# The name column's numeric-aware order, and the escape-safe payload every
# lister and the Shelf exchange. Both are pure modules, so they need no display.
add_executable(test_namesort test_namesort.cpp ../src/sortstate.cpp)
target_include_directories(test_namesort PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_namesort PRIVATE Qt6::Core Qt6::Test)
add_test(NAME NameSort COMMAND test_namesort -o -,txt -o test_namesort.log,txt)

add_executable(test_recentfiles test_recentfiles.cpp ../src/recentfiles.cpp)
target_include_directories(test_recentfiles PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_recentfiles PRIVATE Qt6::Core Qt6::Test)
add_test(NAME RecentFiles COMMAND test_recentfiles -o -,txt -o test_recentfiles.log,txt)

# Core file-operation regressions through the real window.
add_executable(test_core_regressions test_core_regressions.cpp
    ${CMAKE_SOURCE_DIR}/src/command.cpp
    ${CMAKE_SOURCE_DIR}/src/commandpalette.cpp
    ${CMAKE_SOURCE_DIR}/src/shortcutsheet.cpp
    ${CMAKE_SOURCE_DIR}/src/dirworker.cpp
    ${CMAKE_SOURCE_DIR}/src/dirmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/clipboardtofile.cpp
    ${CMAKE_SOURCE_DIR}/src/archivepaths.cpp
    ${CMAKE_SOURCE_DIR}/src/atomicfile.cpp
    ${CMAKE_SOURCE_DIR}/src/duplicatefinder.cpp
    ${CMAKE_SOURCE_DIR}/src/diskusage.cpp
    ${CMAKE_SOURCE_DIR}/src/externaltools.cpp
    ${CMAKE_SOURCE_DIR}/src/filehash.cpp
    ${CMAKE_SOURCE_DIR}/src/filelistexport.cpp
    ${CMAKE_SOURCE_DIR}/src/temporarycopy.cpp
    ${CMAKE_SOURCE_DIR}/src/fileshred.cpp
    ${CMAKE_SOURCE_DIR}/src/flatscan.cpp
    ${CMAKE_SOURCE_DIR}/src/folderviews.cpp
    ${CMAKE_SOURCE_DIR}/src/folderwatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/imagedrop.cpp
    ${CMAKE_SOURCE_DIR}/src/jobreport.cpp
    ${CMAKE_SOURCE_DIR}/src/layoutstore.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumns.cpp
    ${CMAKE_SOURCE_DIR}/src/millercolumnsview.cpp
    ${CMAKE_SOURCE_DIR}/src/shelf.cpp
    ${CMAKE_SOURCE_DIR}/src/fileops.cpp
    ${CMAKE_SOURCE_DIR}/src/destinationrules.cpp
    ${CMAKE_SOURCE_DIR}/src/filetask.cpp
    ${CMAKE_SOURCE_DIR}/src/foldercompare.cpp
    ${CMAKE_SOURCE_DIR}/src/listerdelegate.cpp
    ${CMAKE_SOURCE_DIR}/src/listergrid.cpp
    ${CMAKE_SOURCE_DIR}/src/listerview.cpp
    ${CMAKE_SOURCE_DIR}/src/listerheader.cpp
    ${CMAKE_SOURCE_DIR}/src/panel.cpp
    ${CMAKE_SOURCE_DIR}/src/renamebatch.cpp
    ${CMAKE_SOURCE_DIR}/src/searchscan.cpp
    ${CMAKE_SOURCE_DIR}/src/searchtask.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsmigration.cpp
    ${CMAKE_SOURCE_DIR}/src/settingsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/selectionstate.cpp
    ${CMAKE_SOURCE_DIR}/src/sortstate.cpp
    ${CMAKE_SOURCE_DIR}/src/shellsession.cpp
    ${CMAKE_SOURCE_DIR}/src/shellwidget.cpp
    ${CMAKE_SOURCE_DIR}/src/sshauth.cpp
    ${CMAKE_SOURCE_DIR}/src/terminallauncher.cpp
    ${CMAKE_SOURCE_DIR}/src/textdiff.cpp
    ${CMAKE_SOURCE_DIR}/src/thumbnails.cpp
    ${CMAKE_SOURCE_DIR}/src/transferplan.cpp
    ${CMAKE_SOURCE_DIR}/src/treesnapshot.cpp
    ${CMAKE_SOURCE_DIR}/src/undostack.cpp
    ${CMAKE_SOURCE_DIR}/src/redo.cpp
    ${CMAKE_SOURCE_DIR}/src/recoverybin.cpp
    ${CMAKE_SOURCE_DIR}/src/mainwindow.cpp
    ${CMAKE_SOURCE_DIR}/src/findresults.cpp
    ${CMAKE_SOURCE_DIR}/src/confirmeddelete.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfiles.cpp
    ${CMAKE_SOURCE_DIR}/src/checksummanifest.cpp
    ${CMAKE_SOURCE_DIR}/src/sessionstore.cpp
    ${CMAKE_SOURCE_DIR}/src/moverecheck.cpp
    ${CMAKE_SOURCE_DIR}/src/pathsafety.cpp
    ${CMAKE_SOURCE_DIR}/src/propertiesbatch.cpp
    ${CMAKE_SOURCE_DIR}/src/recentfolders.cpp
    ${CMAKE_SOURCE_DIR}/src/remoteuri.cpp
    ${CMAKE_SOURCE_DIR}/src/operationdialog.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_local.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_archive.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_curl.cpp
    ${CMAKE_SOURCE_DIR}/src/vfs_smb.cpp)
target_include_directories(test_core_regressions PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}" "${CURL_INCLUDE_DIR}")
target_link_libraries(test_core_regressions PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Concurrent Qt6::Test "${ARCHIVE_LIBRARY}" "${CURL_LIBRARY}")
target_compile_definitions(test_core_regressions PRIVATE LISTISTA_VERSION="test")
add_test(NAME CoreRegressions COMMAND test_core_regressions -o -,txt -o test_core_regressions.log,txt)
set_tests_properties(CoreRegressions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_dragpayload test_dragpayload.cpp)
target_include_directories(test_dragpayload PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_dragpayload PRIVATE Qt6::Core Qt6::Test)
add_test(NAME DragPayload COMMAND test_dragpayload -o -,txt -o test_dragpayload.log,txt)

# A listing that fails to reload must empty itself. The archive it was reading
# is deleted underneath it, which is how a vanished share fails in practice.
add_executable(test_modelfailure test_modelfailure.cpp
    ../src/dirmodel.cpp ../src/dirworker.cpp ../src/vfs.cpp ../src/vfs_local.cpp
    ../src/vfs_archive.cpp ../src/archivepaths.cpp ../src/atomicfile.cpp
    ../src/flatscan.cpp ../src/thumbnails.cpp ../src/sortstate.cpp
    ../src/clipboardtofile.cpp ../src/diskusage.cpp)
target_include_directories(test_modelfailure PRIVATE ${CMAKE_SOURCE_DIR}/src
    "${ARCHIVE_INCLUDE_DIR}")
target_link_libraries(test_modelfailure PRIVATE Qt6::Core Qt6::Gui Qt6::Concurrent
    Qt6::Test "${ARCHIVE_LIBRARY}")
add_test(NAME ModelFailure COMMAND test_modelfailure -o -,txt -o test_modelfailure.log,txt)
set_tests_properties(ModelFailure PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Every test target that compiles fileops.cpp also needs the platform trash
# bridge on macOS (Objective-C++). One loop keeps the list from drifting.
if(APPLE AND LISTISTA_PLATFORM_SOURCES)
    get_property(_listista_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_listista_target IN LISTS _listista_test_targets)
        get_target_property(_listista_sources ${_listista_target} SOURCES)
        if(NOT _listista_sources)
            continue()
        endif()
        foreach(_listista_source IN LISTS _listista_sources)
            if(_listista_source MATCHES "fileops\\.cpp$")
                target_sources(${_listista_target} PRIVATE ${LISTISTA_PLATFORM_SOURCES})
                break()
            endif()
        endforeach()
    endforeach()
endif()

