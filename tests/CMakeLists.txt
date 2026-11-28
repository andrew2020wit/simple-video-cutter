function(svc_add_test name)
    qt_add_executable(${name} ${name}.cpp)
    set_target_properties(${name} PROPERTIES WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
    target_link_libraries(${name} PRIVATE svc_core svc_media Qt6::Test)
    target_compile_definitions(${name} PRIVATE SVC_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
    add_test(NAME ${name} COMMAND ${name})
    svc_copy_runtime_dlls(${name})

    if(WIN32)
        # Qt DLLs are not deployed next to test executables in the build tree.
        set_tests_properties(${name} PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}")
    endif()
endfunction()

svc_add_test(tst_markers)
svc_add_test(tst_naming)
svc_add_test(tst_misc)
svc_add_test(tst_media)
target_link_libraries(tst_media PRIVATE FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil FFmpeg::swscale)

# QML has no compile-time checks: a handler of a missing signal or an unknown property only fails when the window
# loads. qmllint checks the app's QML with the arguments of its simple-video-cutter_qmllint target; any warning fails.
add_test(NAME qmllint
    COMMAND Qt6::qmllint --max-warnings 0 @${PROJECT_BINARY_DIR}/src/app/.rcc/qmllint/simple-video-cutter.rsp)
