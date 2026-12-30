qt_add_executable(simple-video-cutter
    main.cpp
    FramePreviewProvider.cpp FramePreviewProvider.h
)

set_target_properties(simple-video-cutter PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.andrew2020wit.simple-video-cutter
    MACOSX_BUNDLE_BUNDLE_NAME "Simple Video Cutter"
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    OUTPUT_NAME simple-video-cutter
)

target_compile_definitions(simple-video-cutter PRIVATE SVC_VERSION="${PROJECT_VERSION}")

if(MSVC)
    # Qt headers used by the generated QML type registration code trigger "unreachable code".
    target_compile_options(simple-video-cutter PRIVATE /wd4702)
endif()

qt_add_qml_module(simple-video-cutter
    URI SimpleVideoCutter
    VERSION 1.0
    QML_FILES
        qml/CropIcon.qml
        qml/CropSelection.qml
        qml/Main.qml
        qml/Timeline.qml
        qml/TimeValue.qml
    SOURCES
        AppController.cpp AppController.h
        MpvObject.cpp MpvObject.h
)

target_link_libraries(simple-video-cutter PRIVATE
    svc_core
    svc_media
    Mpv::Mpv
    Qt6::Gui
    Qt6::OpenGL
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
)

svc_copy_runtime_dlls(simple-video-cutter)

# The application icon (P-11), generated from packaging/icons/simple-video-cutter.svg by scripts/make-icons.ps1.
set(SVC_ICON_DIR ${PROJECT_SOURCE_DIR}/packaging/icons)

if(WIN32)
    # IDI_ICON1 is also the window icon: Qt takes it from the executable.
    file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/simple-video-cutter.rc
        CONTENT "IDI_ICON1 ICON \"${SVC_ICON_DIR}/simple-video-cutter.ico\"\n")
    target_sources(simple-video-cutter PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/simple-video-cutter.rc)
elseif(APPLE)
    set_source_files_properties(${SVC_ICON_DIR}/simple-video-cutter.icns PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources)
    target_sources(simple-video-cutter PRIVATE ${SVC_ICON_DIR}/simple-video-cutter.icns)
    set_target_properties(simple-video-cutter PROPERTIES MACOSX_BUNDLE_ICON_FILE simple-video-cutter.icns)
else()
    qt_add_resources(simple-video-cutter icons
        PREFIX /icons
        BASE ${SVC_ICON_DIR}/png
        FILES
            ${SVC_ICON_DIR}/png/16.png
            ${SVC_ICON_DIR}/png/24.png
            ${SVC_ICON_DIR}/png/32.png
            ${SVC_ICON_DIR}/png/48.png
            ${SVC_ICON_DIR}/png/64.png
            ${SVC_ICON_DIR}/png/128.png
            ${SVC_ICON_DIR}/png/256.png
    )
endif()

include(GNUInstallDirs)

install(TARGETS simple-video-cutter
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

# Qt libraries, plugins and QML modules: windeployqt / macdeployqt. On Linux the AppImage is assembled by
# linuxdeploy (scripts/package-linux.sh), and distribution packages use the system Qt.
if(WIN32 OR APPLE)
    qt_generate_deploy_qml_app_script(
        TARGET simple-video-cutter
        OUTPUT_SCRIPT deployScript
        NO_TRANSLATIONS
    )
    install(SCRIPT ${deployScript})
endif()

if(UNIX AND NOT APPLE)
    install(FILES ${PROJECT_SOURCE_DIR}/packaging/linux/simple-video-cutter.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES ${PROJECT_SOURCE_DIR}/packaging/icons/simple-video-cutter.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
endif()

if(WIN32)
    install(FILES ${SVC_RUNTIME_DLLS} DESTINATION ${CMAKE_INSTALL_BINDIR})

    # MSVC runtime, so that the portable build works without the Visual C++ Redistributable
    # (the universal CRT is part of Windows 10 and later).
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
    include(InstallRequiredSystemLibraries)
endif()

set(SVC_LICENSE_FILES ${PROJECT_SOURCE_DIR}/LICENSE ${PROJECT_SOURCE_DIR}/THIRD-PARTY.md)

if(WIN32 OR APPLE)
    install(FILES ${SVC_LICENSE_FILES} DESTINATION .)
else()
    install(FILES ${SVC_LICENSE_FILES} DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/simple-video-cutter)
endif()
