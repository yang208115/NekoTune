cmake_minimum_required(VERSION 3.28)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(NekoTuneAudioEngine LANGUAGES CXX)
endif()

add_library(nekotune_audio_engine STATIC
    dsp_chain.cpp
    convolution.cpp
    extension_dsp.cpp
    builtin_effects.cpp
    equalizer.cpp
    eq_presets.cpp
    apo_preset.cpp
    ebu_r128.cpp
    true_peak.cpp
    spsc_pcm_ring.cpp
    pull_audio_stream.cpp
    signal_telemetry.cpp
    native_audio_output_device.cpp
)
target_compile_features(nekotune_audio_engine PUBLIC cxx_std_20)
target_include_directories(nekotune_audio_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/include")
target_include_directories(nekotune_audio_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
set_target_properties(nekotune_audio_engine PROPERTIES
    CXX_EXTENSIONS OFF AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)

find_package(Threads REQUIRED)
target_link_libraries(nekotune_audio_engine PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
if(UNIX AND NOT APPLE)
    target_link_libraries(nekotune_audio_engine PRIVATE m)
elseif(APPLE)
    find_library(CORE_FOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
    find_library(CORE_AUDIO_FRAMEWORK CoreAudio REQUIRED)
    find_library(AUDIO_TOOLBOX_FRAMEWORK AudioToolbox REQUIRED)
    target_link_libraries(nekotune_audio_engine PRIVATE
        "${CORE_FOUNDATION_FRAMEWORK}" "${CORE_AUDIO_FRAMEWORK}" "${AUDIO_TOOLBOX_FRAMEWORK}")
endif()
