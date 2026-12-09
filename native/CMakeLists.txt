cmake_minimum_required(VERSION 3.21)
project(Openit VERSION 3.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Svg Network Pdf PdfWidgets OPTIONAL_COMPONENTS Qml)

add_library(openit_widgets STATIC
    applicationmenu.cpp
    appearance.cpp
    assistantapi.cpp
    assistantattachments.cpp
    assistanthistory.cpp
    chatgptauth.cpp
    chatgptresponses.cpp
    chatgptsidebar.cpp
    copilotprovider.cpp
    copilotsetup.cpp
    document.cpp
    documentrail.cpp
    documenttoolbar.cpp
    horizontaltabs.cpp
    interface_language.cpp
    mainwindow.cpp
    mainwindow_assistant.cpp
    markdowncommands.cpp
    markdowneditor.cpp
    markdownpane.cpp
    mermaid.cpp
    officeviewer.cpp
    pdfannotations.cpp
    pdfviewer.cpp
    previewediting.cpp
    readingguide.cpp
    readingmarks.cpp
    sourcepreview.cpp
    standalonehtml.cpp
    svgpreview.cpp
    theme.cpp
    titlebar.cpp
    toolbaricons.cpp
    workspaces.cpp
)
target_link_libraries(openit_widgets PUBLIC Qt6::Widgets Qt6::Svg Qt6::Network Qt6::Pdf Qt6::PdfWidgets)
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
    set(openit_zlib_target ZLIB::ZLIB)
else()
    find_package(Qt6ZlibPrivate CONFIG REQUIRED)
    set(openit_zlib_target Qt6::ZlibPrivate)
endif()
target_sources(openit_widgets PRIVATE officepackage.cpp officewriter.cpp)
target_link_libraries(openit_widgets PRIVATE ${openit_zlib_target})
if(TARGET Qt6::Qml)
    target_link_libraries(openit_widgets PRIVATE Qt6::Qml)
    target_compile_definitions(openit_widgets PRIVATE OPENIT_SOURCE_HIGHLIGHT_JS)
    set(syntax_root "${CMAKE_CURRENT_SOURCE_DIR}/../vendor")
    file(GLOB syntax_languages CONFIGURE_DEPENDS "${syntax_root}/langs/*.min.js")
    qt_add_resources(openit_widgets openit_syntax PREFIX "/openit/syntax" BASE "${syntax_root}"
        FILES "${syntax_root}/highlight.min.js" ${syntax_languages})
endif()
if(MSVC)
    target_compile_options(openit_widgets PUBLIC /utf-8 /W4)
endif()
if(WIN32)
    target_link_libraries(openit_widgets PRIVATE dwmapi bcrypt crypt32)
else()
    find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
    target_link_libraries(openit_widgets PRIVATE OpenSSL::Crypto)
endif()

