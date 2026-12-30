qt_add_library(svc_media STATIC
    AudioExporter.cpp AudioExporter.h
    CoverPicture.cpp CoverPicture.h
    FragmentCutter.cpp FragmentCutter.h
    FrameGrabber.cpp FrameGrabber.h
    KeyframeFinder.cpp KeyframeFinder.h
    KeyframeScanner.cpp KeyframeScanner.h
    MediaInput.cpp MediaInput.h
    MediaOutput.cpp MediaOutput.h
    VideoCropper.cpp VideoCropper.h
)

target_include_directories(svc_media PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(svc_media
    PUBLIC svc_core Qt6::Core
    PRIVATE FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil FFmpeg::swscale
)
