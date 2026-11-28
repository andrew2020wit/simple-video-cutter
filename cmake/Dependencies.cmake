# Finds libmpv and FFmpeg and exposes them as imported targets:
#   Mpv::Mpv, FFmpeg::avformat, FFmpeg::avcodec, FFmpeg::avutil, FFmpeg::swscale
#
# Windows: prebuilt binaries in SVC_DEPS_DIR (see scripts/fetch-deps-windows.ps1).
# Linux and macOS: system packages found through pkg-config.

if(WIN32)
    set(SVC_DEPS_DIR "${CMAKE_SOURCE_DIR}/deps" CACHE PATH "Directory with prebuilt libmpv and FFmpeg")

    if(NOT EXISTS "${SVC_DEPS_DIR}/mpv/mpv.lib")
        message(FATAL_ERROR "libmpv not found in ${SVC_DEPS_DIR}/mpv: run scripts/fetch-deps-windows.ps1")
    endif()

    file(GLOB mpvDll "${SVC_DEPS_DIR}/mpv/libmpv-*.dll")
    add_library(Mpv::Mpv SHARED IMPORTED GLOBAL)
    set_target_properties(Mpv::Mpv PROPERTIES
        IMPORTED_IMPLIB "${SVC_DEPS_DIR}/mpv/mpv.lib"
        IMPORTED_LOCATION "${mpvDll}"
        INTERFACE_INCLUDE_DIRECTORIES "${SVC_DEPS_DIR}/mpv/include")

    foreach(ffmpegLibrary IN ITEMS avformat avcodec avutil swscale)
        file(GLOB ffmpegDll "${SVC_DEPS_DIR}/ffmpeg/bin/${ffmpegLibrary}-*.dll")
        add_library(FFmpeg::${ffmpegLibrary} SHARED IMPORTED GLOBAL)
        set_target_properties(FFmpeg::${ffmpegLibrary} PROPERTIES
            IMPORTED_IMPLIB "${SVC_DEPS_DIR}/ffmpeg/lib/${ffmpegLibrary}.lib"
            IMPORTED_LOCATION "${ffmpegDll}"
            INTERFACE_INCLUDE_DIRECTORIES "${SVC_DEPS_DIR}/ffmpeg/include")
    endforeach()

    # DLLs the program needs at run time: libmpv, the FFmpeg libraries in use and their dependency swresample.
    file(GLOB ffmpegDlls
        "${SVC_DEPS_DIR}/ffmpeg/bin/avformat-*.dll"
        "${SVC_DEPS_DIR}/ffmpeg/bin/avcodec-*.dll"
        "${SVC_DEPS_DIR}/ffmpeg/bin/avutil-*.dll"
        "${SVC_DEPS_DIR}/ffmpeg/bin/swscale-*.dll"
        "${SVC_DEPS_DIR}/ffmpeg/bin/swresample-*.dll")
    set(SVC_RUNTIME_DLLS ${mpvDll} ${ffmpegDlls})
else()
    find_package(PkgConfig REQUIRED)

    if(APPLE)
        # Homebrew's mpv.pc requires libarchive, which Homebrew keeps out of the pkg-config search path (keg-only:
        # macOS has a libarchive of its own); without it pkg-config gives no compiler and linker flags for mpv.
        execute_process(COMMAND brew --prefix libarchive
            OUTPUT_VARIABLE libarchivePrefix OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

        if(libarchivePrefix AND EXISTS "${libarchivePrefix}/lib/pkgconfig")
            if(DEFINED ENV{PKG_CONFIG_PATH} AND NOT "$ENV{PKG_CONFIG_PATH}" STREQUAL "")
                set(ENV{PKG_CONFIG_PATH} "${libarchivePrefix}/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
            else()
                set(ENV{PKG_CONFIG_PATH} "${libarchivePrefix}/lib/pkgconfig")
            endif()
        endif()
    endif()

    pkg_check_modules(SVC_MPV REQUIRED IMPORTED_TARGET GLOBAL mpv)
    add_library(Mpv::Mpv ALIAS PkgConfig::SVC_MPV)

    foreach(ffmpegLibrary IN ITEMS avformat avcodec avutil swscale)
        pkg_check_modules(SVC_${ffmpegLibrary} REQUIRED IMPORTED_TARGET GLOBAL lib${ffmpegLibrary})
        add_library(FFmpeg::${ffmpegLibrary} ALIAS PkgConfig::SVC_${ffmpegLibrary})
    endforeach()

    set(SVC_RUNTIME_DLLS "")
endif()

# Copies libmpv and FFmpeg DLLs next to a target's executable (Windows only).
function(svc_copy_runtime_dlls target)
    if(SVC_RUNTIME_DLLS)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SVC_RUNTIME_DLLS} $<TARGET_FILE_DIR:${target}>)
    endif()
endfunction()
