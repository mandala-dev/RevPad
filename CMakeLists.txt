cmake_minimum_required(VERSION 3.16)
project(RevPad LANGUAGES C CXX)

if(NOT CMAKE_SYSTEM_NAME MATCHES "^(Linux|Darwin)$")
    message(FATAL_ERROR "Use RevPad.sln for the Windows build")
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0 gmodule-no-export-2.0)

find_path(HUNSPELL_INCLUDE_DIR hunspell.h PATH_SUFFIXES hunspell REQUIRED)
find_library(HUNSPELL_LIBRARY NAMES hunspell-1.7 hunspell REQUIRED)
pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c)
pkg_check_modules(TINYXML REQUIRED IMPORTED_TARGET tinyxml2)

set(ced ext/compact_enc_det)
add_library(revpad_encoding_detection STATIC
    src/gtk/EncodingDetection.cpp
    ${ced}/compact_enc_det/compact_enc_det.cc
    ${ced}/compact_enc_det/compact_enc_det_hint_code.cc
    ${ced}/util/encodings/encodings.cc
    ${ced}/util/languages/languages.cc)
target_include_directories(revpad_encoding_detection PRIVATE ${ced})
target_compile_features(revpad_encoding_detection PRIVATE cxx_std_17)

set(sci ext/scintilla)
file(GLOB sci_core CONFIGURE_DEPENDS ${sci}/src/*.cxx)
add_library(scintilla_gtk STATIC
    ${sci_core}
    ${sci}/call/ScintillaCall.cxx
    ${sci}/gtk/PlatGTK.cxx
    ${sci}/gtk/ScintillaGTK.cxx
    ${sci}/gtk/ScintillaGTKAccessible.cxx
    ${sci}/gtk/scintilla-marshal.c)
target_compile_features(scintilla_gtk PUBLIC cxx_std_17)
target_compile_definitions(scintilla_gtk PUBLIC GTK)
target_include_directories(scintilla_gtk PUBLIC ${sci}/include PRIVATE ${sci}/src)
target_link_libraries(scintilla_gtk PUBLIC PkgConfig::GTK3)

set(lex ext/lexilla)
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${lex}/src/Lexilla.cxx")
    message(FATAL_ERROR "Initialize Lexilla with git submodule update --init ext/lexilla")
endif()
file(GLOB lex_sources CONFIGURE_DEPENDS ${lex}/lexers/*.cxx ${lex}/lexlib/*.cxx)
add_library(lexilla STATIC ${lex_sources} ${lex}/src/Lexilla.cxx
    src/CustomLexers/LexAHK.cxx
    src/CustomLexers/LexSimple.cxx
    src/CustomLexers/LexLog.cxx
    src/CustomLexers/LexSnippets.cxx)
target_compile_features(lexilla PUBLIC cxx_std_17)
target_include_directories(lexilla PUBLIC ${lex}/include PRIVATE ${lex}/lexlib ${sci}/include)

# Build the bundled EditorConfig core with its Linux configuration.
function(add_editorconfig)
    set(ec ext/editorconfig-core)
    set(HAVE_STRCASECMP 1)
    set(HAVE_STRDUP 1)
    set(HAVE_STRNDUP 1)
    set(HAVE__BOOL 1)
    set(HAVE_CONST 1)
    set(editorconfig_VERSION_MAJOR 0)
    set(editorconfig_VERSION_MINOR 11)
    set(editorconfig_VERSION_SUBMINOR 5)
    configure_file(${ec}/src/config.h.in editorconfig/config.h)
    add_library(editorconfig STATIC ${ec}/src/lib/ec_fnmatch.c ${ec}/src/lib/editorconfig.c
        ${ec}/src/lib/editorconfig_handle.c ${ec}/src/lib/ini.c ${ec}/src/lib/misc.c)
    target_include_directories(editorconfig PUBLIC ${ec}/include PRIVATE
        ${CMAKE_CURRENT_BINARY_DIR}/editorconfig ${ec}/include/editorconfig)
endfunction()
add_editorconfig()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/LanguageData.inc
    COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tools/LinuxLanguageData.py
            ${CMAKE_CURRENT_SOURCE_DIR}/src/res/Properties.ini ${CMAKE_CURRENT_SOURCE_DIR}/src/res/AutoComplete.ini
            ${CMAKE_CURRENT_SOURCE_DIR}/src/res/darktheme.ini ${CMAKE_CURRENT_BINARY_DIR}/LanguageData.inc
    DEPENDS tools/LinuxLanguageData.py src/res/Properties.ini src/res/AutoComplete.ini src/res/darktheme.ini
    VERBATIM)
# Only parameterless editing messages can be invoked by a keyboard shortcut.
set(scintilla_iface ${CMAKE_CURRENT_SOURCE_DIR}/ext/scintilla/include/Scintilla.iface)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${scintilla_iface})
file(STRINGS ${scintilla_iface} shortcut_messages REGEX "^fun void [A-Za-z0-9]+=[0-9]+\\(,\\)")
set(shortcut_table "")
foreach(message IN LISTS shortcut_messages)
    string(REGEX MATCH "^fun void ([A-Za-z0-9]+)=([0-9]+)" matched "${message}")
    string(TOUPPER "${CMAKE_MATCH_1}" message_name)
    string(APPEND shortcut_table "{\"SCI_${message_name}\", ${CMAKE_MATCH_2}},\n")
endforeach()
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/ShortcutMessages.inc CONTENT "${shortcut_table}")
set(shortcut_ini ${CMAKE_CURRENT_SOURCE_DIR}/src/res/Shortcuts.ini)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${shortcut_ini})
file(STRINGS ${shortcut_ini} virtual_keys REGEX "^VK_[A-Z0-9_]+=0x[0-9A-Fa-f]+$")
set(virtual_key_table "")
foreach(entry IN LISTS virtual_keys)
    string(REPLACE "=" "\", " entry "${entry}")
    string(APPEND virtual_key_table "{\"${entry}},\n")
endforeach()
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/VirtualKeys.inc CONTENT "${virtual_key_table}")
set(icon_dir ${CMAKE_CURRENT_BINARY_DIR}/icons)
set(icon_outputs ${icon_dir}/Icon.inc)
foreach(size 16 32 48 64 128 256)
    list(APPEND icon_outputs ${icon_dir}/${size}.png)
endforeach()
add_custom_command(OUTPUT ${icon_outputs}
    COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tools/LinuxIcons.py
            ${CMAKE_CURRENT_SOURCE_DIR}/src/res/RevPad.ico ${icon_dir}
    DEPENDS tools/LinuxIcons.py src/res/RevPad.ico
    VERBATIM)
file(STRINGS version.txt revpad_version LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS version.txt)

find_program(GLIB_COMPILE_RESOURCES glib-compile-resources)
if(NOT GLIB_COMPILE_RESOURCES)
    message(FATAL_ERROR "glib-compile-resources is required to embed the Linux ribbon artwork")
endif()
set(ribbon_manifest ${CMAKE_CURRENT_SOURCE_DIR}/src/gtk/Ribbon.gresource.xml)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ribbon_manifest})
execute_process(COMMAND ${GLIB_COMPILE_RESOURCES} ${ribbon_manifest}
                --sourcedir=${CMAKE_CURRENT_SOURCE_DIR}/src/res --generate-dependencies
                OUTPUT_VARIABLE ribbon_images OUTPUT_STRIP_TRAILING_WHITESPACE)
string(REPLACE "\n" ";" ribbon_images "${ribbon_images}")
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/RibbonResources.c
    COMMAND ${GLIB_COMPILE_RESOURCES} ${ribbon_manifest}
            --sourcedir=${CMAKE_CURRENT_SOURCE_DIR}/src/res --c-name=revpad_ribbon
            --manual-register --generate-source --target=${CMAKE_CURRENT_BINARY_DIR}/RibbonResources.c
    DEPENDS ${ribbon_manifest} ${ribbon_images}
    VERBATIM)

add_library(revpad_app STATIC
    ${CMAKE_CURRENT_BINARY_DIR}/RibbonResources.c
    ${icon_outputs}
    src/gtk/Theme.cpp
    src/gtk/Appearance.cpp
    src/gtk/Application.cpp
    src/gtk/Launch.cpp
    src/gtk/Language.cpp
    src/gtk/GitCommand.cpp
    src/gtk/GitChanges.cpp
    src/gtk/WorkspaceGit.cpp
    src/gtk/Workspace.cpp
    src/gtk/FolderSearch.cpp
    src/gtk/Functions.cpp
    src/gtk/RegexCapture.cpp
    src/gtk/FindBar.cpp
    src/gtk/FileCommands.cpp
    src/gtk/FileWatch.cpp
    src/gtk/TextFormat.cpp
    src/gtk/SessionUndo.cpp
    src/gtk/Drafts.cpp
    src/gtk/ClangLookup.cpp
    src/gtk/CodeReview.cpp
    src/gtk/DependencyView.cpp
    src/IncludeGraph.cpp
    src/gtk/ChoiceList.cpp
    src/gtk/TabSwitcher.cpp
    src/gtk/StyleConfig.cpp
    src/gtk/SnippetConfig.cpp
    src/gtk/SpellCheck.cpp
    src/gtk/UserShortcuts.cpp
    src/gtk/Ribbon.cpp
    src/gtk/Preferences.cpp
    src/gtk/Print.cpp
    src/gtk/Peek.cpp
    src/gtk/NavigationTrail.cpp
    src/gtk/SortLines.cpp
    src/gtk/Whitespace.cpp
    src/gtk/TextMarks.cpp
    src/gtk/EditorMenu.cpp
    src/gtk/EditCommands.cpp
    src/gtk/FormattedClipboard.cpp
    src/gtk/ClipboardHistory.cpp
    ext/tinyexpr/tinyexpr.c
    src/gtk/Completion.cpp
    src/gtk/ScannerLinux.cpp
    src/Review/ProjectTools.cpp
    src/Review/Scanner.cpp
    src/GitDiff.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/LanguageData.inc)
target_compile_definitions(revpad_app PRIVATE REVPAD_VERSION="${revpad_version}")
target_compile_features(revpad_app PUBLIC cxx_std_20)
target_include_directories(revpad_app PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_include_directories(revpad_app PRIVATE ${HUNSPELL_INCLUDE_DIR})
target_link_libraries(revpad_app PRIVATE ${HUNSPELL_LIBRARY})
target_link_libraries(revpad_app PUBLIC scintilla_gtk PRIVATE lexilla revpad_encoding_detection editorconfig PkgConfig::JSONC PkgConfig::TINYXML)

if(APPLE)
    set(engine_dir "${CMAKE_CURRENT_BINARY_DIR}/RevPad.app/Contents/Resources/cppcheck")
else()
    set(engine_dir "${CMAKE_CURRENT_BINARY_DIR}/libexec/revpad/cppcheck")
endif()
set(engine_files "${engine_dir}/cppcheck" "${engine_dir}/cfg/std.cfg"
    "${engine_dir}/COPYING" "${engine_dir}/NOTICES.txt")
add_custom_command(OUTPUT ${engine_files}
    COMMAND "${CMAKE_COMMAND}" -E env "CC=${CMAKE_C_COMPILER}" "CXX=${CMAKE_CXX_COMPILER}"
        bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/BuildLinuxReviewEngine.sh"
        "${CMAKE_CURRENT_BINARY_DIR}" "${engine_dir}" "${CMAKE_COMMAND}"
    DEPENDS tools/BuildLinuxReviewEngine.sh
    VERBATIM)
add_custom_target(revpad_review_engine DEPENDS ${engine_files})

if(APPLE)
    enable_language(OBJCXX)
    target_sources(revpad_app PRIVATE src/gtk/MacClipboard.mm)
    find_program(ICONUTIL iconutil REQUIRED)
    set(mac_icon ${CMAKE_CURRENT_BINARY_DIR}/RevPad.icns)
    set(iconset ${CMAKE_CURRENT_BINARY_DIR}/RevPad.iconset)
    add_custom_command(OUTPUT ${mac_icon}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${iconset}
        COMMAND ${CMAKE_COMMAND} -E copy ${icon_dir}/16.png ${iconset}/icon_16x16.png
        COMMAND ${CMAKE_COMMAND} -E copy ${icon_dir}/32.png ${iconset}/icon_16x16@2x.png
        COMMAND ${CMAKE_COMMAND} -E copy ${icon_dir}/32.png ${iconset}/icon_32x32.png
        COMMAND ${CMAKE_COMMAND} -E copy ${icon_dir}/64.png ${iconset}/icon_32x32@2x.png
        COMMAND ${CMAKE_COMMAND} -E copy ${icon_dir}/128.png ${iconset}/icon_128x128.png
        COMMAND ${CMAKE_COMMAND} -E copy ${icon_dir}/256.png ${iconset}/icon_128x128@2x.png
        COMMAND ${CMAKE_COMMAND} -E copy ${icon_dir}/256.png ${iconset}/icon_256x256.png
        COMMAND ${ICONUTIL} -c icns -o ${mac_icon} ${iconset}
        DEPENDS ${icon_outputs}
        VERBATIM)
    set_source_files_properties(${mac_icon} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    add_executable(revpad MACOSX_BUNDLE src/gtk/Main.cpp ${mac_icon})
    set_target_properties(revpad PROPERTIES
        OUTPUT_NAME RevPad
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in
        MACOSX_BUNDLE_GUI_IDENTIFIER org.revpad.Editor
        MACOSX_BUNDLE_BUNDLE_NAME RevPad
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${revpad_version}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${revpad_version}")
    install(TARGETS revpad BUNDLE DESTINATION .)
    pkg_get_variable(pixbuf_query gdk-pixbuf-2.0 gdk_pixbuf_query_loaders)
    pkg_get_variable(pixbuf_abi gdk-pixbuf-2.0 gdk_pixbuf_binary_version)
    pkg_get_variable(svg_libdir librsvg-2.0 libdir)
    pkg_get_variable(mime_prefix shared-mime-info prefix)
    find_path(REVPAD_MIME_ROOT mime.cache HINTS "${mime_prefix}" /opt/homebrew /usr/local
        PATH_SUFFIXES share/mime)
    set(svg_loader "${svg_libdir}/gdk-pixbuf-2.0/${pixbuf_abi}/loaders/libpixbufloader_svg.so")
    get_filename_component(pixbuf_bin_dir "${pixbuf_query}" DIRECTORY)
    get_filename_component(pixbuf_prefix "${pixbuf_bin_dir}" DIRECTORY)
    configure_file(packaging/macos/BundleRuntime.cmake.in BundleRuntime.cmake @ONLY)
    install(FILES LICENSE DESTINATION RevPad.app/Contents/Resources/licenses)
    install(FILES ext/tinyexpr/LICENSE DESTINATION RevPad.app/Contents/Resources/licenses RENAME tinyexpr-LICENSE)
    install(FILES ${ced}/LICENSE DESTINATION RevPad.app/Contents/Resources/licenses RENAME compact-encoding-detector-LICENSE)
    install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/BundleRuntime.cmake")
else()
    add_executable(revpad src/gtk/Main.cpp)
    install(DIRECTORY "${engine_dir}/" DESTINATION libexec/revpad/cppcheck USE_SOURCE_PERMISSIONS)
    include(GNUInstallDirs)
    install(FILES ext/tinyexpr/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/revpad RENAME tinyexpr-LICENSE)
    install(FILES ${ced}/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/revpad RENAME compact-encoding-detector-LICENSE)
    install(TARGETS revpad RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES packaging/linux/org.revpad.Editor.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    foreach(size 16 32 48 64 128 256)
        install(FILES ${icon_dir}/${size}.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps
            RENAME org.revpad.Editor.png)
    endforeach()
endif()
add_dependencies(revpad revpad_review_engine)
target_link_libraries(revpad PRIVATE revpad_app)

option(REVPAD_BUILD_TESTS "Build GTK editor regression tests" OFF)
if(REVPAD_BUILD_TESTS)
    enable_testing()
    add_executable(revpad_review_regression tools/fixtures/ReviewRegression.cpp)
    target_include_directories(revpad_review_regression PRIVATE src/Review)
    target_link_libraries(revpad_review_regression PRIVATE revpad_app)
    add_executable(revpad_gtk_regression tools/fixtures/LinuxEditorRegression.cpp)
    target_link_libraries(revpad_gtk_regression PRIVATE revpad_app)
    add_test(NAME project_tools COMMAND revpad_gtk_regression --projects)
    set_tests_properties(project_tools PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240)
    if(APPLE)
        add_test(NAME macos_editor COMMAND revpad_gtk_regression)
        add_test(NAME macos_session COMMAND revpad_gtk_regression --session)
        add_test(NAME macos_version COMMAND revpad --version)
        set_tests_properties(macos_editor macos_session PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 45)
    else()
        add_dependencies(revpad_gtk_regression revpad_review_engine)
        add_test(NAME linux_review COMMAND revpad_gtk_regression --review)
        set_tests_properties(linux_review PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 45)
        add_test(NAME linux_editor COMMAND revpad_gtk_regression)
        add_test(NAME linux_session COMMAND revpad_gtk_regression --session)
        find_program(DBUS_RUN_SESSION dbus-run-session)
        if(DBUS_RUN_SESSION)
            add_test(NAME linux_command_line COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:revpad_gtk_regression> --command-line)
            set_tests_properties(linux_command_line PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
        endif()
        set_tests_properties(linux_editor linux_session PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 45)
    endif()
endif()
