if(NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "Only arm64-v8a is supported by the Android build")
endif()
set(_prefix "${CMAKE_SOURCE_DIR}/build/deps/android/prefix")
function(kega_android_static target name headers)
    add_library(${target} STATIC IMPORTED GLOBAL)
    set_target_properties(${target} PROPERTIES
        IMPORTED_LOCATION "${_prefix}/lib/lib${name}.a"
        INTERFACE_INCLUDE_DIRECTORIES "${_prefix}/include${headers}")
endfunction()
kega_android_static(SDL2::SDL2 SDL2 "/SDL2")
set_property(TARGET SDL2::SDL2 PROPERTY INTERFACE_LINK_LIBRARIES "android;log;OpenSLES;GLESv2;EGL;dl")
add_library(OpenSSL::Crypto SHARED IMPORTED GLOBAL)
set_target_properties(OpenSSL::Crypto PROPERTIES
    IMPORTED_LOCATION "${_prefix}/lib/libcrypto_3.so"
    INTERFACE_INCLUDE_DIRECTORIES "${_prefix}/include")
add_library(kega_video_deps INTERFACE)
foreach(lib avformat avcodec avutil)
    kega_android_static(kega_${lib} ${lib} "")
    target_link_libraries(kega_video_deps INTERFACE kega_${lib})
endforeach()
target_link_libraries(kega_video_deps INTERFACE z android log)
