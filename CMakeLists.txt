cmake_minimum_required(VERSION 3.22)

# macOS : binaire universel (Apple Silicon + Intel), comme venom
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
endif()

project(streamm VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(STREAMM_TESTS "Construire les tests" ON)
option(STREAMM_AAX "Construire le format AAX (Windows / macOS, SDK AAX fourni par JUCE 8)" ON)

# ---------------------------------------------------------------- coeur (sans JUCE) : transport, convertisseur, moteur
add_library(streamm_core STATIC
    core/src/Protocol.cpp
    core/src/SharedMemory.cpp
    core/src/StreamWriter.cpp
    core/src/Resampler.cpp
    core/src/StreamPipeline.cpp)
target_include_directories(streamm_core PUBLIC core/include)
find_package(Threads REQUIRED)
target_link_libraries(streamm_core PUBLIC Threads::Threads)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(streamm_core PUBLIC rt)
endif()
if(MSVC)
    target_compile_options(streamm_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(streamm_core PRIVATE -Wall -Wextra -Wno-stringop-truncation)
endif()

if(STREAMM_TESTS)
    add_executable(streammCoreTests tests/CoreTests.cpp)
    target_link_libraries(streammCoreTests PRIVATE streamm_core)
    if(MSVC)
        target_compile_options(streammCoreTests PRIVATE /utf-8)
    endif()
endif()

# ---------------------------------------------------------------- JUCE 8.0.12
set(JUCE_PATH "" CACHE PATH "Dossier JUCE local (optionnel)")
if(NOT JUCE_PATH AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/JUCE-8.0.12/CMakeLists.txt")
    set(JUCE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/external/JUCE-8.0.12")
endif()
if(JUCE_PATH)
    add_subdirectory(${JUCE_PATH} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.12
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# module de l'ecosysteme (skin editable depuis le hub), copie de rushalaprod-cyber/ecosysteme
juce_add_module(modules/eco_skin)

set(STREAMM_FORMATS VST3)
if((WIN32 OR APPLE) AND STREAMM_AAX)
    list(APPEND STREAMM_FORMATS AAX)
endif()
if(APPLE)
    list(APPEND STREAMM_FORMATS AU)   # pour Logic Pro (le reste de la V1 vise VST3 / AAX)
endif()

# Codes provisoires : a figer avant toute sortie publique (ne plus jamais les changer ensuite)
juce_add_plugin(streamm
    COMPANY_NAME "rush"
    BUNDLE_ID "com.rush.streamm"
    PLUGIN_MANUFACTURER_CODE Rush
    PLUGIN_CODE Stmm
    FORMATS ${STREAMM_FORMATS}
    PRODUCT_NAME "streamm"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx Tools
    AU_MAIN_TYPE kAudioUnitType_Effect
    AAX_CATEGORY AAX_ePlugInCategory_None
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(streamm PRIVATE plugin/PluginProcessor.cpp plugin/PluginEditor.cpp)
target_compile_definitions(streamm PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)
if(MSVC)
    target_compile_options(streamm PRIVATE /utf-8)
endif()
target_link_libraries(streamm
    PRIVATE
        streamm_core
        eco_skin
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------- moteur compagnon
juce_add_gui_app(streammEngine
    PRODUCT_NAME "streamm Engine"
    COMPANY_NAME "rush"
    BUNDLE_ID "com.rush.streamm.engine"
    VERSION ${PROJECT_VERSION}
    PLIST_TO_MERGE "<plist><dict><key>LSUIElement</key><true/></dict></plist>")
target_sources(streammEngine PRIVATE engine/Main.cpp engine/EngineCore.cpp)
target_compile_definitions(streammEngine PRIVATE
    STREAMM_VERSION="${PROJECT_VERSION}"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:streammEngine,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:streammEngine,JUCE_VERSION>"
    JUCE_WASAPI=1
    JUCE_DIRECTSOUND=0
    JUCE_ASIO=0
    JUCE_JACK=0)
if(MSVC)
    target_compile_options(streammEngine PRIVATE /utf-8)
endif()
target_link_libraries(streammEngine
    PRIVATE
        streamm_core
        juce::juce_audio_utils
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------- test dans un hote VST3 reel
if(STREAMM_TESTS)
    juce_add_console_app(streammHostTest PRODUCT_NAME "streammHostTest")
    target_sources(streammHostTest PRIVATE tests/HostTest.cpp)
    target_compile_definitions(streammHostTest PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_PLUGINHOST_VST3=1
        STREAMM_VST3_PATH="$<TARGET_FILE_DIR:streamm>/VST3/streamm.vst3")
    if(MSVC)
        target_compile_options(streammHostTest PRIVATE /utf-8)
    endif()
    target_link_libraries(streammHostTest PRIVATE
        streamm_core
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_recommended_config_flags)
    add_dependencies(streammHostTest streamm_VST3)
endif()

# ---------------------------------------------------------------- sources du plugin compilees directement (allocations, captures)
if(STREAMM_TESTS)
    juce_add_console_app(streammUiTest PRODUCT_NAME "streammUiTest")
    target_sources(streammUiTest PRIVATE tests/UiTest.cpp plugin/PluginProcessor.cpp plugin/PluginEditor.cpp)
    target_compile_definitions(streammUiTest PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JucePlugin_Name="streamm" JucePlugin_VersionString="${PROJECT_VERSION}"
        JUCE_STANDALONE_APPLICATION=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    if(MSVC)
        target_compile_options(streammUiTest PRIVATE /utf-8)
    endif()
    target_link_libraries(streammUiTest PRIVATE
        streamm_core eco_skin
        juce::juce_audio_utils
        juce::juce_recommended_config_flags)
endif()

# ---------------------------------------------------------------- test de boucle sur une vraie machine (peripherique virtuel installe)
if(STREAMM_TESTS)
    juce_add_console_app(streammLoopTest PRODUCT_NAME "streammLoopTest")
    target_sources(streammLoopTest PRIVATE tests/LoopTest.cpp)
    target_compile_definitions(streammLoopTest PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WASAPI=1 JUCE_ASIO=0)
    if(MSVC)
        target_compile_options(streammLoopTest PRIVATE /utf-8)
    endif()
    target_link_libraries(streammLoopTest PRIVATE
        juce::juce_audio_processors juce::juce_audio_utils juce::juce_recommended_config_flags)
endif()
