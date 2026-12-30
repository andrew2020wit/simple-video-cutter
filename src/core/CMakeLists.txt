qt_add_library(svc_core STATIC
    CropArea.cpp CropArea.h
    FragmentNaming.cpp FragmentNaming.h
    FramePreview.cpp FramePreview.h
    KeyMapping.cpp KeyMapping.h
    Markers.cpp Markers.h
    TimeFormat.cpp TimeFormat.h
)

target_include_directories(svc_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(svc_core PUBLIC Qt6::Core)