add_executable(Openit WIN32 main.cpp assets.qrc)
configure_file(openit_version.h.in openit_version.h @ONLY)
target_include_directories(Openit PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
if(WIN32)
    set_property(SOURCE openit.rc APPEND PROPERTY OBJECT_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/icons/openit.ico" "${CMAKE_CURRENT_BINARY_DIR}/openit_version.h")
    target_sources(Openit PRIVATE openit.rc)
endif()
target_link_libraries(Openit PRIVATE openit_widgets Qt6::Network)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(Openit PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    install(TARGETS Openit RUNTIME DESTINATION bin)
else()
    install(TARGETS Openit RUNTIME DESTINATION . BUNDLE DESTINATION .)
endif()
if(WIN32)
    # The Qt Widgets renderer paints into a raster backing store. QML is used only as a JS engine.
    set(openit_deploy_options DEPLOY_TOOL_OPTIONS --no-system-dxc-compiler)
endif()
qt_generate_deploy_app_script(TARGET Openit OUTPUT_SCRIPT openit_deploy
    NO_UNSUPPORTED_PLATFORM_ERROR ${openit_deploy_options})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    qt_finalize_target(Openit)
endif()
install(SCRIPT ${openit_deploy})
install(FILES fonts/inter-OFL.txt fonts/vazirmatn-OFL.txt fonts/firamono-OFL.txt DESTINATION licenses/fonts)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../packaging/native-licenses/"
        DESTINATION licenses/third-party COMPONENT NativeNotices)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
    add_executable(openit_document_test document_test.cpp)
    target_link_libraries(openit_document_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_document COMMAND openit_document_test -o openit_document.txt,txt)
    add_executable(openit_office_test officepackage_test.cpp)
    target_link_libraries(openit_office_test PRIVATE openit_widgets Qt6::Test ${openit_zlib_target})
    add_test(NAME openit_office COMMAND openit_office_test -o openit_office.txt,txt)
    add_executable(openit_clipboard_test markdowneditor_test.cpp)
    target_link_libraries(openit_clipboard_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_clipboard COMMAND openit_clipboard_test -o openit_clipboard.txt,txt)
    add_executable(openit_mermaid_test mermaid_test.cpp)
    target_link_libraries(openit_mermaid_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_mermaid COMMAND openit_mermaid_test -o openit_mermaid.txt,txt)
    add_executable(openit_widgets_test widgets_test.cpp assets.qrc)
    target_link_libraries(openit_widgets_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_widgets COMMAND openit_widgets_test -o openit_widgets.txt,txt)
    add_executable(openit_chatgptresponses_test chatgptresponses_test.cpp)
    target_link_libraries(openit_chatgptresponses_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_chatgptresponses COMMAND openit_chatgptresponses_test)

    add_executable(openit_assistanthistory_test assistanthistory_test.cpp)
    target_link_libraries(openit_assistanthistory_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_assistanthistory COMMAND openit_assistanthistory_test -o openit_assistanthistory.txt,txt)

    add_executable(openit_assistantattachments_test assistantattachments_test.cpp)
    target_link_libraries(openit_assistantattachments_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_assistantattachments COMMAND openit_assistantattachments_test -o openit_assistantattachments.txt,txt)
    add_executable(openit_workspaces_test workspaces_test.cpp)
    target_link_libraries(openit_workspaces_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_workspaces COMMAND openit_workspaces_test -o openit_workspaces.txt,txt)
    add_executable(openit_readingmarks_test readingmarks_test.cpp)
    target_link_libraries(openit_readingmarks_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_readingmarks COMMAND openit_readingmarks_test -o openit_readingmarks.txt,txt)
    add_executable(openit_readingguide_test readingguide_test.cpp)
    target_link_libraries(openit_readingguide_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_readingguide COMMAND openit_readingguide_test -o openit_readingguide.txt,txt)
    add_executable(openit_previewediting_test previewediting_test.cpp)
    target_link_libraries(openit_previewediting_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_previewediting COMMAND openit_previewediting_test -o openit_previewediting.txt,txt)
    add_executable(openit_sourcepreview_test sourcepreview_test.cpp)
    target_link_libraries(openit_sourcepreview_test PRIVATE openit_widgets Qt6::Test)
    if(TARGET Qt6::Qml)
        target_compile_definitions(openit_sourcepreview_test PRIVATE OPENIT_SOURCE_HIGHLIGHT_JS)
    endif()
    add_test(NAME openit_sourcepreview COMMAND openit_sourcepreview_test -o openit_sourcepreview.txt,txt)
    add_executable(openit_svgpreview_test svgpreview_test.cpp)
    target_link_libraries(openit_svgpreview_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_svgpreview COMMAND openit_svgpreview_test -o openit_svgpreview.txt,txt)
    add_executable(openit_markdowncommands_test markdowncommands_test.cpp)
    target_link_libraries(openit_markdowncommands_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_markdowncommands COMMAND openit_markdowncommands_test -o openit_markdowncommands.txt,txt)
    add_executable(openit_applicationmenu_test applicationmenu_test.cpp)
    target_link_libraries(openit_applicationmenu_test PRIVATE openit_widgets Qt6::Test)
    add_test(NAME openit_applicationmenu COMMAND openit_applicationmenu_test -o openit_applicationmenu.txt,txt)
endif()
