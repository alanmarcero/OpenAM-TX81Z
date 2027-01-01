cmake_minimum_required(VERSION 3.22)

if(APPLE)
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS deployment target" FORCE)
    endif()
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS Universal architectures" FORCE)
    endif()
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" OPENAM_TX81Z_VERSION)
string(STRIP "${OPENAM_TX81Z_VERSION}" OPENAM_TX81Z_VERSION)

project(OpenAM-TX81Z VERSION ${OPENAM_TX81Z_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(
        $<$<COMPILE_LANGUAGE:CXX>:/clang:-fdelayed-template-parsing>
        $<$<COMPILE_LANGUAGE:CXX>:/clang:-Wno-delayed-template-parsing-in-cxx20>)
endif()

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

option(OPENAM_TX81Z_BUILD_PLUGIN "Build JUCE plugin targets" ON)
option(OPENAM_TX81Z_BUILD_TESTS "Build CTest unit tests" ON)
option(OPENAM_TX81Z_BUILD_SHOT "Build headless screenshot tool" OFF)
option(OPENAM_TX81Z_TRADEMARK_FREE "Use OpenAM faceplate branding" ON)
set(OPENAM_TX81Z_JUCE_DIR "" CACHE PATH "Optional local JUCE source directory")
set(OPENAM_TX81Z_EMBED_ROM_PATH "" CACHE FILEPATH "Optional local 64 KB TX81Z ROM to embed privately")

# Pure C++20 hardware & DSP core (zero JUCE dependency).
add_library(tx81z_core STATIC
    third_party/ymfm/ymfm_opz.cpp
    src/hw/HD63B03XP.cpp
    src/hw/HD44780.cpp
    src/hw/Tx81zRom.cpp
    src/hw/Tx81zPatch.cpp
    src/hw/TX81ZBoard.cpp
    src/dsp/Ym2414Synth.cpp
    src/dsp/TX81ZStandaloneEngine.cpp
    src/dsp/Dx7ToTx81z.cpp
)
set_target_properties(tx81z_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(tx81z_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(tx81z_core SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ymfm)
if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(tx81z_core PRIVATE /O2 /clang:-O3)
endif()
if(NOT MSVC)
    target_compile_options(tx81z_core PRIVATE -iquote ${CMAKE_CURRENT_SOURCE_DIR} -Wall -Wextra)
    set_source_files_properties(third_party/ymfm/ymfm_opz.cpp PROPERTIES COMPILE_OPTIONS "-w")
endif()

if(OPENAM_TX81Z_BUILD_TESTS)
    enable_testing()
    foreach(t test_tx81z_rom test_tx81z_hw test_tx81z_dx7)
        add_executable(${t} tests/${t}.cpp)
        target_link_libraries(${t} PRIVATE tx81z_core)
        if(NOT MSVC)
            target_compile_options(${t} PRIVATE -iquote ${CMAKE_CURRENT_SOURCE_DIR} -Wall -Wextra)
        endif()
        add_test(NAME ${t} COMMAND ${t})
    endforeach()
    add_executable(gen_presets EXCLUDE_FROM_ALL tools/gen_presets.cpp)
    target_link_libraries(gen_presets PRIVATE tx81z_core)
endif()

if(OPENAM_TX81Z_BUILD_PLUGIN OR OPENAM_TX81Z_BUILD_SHOT)
    if(OPENAM_TX81Z_JUCE_DIR AND EXISTS "${OPENAM_TX81Z_JUCE_DIR}/CMakeLists.txt")
        message(STATUS "Using local JUCE at: ${OPENAM_TX81Z_JUCE_DIR}")
        add_subdirectory("${OPENAM_TX81Z_JUCE_DIR}" "${CMAKE_BINARY_DIR}/juce" EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        FetchContent_Declare(
            JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.9
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(JUCE)
    endif()

    include(cmake/OpenAMSuite.cmake)

    set(TX81Z_ASSET_FILES
        fonts/ArchivoCondensed-Bold.ttf
        fonts/ArchivoSemiCondensed-Bold.ttf
        fonts/Archivo-BoldItalic.ttf
        fonts/JetBrainsMono-Medium.ttf
        fonts/Michroma-Regular.ttf
        presets/Alan_M_TX81Z_Bank_A.syx
        presets/tx81z_factory_internal.syx
        presets/tx81z_factory_bank_a.syx
        presets/tx81z_factory_bank_b.syx
        presets/tx81z_factory_bank_c.syx
        presets/tx81z_factory_bank_d.syx
        presets/tx81z_factory_perfs.syx
        presets/tx81z_dx7_rom1a_4op.syx
        presets/tx81z_dx7_rom1b_4op.syx
        presets/tx81z_dx7_rom2a_4op.syx
        presets/tx81z_dx7_rom2b_4op.syx
    )
    set(TX81Z_EMBED_DEFS "")
    if(OPENAM_TX81Z_EMBED_ROM_PATH AND EXISTS "${OPENAM_TX81Z_EMBED_ROM_PATH}")
        configure_file("${OPENAM_TX81Z_EMBED_ROM_PATH}" "${CMAKE_BINARY_DIR}/embedded_tx81z_rom.bin" COPYONLY)
        list(APPEND TX81Z_ASSET_FILES "${CMAKE_BINARY_DIR}/embedded_tx81z_rom.bin")
        list(APPEND TX81Z_EMBED_DEFS OPENAM_TX81Z_HAS_EMBEDDED_ROM=1)
    endif()

    juce_add_binary_data(Tx81zAssets HEADER_NAME BinaryData.h NAMESPACE BinaryData SOURCES ${TX81Z_ASSET_FILES})
    set_target_properties(Tx81zAssets PROPERTIES POSITION_INDEPENDENT_CODE ON)

    set(TX81Z_PLUGIN_SOURCES
        src/plugin/Dt81zSpec.h
        src/plugin/Tx81zFonts.h
        src/plugin/Tx81zLookAndFeel.h
        src/plugin/faceplate/BloomPass.h
        src/plugin/faceplate/BloomPass.cpp
        src/plugin/faceplate/Tx81zFaceplate.h
        src/plugin/faceplate/Tx81zFaceplate.cpp
        src/plugin/Dt81zPanel.h
        src/plugin/Dt81zPanel.cpp
        src/plugin/SideBay.h
        src/plugin/SideBay.cpp
        src/plugin/PerfDeck.h
        src/plugin/PerfDeck.cpp
        src/plugin/PluginProcessor.h
        src/plugin/PluginProcessor.cpp
        src/plugin/PluginEditor.h
        src/plugin/PluginEditor.cpp
    )

    set(TX81Z_TM_DEF OPENAM_TX81Z_TRADEMARK_FREE=$<BOOL:${OPENAM_TX81Z_TRADEMARK_FREE}>)

    set(TX81Z_FORMATS VST3 Standalone)
    if(APPLE)
        list(APPEND TX81Z_FORMATS AU)
    elseif(UNIX)
        list(APPEND TX81Z_FORMATS LV2)
    endif()

    if(OPENAM_TX81Z_BUILD_PLUGIN)
        juce_add_plugin(OpenAM_TX81Z
            COMPANY_NAME "Alan Marcero"
            COMPANY_WEBSITE "https://github.com/alanmarcero/OpenAM-TX81Z"
            BUNDLE_ID "com.alanmarcero.openamtx81z"
            IS_SYNTH TRUE
            NEEDS_MIDI_INPUT TRUE
            NEEDS_MIDI_OUTPUT FALSE
            IS_MIDI_EFFECT FALSE
            EDITOR_WANTS_KEYBOARD_FOCUS TRUE
            COPY_PLUGIN_AFTER_BUILD FALSE
            PLUGIN_MANUFACTURER_CODE Amrc
            PLUGIN_CODE T81z
            AU_MAIN_TYPE kAudioUnitType_MusicDevice
            LV2URI "https://github.com/alanmarcero/OpenAM-TX81Z"
            FORMATS ${TX81Z_FORMATS}
            PRODUCT_NAME "OpenAM-TX81Z"
            VST3_CATEGORIES Instrument Synth
            ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
        )
        target_sources(OpenAM_TX81Z PRIVATE ${TX81Z_PLUGIN_SOURCES})
        target_compile_definitions(OpenAM_TX81Z PUBLIC
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_VST3_CAN_REPLACE_VST2=0
            JUCE_DISPLAY_SPLASH_SCREEN=0
            JUCE_REPORT_APP_USAGE=0
            ${TX81Z_TM_DEF}
            ${TX81Z_EMBED_DEFS}
        )
        target_link_libraries(OpenAM_TX81Z PRIVATE
            tx81z_core
            Tx81zAssets
            juce::juce_audio_utils
            juce::juce_audio_processors
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags
        )
        if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(OpenAM_TX81Z PUBLIC /O2 /clang:-O3)
        endif()
        if(NOT MSVC)
            target_compile_options(OpenAM_TX81Z PRIVATE -iquote ${CMAKE_CURRENT_SOURCE_DIR})
        endif()
        openam_configure_audio_drivers(OpenAM_TX81Z)
        openam_attach_low_latency_standalone(OpenAM_TX81Z "${CMAKE_CURRENT_SOURCE_DIR}/src/suite/LowLatencyStandaloneApp.cpp")
        openam_add_clap_target(OpenAM_TX81Z "com.alanmarcero.openamtx81z" instrument synthesizer stereo)
        openam_sign_macos_bundles(OpenAM_TX81Z)
    endif()

    if(OPENAM_TX81Z_BUILD_SHOT)
        juce_add_console_app(OpenAMTX81ZShot PRODUCT_NAME "OpenAMTX81ZShot")
        target_sources(OpenAMTX81ZShot PRIVATE tools/render_screenshot.cpp ${TX81Z_PLUGIN_SOURCES})
        target_compile_definitions(OpenAMTX81ZShot PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_VST3_CAN_REPLACE_VST2=0
            JUCE_DISPLAY_SPLASH_SCREEN=0
            JUCE_REPORT_APP_USAGE=0
            JucePlugin_Name="OpenAM-TX81Z"
            JucePlugin_VersionString="${OPENAM_TX81Z_VERSION}"
            JucePlugin_IsSynth=1
            JucePlugin_WantsMidiInput=1
            JucePlugin_ProducesMidiOutput=0
            JucePlugin_IsMidiEffect=0
            JucePlugin_EditorRequiresKeyboardFocus=1
            ${TX81Z_TM_DEF}
        )
        target_link_libraries(OpenAMTX81ZShot PRIVATE
            tx81z_core
            Tx81zAssets
            juce::juce_audio_utils
            juce::juce_audio_processors
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
        )
    endif()

    if(OPENAM_TX81Z_BUILD_TESTS)
        juce_add_console_app(test_tx81z_ui PRODUCT_NAME "test_tx81z_ui")
        target_sources(test_tx81z_ui PRIVATE tests/test_tx81z_ui.cpp ${TX81Z_PLUGIN_SOURCES})
        target_compile_definitions(test_tx81z_ui PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_VST3_CAN_REPLACE_VST2=0
            JUCE_DISPLAY_SPLASH_SCREEN=0
            JUCE_REPORT_APP_USAGE=0
            JucePlugin_Name="OpenAM-TX81Z"
            JucePlugin_VersionString="${OPENAM_TX81Z_VERSION}"
            JucePlugin_IsSynth=1
            JucePlugin_WantsMidiInput=1
            JucePlugin_ProducesMidiOutput=0
            JucePlugin_IsMidiEffect=0
            JucePlugin_EditorRequiresKeyboardFocus=1
            ${TX81Z_TM_DEF}
        )
        target_link_libraries(test_tx81z_ui PRIVATE
            tx81z_core
            Tx81zAssets
            juce::juce_audio_utils
            juce::juce_audio_processors
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
        )
        if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(test_tx81z_ui PRIVATE /O2 /clang:-O3)
        endif()
        add_test(NAME test_tx81z_ui COMMAND test_tx81z_ui)
    endif()
endif()
