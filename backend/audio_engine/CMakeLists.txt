cmake_minimum_required(VERSION 3.28)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(NekoTuneAudioEngine LANGUAGES CXX)
endif()

add_library(nekotune_audio_engine STATIC
    dsp_chain.cpp
    equalizer.cpp
    apo_preset.cpp
    ebu_r128.cpp
    true_peak.cpp
)
target_compile_features(nekotune_audio_engine PUBLIC cxx_std_20)
target_include_directories(nekotune_audio_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
set_target_properties(nekotune_audio_engine PROPERTIES
    CXX_EXTENSIONS OFF AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
