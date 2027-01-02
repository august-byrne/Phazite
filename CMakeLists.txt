# Phazite: an open-source DAW (AGPL-3.0) built on JUCE.
#
# Configure and build through the presets, with the same two commands on every OS:
#   cmake --preset windows-debug
#   cmake --build --preset windows-debug
# `cmake --list-presets` shows the presets available on the current machine.

cmake_minimum_required(VERSION 3.28...4.4)

project(Phazite VERSION 0.1.0 LANGUAGES C CXX)   # JUCE needs the C language enabled as well

include("${CMAKE_CURRENT_LIST_DIR}/cmake/PhaziteHelpers.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/cmake/PhaziteNotices.cmake")

# Phazite's copyright notice, and where its source code and its releases are: the About box, the installer, the app's version
# information, NOTICES.txt and the update check say them (src/model/engine/AppInfo.h, src/services/Updates.h).
set(PHAZITE_COPYRIGHT "Copyright (C) 2026 the Phazite contributors")
set(PHAZITE_SOURCE_URL "https://github.com/august-byrne/Phazite")

if(WIN32 AND NOT MSVC)
    message(FATAL_ERROR "On Windows, configure through the windows-* presets (MSVC). "
                        "This configure found ${CMAKE_CXX_COMPILER_ID} instead.")
endif()

# --- MSVC settings. They only affect targets created after this point; other compilers ignore them. ---
# Static C runtime: the app runs without a VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# Debug info inside each .obj (/Z7) instead of one shared .pdb that parallel compiles queue up for.
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
# Phazite uses no C++20 modules, so its files aren't scanned for them: the scan reads each file through the preprocessor
# once more before compiling it, and without the compiler cache that CI uses (ccache).
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(MSVC)
    message(STATUS "Phazite: MSVC ${CMAKE_CXX_COMPILER_VERSION} from ${VS_INSTALLATION_PATH}, "
                   "Windows SDK ${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")

    # RelWithDebInfo (the windows-profile preset) is Release with symbols: it inlines as much as Release does (CMake's
    # default for it is /Ob1) and links as Release does (CMake's default links it incrementally, which sends every call
    # through a jump stub and turns /OPT off), so that it plays, and measures, as Release does.
    string(REPLACE "/Ob1" "/Ob2" CMAKE_C_FLAGS_RELWITHDEBINFO "${CMAKE_C_FLAGS_RELWITHDEBINFO}")
    string(REPLACE "/Ob1" "/Ob2" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")

    foreach(_phazite_kind EXE SHARED MODULE)
        set(_phazite_flags "${CMAKE_${_phazite_kind}_LINKER_FLAGS_RELWITHDEBINFO}")

        if(NOT _phazite_flags MATCHES "/INCREMENTAL:NO")
            string(REGEX REPLACE "/INCREMENTAL(:YES)?" "/INCREMENTAL:NO" _phazite_flags "${_phazite_flags}")
        endif()

        set(CMAKE_${_phazite_kind}_LINKER_FLAGS_RELWITHDEBINFO "${_phazite_flags} /OPT:REF /OPT:ICF")
    endforeach()

    # MSVC optimizes nothing unless it is told to, so a Debug build's flags needn't tell it not to (/Od, /Ob0): with them, it
    # would warn for every file of a library that is optimized there too (D9025; phazite_optimize_in_debug() below).
    string(REGEX REPLACE "/O(d|b0) *" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
    string(REGEX REPLACE "/O(d|b0) *" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
endif()

# MSVC's AddressSanitizer (the windows-asan preset): memory errors in the code that only Windows builds (the sandbox's shared
# memory and bells, the helper's windows, WASAPI and ASIO) and in the rest as MSVC compiles it, as linux-asan finds them on
# Linux. Every target is built with it, the tests' VST3s too, as a process and what it loads must agree. It needs Visual
# Studio's AddressSanitizer component (tools\setup-windows.cmd installs it), and goes without MSVC's run-time checks (/RTC1,
# which it can't be used with) and incremental linking. Each program finds the sanitizer's runtime next to it.
option(PHAZITE_ADDRESS_SANITIZER "Build with MSVC's AddressSanitizer (the windows-asan preset)" OFF)

if(PHAZITE_ADDRESS_SANITIZER)
    if(NOT MSVC)
        message(FATAL_ERROR "PHAZITE_ADDRESS_SANITIZER is for MSVC; on Linux, use the linux-asan preset.")
    endif()

    get_filename_component(_phazite_msvc_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    file(GLOB PHAZITE_ASAN_RUNTIME "${_phazite_msvc_bin}/clang_rt.asan*_dynamic-x86_64.dll")

    if(NOT PHAZITE_ASAN_RUNTIME)
        message(FATAL_ERROR "MSVC's AddressSanitizer isn't installed (no clang_rt.asan_dynamic-x86_64.dll in ${_phazite_msvc_bin}). "
                            "Run tools\\setup-windows.cmd, which adds Visual Studio's C++ AddressSanitizer component.")
    endif()

    set(CMAKE_MSVC_RUNTIME_CHECKS "") # CMake's /RTC1 in Debug builds (policy CMP0184)
    add_compile_options(/fsanitize=address)
    add_link_options(/INCREMENTAL:NO)
endif()

# Puts the AddressSanitizer's runtime next to a program built with it.
function(phazite_add_sanitizer_runtime target)
    if(PHAZITE_ADDRESS_SANITIZER)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${PHAZITE_ASAN_RUNTIME} "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
    endif()
endfunction()

# Has a program say, or its linker, which function is where in its file, by which a report of its crash is read
# (tools/read-crash.pl), as a release has no symbols: on Windows in a map that the linker writes, in build/<preset>/places; on
# Linux by the program's own symbols, as long as it isn't stripped, and the number of its build, by which a report and a list
# find each other. cmake/MakePlacesList.cmake makes the list of either.
function(phazite_name_places target)
    if(MSVC)
        file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/places")
        target_link_options(${target} PRIVATE "$<$<NOT:$<CONFIG:Debug>>:/MAP:${CMAKE_BINARY_DIR}/places/${target}.map>")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(${target} PRIVATE -Wl,--build-id)
    endif()
endfunction()

# JUCE builds its "juceaide" helper during configure with a second, nested CMake run that is not given
# our toolchain file. CMake reads the CMAKE_TOOLCHAIN_FILE environment variable when it creates a new
# build folder, so exporting it lets that nested run find MSVC too. CMakePresets.json sets the same
# variable; this also covers configures that don't go through the presets. JUCE workaround B3 (docs/juce-workarounds.md).
if(CMAKE_HOST_WIN32 AND CMAKE_TOOLCHAIN_FILE AND IS_ABSOLUTE "${CMAKE_TOOLCHAIN_FILE}")
    set(ENV{CMAKE_TOOLCHAIN_FILE} "${CMAKE_TOOLCHAIN_FILE}")
endif()

set(PHAZITE_MIB_PER_COMPILE_JOB 2560 CACHE STRING
    "Peak memory (MiB) assumed per compile job when limiting parallel compiles")
set(PHAZITE_MIB_PER_LINK_JOB 8192 CACHE STRING
    "Peak memory (MiB) assumed per link job when limiting parallel links")
phazite_limit_parallel_jobs(${PHAZITE_MIB_PER_COMPILE_JOB} ${PHAZITE_MIB_PER_LINK_JOB})

# --- Dependencies: JUCE, and doctest for the tests. ---
phazite_require_submodules(external/JUCE external/doctest)

set(_phazite_juceaide_dir "${CMAKE_BINARY_DIR}/external/JUCE/tools")
phazite_reset_stale_juceaide("${_phazite_juceaide_dir}")

add_subdirectory(external/JUCE EXCLUDE_FROM_ALL)   # keeps its install rules out of ours

phazite_check_juceaide_toolchain("${_phazite_juceaide_dir}")

# --- phazite_options: what every library and program of Phazite's is compiled with ---
# The C++ standard, src/ as the folder that includes start from, and JUCE's recommended warnings.
add_library(phazite_options INTERFACE)
target_include_directories(phazite_options INTERFACE src)
target_compile_features(phazite_options INTERFACE cxx_std_20)
target_link_libraries(phazite_options INTERFACE juce::juce_recommended_warning_flags)

if(MSVC)
    # A large file makes more sections than an object file holds by default, in a build with symbols (windows-profile:
    # C1128), which only a full run of CI builds: so every file's object is of the format that holds them.
    target_compile_options(phazite_options INTERFACE /bigobj)
else()
    # JUCE's recommended config flags add /MP, which MSVC refuses alongside the /showIncludes flag that
    # Ninja relies on (warning D9030 for every file). CMake's own MSVC defaults already provide the same
    # /Od, /O2 and /EHsc, so these flags are only used with GCC and Clang. JUCE workaround B2 (docs/juce-workarounds.md).
    target_link_libraries(phazite_options INTERFACE juce::juce_recommended_config_flags)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(phazite_options INTERFACE atomic)
endif()

# --- Optimized in Debug builds too ---
# The libraries that do nearly all of the work as Phazite plays, paints and makes its sounds, JUCE, the devices and what
# plays the Amp's captures: not optimized, they took most of the tests' time. Their assertions and the standard library's
# checks stay as in any Debug build; stepping through one of them in the debugger needs PHAZITE_OPTIMIZE_IN_DEBUG off.
# MSVC's run-time checks (/RTC1) can't be had with optimization: an older CMake, which keeps them among the build type's
# flags, leaves the libraries as they are. In GCC's Debug builds their warnings aren't errors: it warns falsely of
# optimized code that keeps its assertions or a sanitizer's checks (of JUCE's juce_FilterDesign.cpp, say); in every other
# build they are.
option(PHAZITE_OPTIMIZE_IN_DEBUG "Optimize JUCE, the devices and what plays the Amp's captures in Debug builds too" ON)

# Linked after phazite_options, whose flags for a Debug build it takes the place of.
add_library(phazite_optimized INTERFACE)
target_compile_options(phazite_optimized INTERFACE $<$<CONFIG:Debug>:$<IF:$<BOOL:${MSVC}>,/O2$<SEMICOLON>/Ob2,-O2>>)

function(phazite_optimize_in_debug target)
    if(PHAZITE_OPTIMIZE_IN_DEBUG AND NOT CMAKE_CXX_FLAGS_DEBUG MATCHES "/RTC")
        target_link_libraries(${target} PRIVATE phazite_optimized)
        set_target_properties(${target} PROPERTIES MSVC_RUNTIME_CHECKS "")

        if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            set_target_properties(${target} PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
        endif()
    endif()
endfunction()

# --- phazite_juce: JUCE, compiled once ---
# JUCE's modules are INTERFACE libraries that add their .cpp files to whichever target links them, so only this library
# links them (PRIVATE, as JUCE asks, which for a static library still passes their system libraries on to the programs).
# It has no file of its own. What it is compiled with, the modules' folders and the definitions (its options and the
# JUCE_MODULE_AVAILABLE_* ones), it passes on to every target that links it: JUCE's headers declare some of their classes
# by them, so that two files compiled with different ones would read one object in two ways. All JUCE options therefore go
# here, never on another target.
add_library(phazite_juce STATIC)
set_target_properties(phazite_juce PROPERTIES LINKER_LANGUAGE CXX)

target_link_libraries(phazite_juce
    PRIVATE
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_gui_extra
        juce::juce_cryptography # SHA-256, to check downloads
    PUBLIC
        phazite_options)

phazite_optimize_in_debug(phazite_juce)

target_compile_definitions(phazite_juce PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=1
    # On Linux, where this would give JUCE the web, Phazite has a stream of its own over libcurl (src/services/CurlStream.h).
    # JUCE workaround W90 (docs/juce-workarounds.md).
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    # JUCE's check that a parameter's ID fits AAX (31 characters, each once when cut there), which its comment offers to
    # turn off: a hosted plug-in's parameters have the IDs that plug-in gave them, of any length (a VST3's are numbers,
    # the tests' stand-ins' words), and Phazite is no AAX plug-in.
    JUCE_DISABLE_CAUTIOUS_PARAMETER_ID_CHECKING=1)

# In Debug builds a JUCE assertion goes through juce::Logger::writeToLog() (JUCE_LOG_ASSERTIONS, documented in
# juce_core.h), so that the current logger hears it: the app's log file records it, and the tests' harness fails the
# test it fires in (tests/TestRunner.cpp). Release builds keep JUCE's default, no assertions at all.
target_compile_definitions(phazite_juce PRIVATE $<$<CONFIG:Debug>:JUCE_LOG_ASSERTIONS=1>)

if(WIN32)
    # JUCE's headers define these anyway; defining them here as well keeps any code that includes
    # <windows.h> before JUCE consistent.
    target_compile_definitions(phazite_juce PRIVATE UNICODE _UNICODE)
    # ASIO drivers, the low-latency standard for audio interfaces on Windows. JUCE bundles Steinberg's
    # ASIO SDK 2.3.4 headers, which Phazite uses under the SDK's GPLv3 option (AGPL-compatible).
    target_compile_definitions(phazite_juce PRIVATE JUCE_ASIO=1)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # JACK beside ALSA: a low-latency server of studios', which PipeWire, most desktops' own, answers as too. Its library is
    # looked for as Phazite starts, and needn't be there. Phazite's name is what other programs see it by.
    target_compile_definitions(phazite_juce PRIVATE JUCE_JACK=1 "JUCE_JACK_CLIENT_NAME=\"Phazite\"")

    # The headers of the two libraries Phazite opens as it runs, JACK's and libcurl (src/services/CurlStream.h): a package that
    # is missing is named here, not by a compiler's error in the middle of the build.
    find_path(PHAZITE_JACK_HEADERS jack/jack.h)
    find_path(PHAZITE_CURL_HEADERS curl/curl.h)

    if(NOT PHAZITE_JACK_HEADERS OR NOT PHAZITE_CURL_HEADERS)
        message(FATAL_ERROR "Phazite builds with the headers of JACK and of libcurl (Ubuntu's packages libjack-jackd2-dev and "
                            "libcurl4-openssl-dev). docs/building.md, \"Linux and WSL2\", lists all it needs.")
    endif()
endif()

target_include_directories(phazite_juce INTERFACE $<TARGET_PROPERTY:phazite_juce,INCLUDE_DIRECTORIES>)
target_compile_definitions(phazite_juce INTERFACE $<TARGET_PROPERTY:phazite_juce,COMPILE_DEFINITIONS>)

# GCC 13 and later read `const auto& button = opt.getButtons().front();` in JUCE 9.0.5's juce_LookAndFeel_V2.cpp as a
# reference to a temporary (-Wdangling-reference, in -Wall): getButtons() returns a Span by value, but the button is in the
# options' own list, which outlives the line. Nothing dangles and JUCE's code is read-only here, so the warning is off for
# the one unit of JUCE's that includes that file, as JUCE's own hb.hh turns it off for HarfBuzz.
# JUCE workaround B1 (docs/juce-workarounds.md).
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 13)
    set_source_files_properties(external/JUCE/modules/juce_gui_basics/juce_gui_basics_2.cpp
        PROPERTIES COMPILE_OPTIONS "-Wno-dangling-reference")
endif()

# --- The layers below the window: a static library for each folder of src/, named for it ---
# What each links comes after them ("What each layer links"). phazite_text, the bottom one, is made with the strings table.

add_library(phazite_devices STATIC)

target_sources(phazite_devices PRIVATE
    src/devices/age/Age.cpp
    src/devices/age/Age.h
    src/devices/age/SurfaceNoise.cpp
    src/devices/age/SurfaceNoise.h
    src/devices/age/TapeWear.cpp
    src/devices/age/TapeWear.h
    src/devices/amp/Amp.cpp
    src/devices/amp/Amp.h
    src/devices/amp/Capture.h
    src/devices/amp/CaptureFile.cpp
    src/devices/amp/CaptureFile.h
    src/devices/amp/CaptureStage.cpp
    src/devices/amp/CaptureStage.h
    src/devices/amp/NamCapture.cpp
    src/devices/amp/RateMatch.cpp
    src/devices/amp/RateMatch.h
    src/devices/core/AudioThreads.cpp
    src/devices/core/AudioThreads.h
    src/devices/core/Clock.h
    src/devices/core/DeviceInfo.cpp
    src/devices/core/DeviceInfo.h
    src/devices/core/DeviceParameter.h
    src/devices/core/DeviceScope.h
    src/devices/core/FallingValue.h
    src/devices/core/Glide.h
    src/devices/core/LevelTrail.h
    src/devices/core/LiveValue.h
    src/devices/core/MeterValue.h
    src/devices/core/OutsideXml.cpp
    src/devices/core/OutsideXml.h
    src/devices/core/ParameterTable.h
    src/devices/core/ParameterTexts.h
    src/devices/core/Processor.h
    src/devices/core/Retiring.h
    src/devices/core/SampleSource.cpp
    src/devices/core/SampleSource.h
    src/devices/core/SampleTap.h
    src/devices/core/Spectrum.cpp
    src/devices/core/Spectrum.h
    src/devices/core/Values.h
    src/devices/core/VoicePool.h
    src/devices/delay/Delay.cpp
    src/devices/delay/Delay.h
    src/devices/drums/DrumMachines.cpp
    src/devices/drums/DrumMachines.h
    src/devices/drums/DrumRecipe.cpp
    src/devices/drums/DrumRecipe.h
    src/devices/drums/DrumSampler.cpp
    src/devices/drums/DrumSampler.h
    src/devices/drums/DrumSynthesis.cpp
    src/devices/drums/DrumSynthesis.h
    src/devices/drums/FactoryDrums.cpp
    src/devices/drums/FactoryDrums.h
    src/devices/drums/MeasuredHits.cpp
    src/devices/drums/MeasuredHits.h
    src/devices/dsp/AlignedShaper.h
    src/devices/dsp/BandPowers.cpp
    src/devices/dsp/BandPowers.h
    src/devices/dsp/ClearedSamples.h
    src/devices/dsp/CombFilter.cpp
    src/devices/dsp/CombFilter.h
    src/devices/dsp/ControlGrid.h
    src/devices/dsp/Crossover.h
    src/devices/dsp/DcBlocker.h
    src/devices/dsp/DelayLine.h
    src/devices/dsp/Envelopes.h
    src/devices/dsp/FastMath.h
    src/devices/dsp/Fft.cpp
    src/devices/dsp/Fft.h
    src/devices/dsp/Filters.cpp
    src/devices/dsp/Filters.h
    src/devices/dsp/Math.h
    src/devices/dsp/MultimodeFilter.cpp
    src/devices/dsp/MultimodeFilter.h
    src/devices/dsp/Noise.h
    src/devices/dsp/NoteValues.cpp
    src/devices/dsp/NoteValues.h
    src/devices/dsp/Oscillators.cpp
    src/devices/dsp/Oscillators.h
    src/devices/dsp/Oversampling.cpp
    src/devices/dsp/Oversampling.h
    src/devices/dsp/PartitionedConvolution.cpp
    src/devices/dsp/PartitionedConvolution.h
    src/devices/dsp/PolyphaseReader.cpp
    src/devices/dsp/PolyphaseReader.h
    src/devices/dsp/Random.h
    src/devices/dsp/Saturation.cpp
    src/devices/dsp/Saturation.h
    src/devices/dsp/SincReader.cpp
    src/devices/dsp/SincReader.h
    src/devices/dsp/SpectralLoop.cpp
    src/devices/dsp/SpectralLoop.h
    src/devices/dsp/SplitFft.cpp
    src/devices/dsp/SplitFft.h
    src/devices/dsp/StagedConvolution.cpp
    src/devices/dsp/StagedConvolution.h
    src/devices/dsp/SyncedLfo.h
    src/devices/dynamics/Compressor.cpp
    src/devices/dynamics/Compressor.h
    src/devices/dynamics/DynamicsCurve.cpp
    src/devices/dynamics/DynamicsCurve.h
    src/devices/dynamics/Limiter.cpp
    src/devices/dynamics/Limiter.h
    src/devices/dynamics/Multiband.cpp
    src/devices/dynamics/Multiband.h
    src/devices/dynamics/TruePeak.cpp
    src/devices/dynamics/TruePeak.h
    src/devices/eq/Equalizer.cpp
    src/devices/eq/Equalizer.h
    src/devices/eq/LinearPhase.cpp
    src/devices/eq/LinearPhase.h
    src/devices/filter/FilterEffect.cpp
    src/devices/filter/FilterEffect.h
    src/devices/fm/FmSynth.cpp
    src/devices/fm/FmSynth.h
    src/devices/modulation/Modulation.cpp
    src/devices/modulation/Modulation.h
    src/devices/modulation/Modulators.cpp
    src/devices/modulation/Modulators.h
    src/devices/motion/Chorus.cpp
    src/devices/motion/Chorus.h
    src/devices/motion/Flanger.cpp
    src/devices/motion/Flanger.h
    src/devices/motion/Motion.cpp
    src/devices/motion/Motion.h
    src/devices/motion/Phaser.cpp
    src/devices/motion/Phaser.h
    src/devices/motion/SafeBass.h
    src/devices/reverb/ImpulseResponse.cpp
    src/devices/reverb/ImpulseResponse.h
    src/devices/reverb/ImpulseSpace.cpp
    src/devices/reverb/ImpulseSpace.h
    src/devices/reverb/Reverb.cpp
    src/devices/reverb/Reverb.h
    src/devices/sampler/FactorySamples.cpp
    src/devices/sampler/FactorySamples.h
    src/devices/sampler/HeldNote.cpp
    src/devices/sampler/HeldNote.h
    src/devices/sampler/MeasuredInstrument.cpp
    src/devices/sampler/MeasuredInstrument.h
    src/devices/sampler/MeasuredNote.cpp
    src/devices/sampler/MeasuredNote.h
    src/devices/sampler/SampleAnalysis.cpp
    src/devices/sampler/SampleAnalysis.h
    src/devices/sampler/Sampler.cpp
    src/devices/sampler/Sampler.h
    src/devices/sampler/SamplerInstrument.cpp
    src/devices/sampler/SamplerInstrument.h
    src/devices/saturation/Saturator.cpp
    src/devices/saturation/Saturator.h
    src/devices/stereo/Stereo.cpp
    src/devices/stereo/Stereo.h
    src/devices/stretch/RubberBandLibrary.cpp
    src/devices/stretch/Stretch.cpp
    src/devices/stretch/Stretch.h
    src/devices/synth/Synth.cpp
    src/devices/synth/Synth.h
    src/devices/time/Time.cpp
    src/devices/time/Time.h
    src/devices/tuner/PitchDetector.cpp
    src/devices/tuner/PitchDetector.h
    src/devices/tuner/Tuner.cpp
    src/devices/tuner/Tuner.h
    src/devices/vocoder/Vocoder.cpp
    src/devices/vocoder/Vocoder.h
    src/devices/wavetable/FactoryWavetables.cpp
    src/devices/wavetable/FactoryWavetables.h
    src/devices/wavetable/Wavetable.cpp
    src/devices/wavetable/Wavetable.h)

add_library(phazite_engine STATIC)

target_sources(phazite_engine PRIVATE
    src/engine/analysis/MixMeter.cpp
    src/engine/analysis/MixMeter.h
    src/engine/audio/AudioFile.cpp
    src/engine/audio/AudioFile.h
    src/engine/audio/AudioRegion.cpp
    src/engine/audio/AudioRegion.h
    src/engine/audio/FileReader.cpp
    src/engine/audio/FileReader.h
    src/engine/audio/RecordingFile.cpp
    src/engine/audio/RecordingFile.h
    src/engine/audio/Resampler.cpp
    src/engine/audio/Resampler.h
    src/engine/automation/Curve.cpp
    src/engine/automation/Curve.h
    src/engine/core/Engine.cpp
    src/engine/core/EngineAhead.cpp
    src/engine/core/Engine.h
    src/engine/core/EnginePlayhead.cpp
    src/engine/core/EngineStrips.cpp
    src/engine/core/EngineTransport.cpp
    src/engine/core/EventQueue.h
    src/engine/core/FixedList.h
    src/engine/core/Handover.h
    src/engine/core/LiveInput.cpp
    src/engine/core/LiveInput.h
    src/engine/core/Plan.h
    src/engine/core/PlanEnd.cpp
    src/engine/core/PlanEnd.h
    src/engine/core/PlanSwitch.cpp
    src/engine/core/PlanSwitch.h
    src/engine/core/PlayheadClock.cpp
    src/engine/core/PlayheadClock.h
    src/engine/core/Recording.cpp
    src/engine/core/Recording.h
    src/engine/core/RenderAhead.h
    src/engine/core/TempoMap.cpp
    src/engine/core/TempoMap.h
    src/engine/core/Workers.cpp
    src/engine/core/Workers.h
    src/engine/modulation/ModulatorNode.cpp
    src/engine/modulation/ModulatorNode.h
    src/engine/nodes/AheadSound.cpp
    src/engine/nodes/AheadSound.h
    src/engine/nodes/Channel.cpp
    src/engine/nodes/Channel.h
    src/engine/nodes/Comparison.cpp
    src/engine/nodes/Comparison.h
    src/engine/nodes/Container.cpp
    src/engine/nodes/Container.h
    src/engine/nodes/DeviceNode.cpp
    src/engine/nodes/DeviceNode.h
    src/engine/nodes/DeviceRunner.cpp
    src/engine/nodes/DeviceRunner.h
    src/engine/nodes/LevelMeter.cpp
    src/engine/nodes/LevelMeter.h
    src/engine/nodes/LoudnessMeter.cpp
    src/engine/nodes/LoudnessMeter.h
    src/engine/nodes/NoteSequence.cpp
    src/engine/nodes/NoteSequence.h
    src/engine/nodes/PartOutput.h
    src/engine/nodes/Strip.cpp
    src/engine/nodes/Strip.h
    src/engine/transport/Click.cpp
    src/engine/transport/Click.h
    src/engine/transport/Metronome.cpp
    src/engine/transport/Metronome.h
    src/engine/transport/TransportRequests.cpp
    src/engine/transport/TransportRequests.h)

# What Phazite and the helpers that host plug-ins share, engine-neutral.
add_library(phazite_sandbox STATIC)

target_sources(phazite_sandbox PRIVATE
    src/sandbox/client/Helper.cpp
    src/sandbox/client/Helper.h
    src/sandbox/client/HelperProcess.h
    src/sandbox/client/RemoteInstance.cpp
    src/sandbox/client/RemoteInstance.h
    src/sandbox/core/BlockChannel.cpp
    src/sandbox/core/BlockChannel.h
    src/sandbox/core/Messages.cpp
    src/sandbox/core/Messages.h
    src/sandbox/core/PluginInfo.cpp
    src/sandbox/core/PluginInfo.h
    src/sandbox/core/Protocol.h
    src/sandbox/core/SharedMemory.cpp
    src/sandbox/core/SharedMemory.h
    src/sandbox/core/Vst3State.cpp
    src/sandbox/core/Vst3State.h)

# What each operating system has a file of its own for: a helper's process (src/sandbox/client/HelperProcess.h).
# macOS has none yet (Phazite doesn't build there), so a build there fails to link it.
if(WIN32)
    target_sources(phazite_sandbox PRIVATE src/sandbox/client/HelperProcess_windows.cpp)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(phazite_sandbox PRIVATE src/sandbox/client/HelperProcess_linux.cpp)
endif()

add_library(phazite_model STATIC)

target_sources(phazite_model PRIVATE
    src/model/arrangement/Arrangement.cpp
    src/model/arrangement/AudioClipModel.cpp
    src/model/arrangement/AudioClipModel.h
    src/model/arrangement/AudioClips.cpp
    src/model/arrangement/AudioWork.cpp
    src/model/arrangement/ClipAudio.cpp
    src/model/arrangement/ClipAudio.h
    src/model/arrangement/ClipRenders.cpp
    src/model/arrangement/Clipboard.cpp
    src/model/arrangement/Clips.cpp
    src/model/arrangement/ClipTakes.cpp
    src/model/arrangement/ClipTakes.h
    src/model/arrangement/Consolidate.cpp
    src/model/arrangement/Grid.cpp
    src/model/arrangement/HeardNotes.cpp
    src/model/arrangement/HeardNotes.h
    src/model/arrangement/Import.cpp
    src/model/arrangement/Outlines.cpp
    src/model/arrangement/Outlines.h
    src/model/arrangement/PlaylistModel.cpp
    src/model/arrangement/PlaylistModel.h
    src/model/arrangement/PlaylistValues.h
    src/model/arrangement/Sections.cpp
    src/model/arrangement/Selection.cpp
    src/model/arrangement/SongRange.cpp
    src/model/arrangement/SongRange.h
    src/model/arrangement/SongSelection.cpp
    src/model/arrangement/SongSelection.h
    src/model/arrangement/TimelineModel.cpp
    src/model/arrangement/TimelineModel.h
    src/model/arrangement/TrackNames.cpp
    src/model/arrangement/TrackWriters.cpp
    src/model/arrangement/Tracks.cpp
    src/model/arrangement/Transients.cpp
    src/model/arrangement/internal/Arrangement.h
    src/model/arrangement/internal/AudioClips.h
    src/model/arrangement/internal/AudioWork.h
    src/model/arrangement/internal/ClipRenders.h
    src/model/arrangement/internal/Clipboard.h
    src/model/arrangement/internal/Clips.h
    src/model/arrangement/internal/ClipTakes.h
    src/model/arrangement/internal/Consolidate.h
    src/model/arrangement/internal/Grid.h
    src/model/arrangement/internal/Import.h
    src/model/arrangement/internal/Outlines.h
    src/model/arrangement/internal/Sections.h
    src/model/arrangement/internal/Selection.h
    src/model/arrangement/internal/SongRange.h
    src/model/arrangement/internal/SongSelection.h
    src/model/arrangement/internal/TrackNames.h
    src/model/arrangement/internal/Tracks.h
    src/model/arrangement/internal/Transients.h
    src/model/automation/Automation.cpp
    src/model/automation/AutomationModel.cpp
    src/model/automation/AutomationModel.h
    src/model/automation/AutomationValues.cpp
    src/model/automation/AutomationValues.h
    src/model/automation/internal/Automation.h
    src/model/base/BackgroundJobs.cpp
    src/model/base/BackgroundJobs.h
    src/model/base/Beats.h
    src/model/base/ChordLaneArea.cpp
    src/model/base/ChordLaneValue.cpp
    src/model/base/ClipNotesValue.cpp
    src/model/base/ClipsArea.cpp
    src/model/base/ClipsValue.cpp
    src/model/base/ContainerValues.h
    src/model/base/ControlKinds.h
    src/model/base/CurvesArea.cpp
    src/model/base/CurveValues.cpp
    src/model/base/Devices.cpp
    src/model/base/DevicesArea.cpp
    src/model/base/DeviceStoreArea.cpp
    src/model/base/DeviceStoreValue.cpp
    src/model/base/DevicesValue.cpp
    src/model/base/ElementSink.cpp
    src/model/base/ElementTree.cpp
    src/model/base/ElementView.cpp
    src/model/base/GridSettings.cpp
    src/model/base/GridSettings.h
    src/model/base/Held.cpp
    src/model/base/IDs.h
    src/model/base/IDsHeld.cpp
    src/model/base/Json.cpp
    src/model/base/Json.h
    src/model/base/KeptByAge.h
    src/model/base/MainThread.cpp
    src/model/base/MainThread.h
    src/model/base/MidiLinksArea.cpp
    src/model/base/MidiLinksValue.cpp
    src/model/base/ModulationArea.cpp
    src/model/base/ModulationValue.cpp
    src/model/base/NotesArea.cpp
    src/model/base/NoteValues.cpp
    src/model/base/NoteValues.h
    src/model/base/Numbers.h
    src/model/base/ParameterRef.h
    src/model/base/PluginIdentity.h
    src/model/base/Progress.h
    src/model/base/RealPath.cpp
    src/model/base/RealPath.h
    src/model/base/RgbColour.cpp
    src/model/base/RgbColour.h
    src/model/base/SavedValues.cpp
    src/model/base/SectionsArea.cpp
    src/model/base/SectionsValue.cpp
    src/model/base/SendsArea.cpp
    src/model/base/SendsValue.cpp
    src/model/base/Selection.cpp
    src/model/base/Schema.cpp
    src/model/base/SharedFile.h
    src/model/base/Song.cpp
    src/model/base/Song.h
    src/model/base/SongHistory.cpp
    src/model/base/SongOwnArea.cpp
    src/model/base/SongOwnValue.cpp
    src/model/base/SongText.cpp
    src/model/base/SongValues.cpp
    src/model/base/TempoMapArea.cpp
    src/model/base/TempoMapValue.cpp
    src/model/base/TempoValues.cpp
    src/model/base/TempoValues.h
    src/model/base/Toggles.h
    src/model/base/TrackColours.cpp
    src/model/base/TrackColours.h
    src/model/base/TrackSwitchesValue.cpp
    src/model/base/TracksArea.cpp
    src/model/base/TracksOutside.cpp
    src/model/base/TracksValue.cpp
    src/model/base/UnitText.cpp
    src/model/base/UnitText.h
    src/model/base/Utf8.h
    src/model/base/Visits.cpp
    src/model/base/WholeFile.cpp
    src/model/base/WholeFile.h
    src/model/base/WholeState.cpp
    src/model/base/XmlReader.cpp
    src/model/base/internal/AutomationPasses.h
    src/model/base/internal/ChordLaneArea.h
    src/model/base/internal/ChordLaneValue.h
    src/model/base/internal/ClipNotesValue.h
    src/model/base/internal/ClipsArea.h
    src/model/base/internal/ClipsValue.h
    src/model/base/internal/CurveValues.h
    src/model/base/internal/Devices.h
    src/model/base/internal/DevicesArea.h
    src/model/base/internal/DeviceStoreArea.h
    src/model/base/internal/DeviceStoreValue.h
    src/model/base/internal/DevicesOutside.h
    src/model/base/internal/DevicesValue.h
    src/model/base/internal/ElementSink.h
    src/model/base/internal/ElementTree.h
    src/model/base/internal/ElementView.h
    src/model/base/internal/Held.h
    src/model/base/internal/CurvesArea.h
    src/model/base/internal/IDsHeld.h
    src/model/base/internal/Immer.h
    src/model/base/internal/MapChanges.h
    src/model/base/internal/MidiLinksArea.h
    src/model/base/internal/MidiLinksValue.h
    src/model/base/internal/ModulationArea.h
    src/model/base/internal/ModulationValue.h
    src/model/base/internal/NameID.h
    src/model/base/internal/NotesArea.h
    src/model/base/internal/OutsideValue.h
    src/model/base/internal/Playing.h
    src/model/base/internal/SavedValues.h
    src/model/base/internal/Schema.h
    src/model/base/internal/SchemaDescription.h
    src/model/base/internal/SectionsArea.h
    src/model/base/internal/SectionsValue.h
    src/model/base/internal/SendsArea.h
    src/model/base/internal/SendsValue.h
    src/model/base/internal/Selection.h
    src/model/base/internal/SongHistory.h
    src/model/base/internal/SongOwnArea.h
    src/model/base/internal/SongOwnValue.h
    src/model/base/internal/SongState.h
    src/model/base/internal/SongValues.h
    src/model/base/internal/SongText.h
    src/model/base/internal/TempoMapArea.h
    src/model/base/internal/TempoMapValue.h
    src/model/base/internal/TrackSwitchesValue.h
    src/model/base/internal/TracksArea.h
    src/model/base/internal/TracksOutside.h
    src/model/base/internal/TracksValue.h
    src/model/base/internal/ValueArea.h
    src/model/base/internal/ValueList.h
    src/model/base/internal/Visits.h
    src/model/base/internal/WholeState.h
    src/model/base/internal/XmlReader.h
    src/model/chords/ChordDetection.cpp
    src/model/chords/ChordDetection.h
    src/model/chords/ChordModel.cpp
    src/model/chords/ChordModel.h
    src/model/chords/ChordValues.cpp
    src/model/chords/ChordValues.h
    src/model/chords/Chords.cpp
    src/model/chords/Progressions.cpp
    src/model/chords/Progressions.h
    src/model/chords/internal/Chords.h
    src/model/commands/CommandRegistry.cpp
    src/model/commands/CommandRegistry.h
    src/model/commands/CommandValue.cpp
    src/model/commands/CommandValue.h
    src/model/commands/SongGesture.cpp
    src/model/commands/SongGesture.h
    src/model/commands/Undo.cpp
    src/model/commands/UndoCommands.cpp
    src/model/commands/UndoHistory.cpp
    src/model/commands/UndoHistory.h
    src/model/commands/internal/Undo.h
    src/model/commands/internal/UndoCommands.h
    src/model/devices/AmpSound.cpp
    src/model/devices/DeviceHandle.cpp
    src/model/devices/DeviceHandle.h
    src/model/devices/DeviceFiles.cpp
    src/model/devices/DrumKit.cpp
    src/model/devices/InstrumentPaths.cpp
    src/model/devices/MeasuredInstrumentFile.cpp
    src/model/devices/MeasuredInstrumentFile.h
    src/model/devices/ParameterHandle.cpp
    src/model/devices/ParameterHandle.h
    src/model/devices/Parameters.cpp
    src/model/devices/ReverbSound.cpp
    src/model/devices/SamplerInstrumentModel.h
    src/model/devices/SamplerSound.cpp
    src/model/devices/Sfz.cpp
    src/model/devices/Sfz.h
    src/model/devices/Swap.cpp
    src/model/devices/SwapModel.h
    src/model/devices/Wavetables.cpp
    src/model/devices/internal/AmpSound.h
    src/model/devices/internal/DeviceFiles.h
    src/model/devices/internal/DeviceHandle.h
    src/model/devices/internal/DrumKit.h
    src/model/devices/internal/InstrumentPaths.h
    src/model/devices/internal/ParameterHandle.h
    src/model/devices/internal/Parameters.h
    src/model/devices/internal/ReverbSound.h
    src/model/devices/internal/SamplerSound.h
    src/model/devices/internal/Swap.h
    src/model/devices/internal/Wavetables.h
    src/model/engine/AppInfo.cpp
    src/model/engine/AppInfo.h
    src/model/engine/AudioFiles.cpp
    src/model/engine/AudioFiles.h
    src/model/engine/M4aFile.cpp
    src/model/engine/M4aFile.h
    src/model/engine/Mp3File.cpp
    src/model/engine/Mp3File.h
    src/model/engine/internal/AacDecoder.cpp
    src/model/engine/internal/AacDecoder.h
    src/model/engine/internal/AacTables.cpp
    src/model/engine/internal/AacTables.h
    src/model/engine/internal/AlacDecoder.cpp
    src/model/engine/internal/AlacDecoder.h
    src/model/engine/internal/BitReader.h
    src/model/engine/internal/Mp4File.cpp
    src/model/engine/internal/Mp4File.h
    src/model/engine/internal/PacketDecoder.h
    src/model/engine/internal/PastEnd.h
    src/model/generator/SoundRecipes.cpp
    src/model/generator/SoundRecipes.h
    src/model/generator/SoundSets.cpp
    src/model/generator/SoundSets.h
    src/model/generator/SoundTarget.cpp
    src/model/generator/SoundTarget.h
    src/model/generator/SoundWords.cpp
    src/model/generator/SoundWords.h
    src/model/mixer/Buses.cpp
    src/model/mixer/ContainerModel.cpp
    src/model/mixer/ContainerModel.h
    src/model/mixer/Containers.cpp
    src/model/mixer/DeviceClashes.cpp
    src/model/mixer/DeviceParts.cpp
    src/model/mixer/DeviceParts.h
    src/model/mixer/DeviceType.h
    src/model/mixer/DeviceWriters.cpp
    src/model/mixer/Freeze.cpp
    src/model/mixer/FreezeModel.h
    src/model/mixer/MixHandle.cpp
    src/model/mixer/MixHandle.h
    src/model/mixer/Mixer.cpp
    src/model/mixer/MixerModel.cpp
    src/model/mixer/MixerModel.h
    src/model/mixer/Sidechain.cpp
    src/model/mixer/SidechainChoice.h
    src/model/mixer/SoundLoops.cpp
    src/model/mixer/internal/Buses.h
    src/model/mixer/internal/Containers.h
    src/model/mixer/internal/Freeze.h
    src/model/mixer/internal/MixHandle.h
    src/model/mixer/internal/Mixer.h
    src/model/mixer/internal/Sidechain.h
    src/model/mixer/internal/SoundLoops.h
    src/model/midi/MidiLinkModel.cpp
    src/model/midi/MidiLinkModel.h
    src/model/midi/MidiLinkValues.h
    src/model/midi/MidiLinks.cpp
    src/model/midi/internal/MidiLinks.h
    src/model/modulation/Modulation.cpp
    src/model/modulation/ModulationModel.cpp
    src/model/modulation/ModulationModel.h
    src/model/modulation/ModulationValues.cpp
    src/model/modulation/ModulationValues.h
    src/model/modulation/internal/Modulation.h
    src/model/notes/Notes.cpp
    src/model/notes/NotesModel.cpp
    src/model/notes/NotesModel.h
    src/model/notes/internal/NoteElements.h
    src/model/notes/internal/Notes.h
    src/model/plugins/DeviceStore.cpp
    src/model/plugins/LoadedPlugins.cpp
    src/model/plugins/PluginState.h
    src/model/plugins/internal/DeviceStore.h
    src/model/plugins/internal/LoadedPlugins.h
    src/model/presets/PresetModel.h
    src/model/presets/Presets.cpp
    src/model/presets/internal/Presets.h
    src/model/project/DawProjectImport.cpp
    src/model/project/DawProjectReader.cpp
    src/model/project/DawProjectWriter.cpp
    src/model/project/ExampleSongs.cpp
    src/model/project/ExampleSongs.h
    src/model/project/MidiFileWriter.cpp
    src/model/project/NewProject.cpp
    src/model/project/NewProject.h
    src/model/project/PlayerMaker.h
    src/model/project/Project.cpp
    src/model/project/ProjectContents.cpp
    src/model/project/ProjectContents.h
    src/model/project/ProjectContext.cpp
    src/model/project/ProjectContext.h
    src/model/project/SongLoader.cpp
    src/model/project/UnsavedProjects.cpp
    src/model/project/UnusedAudio.cpp
    src/model/project/UnusedAudio.h
    src/model/project/internal/DawProject.h
    src/model/project/internal/ExampleSongs.h
    src/model/project/internal/MidiFileWriter.h
    src/model/project/internal/NewProject.h
    src/model/project/internal/Project.h
    src/model/project/internal/SongLoader.h
    src/model/project/internal/ProjectContext.h
    src/model/project/internal/ProjectPlayer.h
    src/model/project/internal/UnsavedProjects.h
    src/model/scripting/AssistantClient.h
    src/model/scripting/AssistantEdits.cpp
    src/model/scripting/AssistantEdits.h
    src/model/scripting/ScriptArguments.cpp
    src/model/scripting/ScriptChanges.cpp
    src/model/scripting/ScriptClipChanges.cpp
    src/model/scripting/ScriptCommands.cpp
    src/model/scripting/ScriptCommands.h
    src/model/scripting/ScriptDeviceChanges.cpp
    src/model/scripting/ScriptReads.cpp
    src/model/scripting/ScriptValues.cpp
    src/model/scripting/internal/AssistantEdits.h
    src/model/scripting/internal/ScriptArguments.h
    src/model/scripting/internal/ScriptChanges.h
    src/model/scripting/internal/ScriptReads.h
    src/model/scripting/internal/ScriptValues.h
    src/model/transport/LiveTrack.cpp
    src/model/transport/Loop.cpp
    src/model/transport/Metronome.cpp
    src/model/transport/Playhead.cpp
    src/model/transport/RecordingValues.h
    src/model/transport/SongTempoMap.cpp
    src/model/transport/SongTempoMap.h
    src/model/transport/Tempo.cpp
    src/model/transport/TempoModel.cpp
    src/model/transport/TempoModel.h
    src/model/transport/TransportModel.cpp
    src/model/transport/TransportModel.h
    src/model/transport/internal/LiveTrack.h
    src/model/transport/internal/Loop.h
    src/model/transport/internal/Metronome.h
    src/model/transport/internal/Playhead.h
    src/model/transport/internal/Tempo.h
    src/model/versions/ApplySong.cpp
    src/model/versions/ChangesWorker.cpp
    src/model/versions/PieceStore.cpp
    src/model/versions/SongDiff.cpp
    src/model/versions/SongMerge.cpp
    src/model/versions/SongPieces.cpp
    src/model/versions/StandIns.cpp
    src/model/versions/StoreSweep.cpp
    src/model/versions/VersionHistory.cpp
    src/model/versions/VersionStore.cpp
    src/model/versions/VersionsModel.cpp
    src/model/versions/VersionsModel.h
    src/model/versions/VersionsViewModel.cpp
    src/model/versions/VersionsViewModel.h
    src/model/versions/internal/ApplySong.h
    src/model/versions/internal/AreaClashes.h
    src/model/versions/internal/ChangesWorker.h
    src/model/versions/internal/PieceStore.h
    src/model/versions/internal/SongDiff.h
    src/model/versions/internal/SongMerge.h
    src/model/versions/internal/SongPieces.h
    src/model/versions/internal/StandIns.h
    src/model/versions/internal/StoreSweep.h
    src/model/versions/internal/VersionHistory.h
    src/model/versions/internal/VersionStore.h)

# What plays the song (it uses the model; the model never uses it).
add_library(phazite_player STATIC)

target_sources(phazite_player PRIVATE
    src/player/devices/InstrumentLoads.h
    src/player/devices/PlayedDevice.cpp
    src/player/devices/PlayedDevice.h
    src/player/devices/SamplerInstruments.cpp
    src/player/devices/internal/SamplerInstruments.h
    src/player/engine/AudioDevices.cpp
    src/player/engine/AudioDevices.h
    src/player/engine/AudioDeviceWatch.cpp
    src/player/engine/AudioDeviceWatch.h
    src/player/engine/AudioIO.cpp
    src/player/engine/EngineContext.cpp
    src/player/engine/EngineContext.h
    src/player/engine/LiveInput.cpp
    src/player/engine/MidiTap.cpp
    src/player/engine/PluginScanner.cpp
    src/player/engine/Preview.cpp
    src/player/engine/Preview.h
    src/player/engine/PreviewLoop.cpp
    src/player/engine/StartupSound.cpp
    src/player/engine/StartupSound.h
    src/player/engine/internal/AudioIO.h
    src/player/engine/internal/EngineContext.h
    src/player/engine/internal/LiveInput.h
    src/player/engine/internal/MidiTap.h
    src/player/engine/internal/PluginScanner.h
    src/player/engine/internal/Preview.h
    src/player/engine/internal/PreviewLoop.h
    src/player/mixer/Freezing.cpp
    src/player/mixer/Freezing.h
    src/player/mixer/LevelSource.cpp
    src/player/mixer/LevelSource.h
    src/player/mixer/MixCheck.cpp
    src/player/mixer/MixCheckCommands.cpp
    src/player/mixer/MixCheckModel.h
    src/player/mixer/MixCheckRules.cpp
    src/player/mixer/PlayedLevels.cpp
    src/player/mixer/PlayedLevels.h
    src/player/mixer/internal/LevelSource.h
    src/player/mixer/internal/MixCheck.h
    src/player/modulation/PlayedModulators.cpp
    src/player/modulation/PlayedModulators.h
    src/player/playback/AutomationWriter.cpp
    src/player/playback/OfflineRender.cpp
    src/player/playback/PlaybackHost.cpp
    src/player/playback/PlaybackSession.cpp
    src/player/playback/SessionPlaying.cpp
    src/player/playback/SongPlayer.cpp
    src/player/playback/SongPlayerAudio.cpp
    src/player/playback/SongPlayerCurves.cpp
    src/player/playback/SongPlayerFaders.cpp
    src/player/playback/SongPlayerRouting.cpp
    src/player/playback/internal/AutomationWriter.h
    src/player/playback/internal/OfflineRender.h
    src/player/playback/internal/PlaybackHost.h
    src/player/playback/internal/PlaybackSession.h
    src/player/playback/internal/SessionPlaying.h
    src/player/playback/internal/SongPlayer.h
    src/player/playback/internal/SongPlayerParts.h
    src/player/plugins/HostedPlugin.cpp
    src/player/plugins/PluginFiles.cpp
    src/player/plugins/PluginFiles.h
    src/player/plugins/PluginHost.cpp
    src/player/plugins/PluginInstances.cpp
    src/player/plugins/ReloadedPlugins.cpp
    src/player/plugins/ReloadedPlugins.h
    src/player/plugins/SandboxedProcessor.cpp
    src/player/plugins/internal/HostedPlugin.h
    src/player/plugins/internal/PluginHost.h
    src/player/plugins/internal/PluginInstances.h
    src/player/plugins/internal/SandboxedProcessor.h
    src/player/project/ContextPlayer.cpp
    src/player/project/DawProjectExport.cpp
    src/player/project/Export.cpp
    src/player/project/Export.h
    src/player/project/ExportPart.h
    src/player/project/ExportScope.cpp
    src/player/project/LeftOutPlugins.cpp
    src/player/project/Mp3Writer.cpp
    src/player/project/OpusFile.cpp
    src/player/project/OpusWriter.cpp
    src/player/project/SharedSong.cpp
    src/player/project/SharedSong.h
    src/player/project/SharedStems.cpp
    src/player/project/StemMastering.cpp
    src/player/project/internal/ContextPlayer.h
    src/player/project/internal/DawProjectExport.h
    src/player/project/internal/Export.h
    src/player/project/internal/ExportScope.h
    src/player/project/internal/LeftOutPlugins.h
    src/player/project/internal/Mp3Writer.h
    src/player/project/internal/OpusFile.h
    src/player/project/internal/OpusWriter.h
    src/player/project/internal/SharedSong.h
    src/player/project/internal/SharedStems.h
    src/player/project/internal/StemMastering.h
    src/player/transport/AudioRecorder.cpp
    src/player/transport/Capture.cpp
    src/player/transport/CountIn.cpp
    src/player/transport/Playback.cpp
    src/player/transport/PlaybackModel.cpp
    src/player/transport/PlaybackModel.h
    src/player/transport/Recording.cpp
    src/player/transport/RecordingModel.cpp
    src/player/transport/RecordingModel.h
    src/player/transport/Take.cpp
    src/player/transport/TakeJournal.cpp
    src/player/transport/TakeRecovery.cpp
    src/player/transport/internal/AudioRecorder.h
    src/player/transport/internal/Capture.h
    src/player/transport/internal/CountIn.h
    src/player/transport/internal/Playback.h
    src/player/transport/internal/Recording.h
    src/player/transport/internal/Take.h
    src/player/transport/internal/TakeJournal.h
    src/player/transport/internal/TakeRecovery.h)

# What the whole app shares (they use the player and the model, which never use them).
add_library(phazite_services STATIC)

target_sources(phazite_services PRIVATE
    src/services/AiControl.cpp
    src/services/AiControl.h
    src/services/AiTools.cpp
    src/services/AiTools.h
    src/services/AssistantChat.cpp
    src/services/AssistantChat.h
    src/services/AudioToMidi.cpp
    src/services/AudioToMidi.h
    src/services/BasicPitch.cpp
    src/services/BasicPitch.h
    src/services/BasicPitchNetwork.cpp
    src/services/BasicPitchNetwork.h
    src/services/BasicPitchNotes.cpp
    src/services/BasicPitchNotes.h
    src/services/BrowserModel.cpp
    src/services/BrowserModel.h
    src/services/Catalogue.cpp
    src/services/Catalogue.h
    src/services/CatalogueInstalls.cpp
    src/services/CatalogueInstalls.h
    src/services/ChatExchange.cpp
    src/services/ChatExchange.h
    src/services/ChatFormats.cpp
    src/services/ChatFormats.h
    src/services/ChatSetup.cpp
    src/services/ChatSetup.h
    src/services/CrashReports.cpp
    src/services/CrashReports.h
    src/services/Download.cpp
    src/services/Download.h
    src/services/HttpAnswerReader.cpp
    src/services/HttpAnswerReader.h
    src/services/HttpServer.cpp
    src/services/HttpServer.h
    src/services/JuceMainThread.cpp
    src/services/JuceMainThread.h
    src/services/Library.cpp
    src/services/Library.h
    src/services/LibraryFavorites.cpp
    src/services/LibraryIndex.cpp
    src/services/LibraryKeptIndex.cpp
    src/services/LibraryParts.h
    src/services/LibraryTags.cpp
    src/services/ListenerNotes.cpp
    src/services/ListenerNotes.h
    src/services/McpServer.cpp
    src/services/McpServer.h
    src/services/ModelRunner.cpp
    src/services/ModelRunner.h
    src/services/ModelStore.cpp
    src/services/ModelStore.h
    src/services/RecentProjects.cpp
    src/services/RecentProjects.h
    src/services/SecretStore.cpp
    src/services/SecretStore.h
    src/services/Settings.cpp
    src/services/Settings.h
    src/services/SharedVersions.cpp
    src/services/SharedVersions.h
    src/services/Sharing.cpp
    src/services/Sharing.h
    src/services/SharingServer.cpp
    src/services/SharingServer.h
    src/services/SocketWriter.cpp
    src/services/SocketWriter.h
    src/services/SongLinks.cpp
    src/services/SongLinks.h
    src/services/SoundGenerator.cpp
    src/services/SoundGenerator.h
    src/services/SoundPack.cpp
    src/services/SoundPack.h
    src/services/Updates.cpp
    src/services/Updates.h
    src/services/UsageNumbers.cpp
    src/services/UsageNumbers.h
    src/services/WebStream.h)

# The web over libcurl, which JUCE has on the other systems (src/services/WebStream.h).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(phazite_services PRIVATE src/services/CurlStream.cpp src/services/CurlStream.h)
endif()

# The measured drums the drum sampler's sounds are made of (src/devices/drums/MeasuredHits.h), apart as the devices alone read
# them.
juce_add_binary_data(phazite_drum_data
    HEADER_NAME PhaziteDrumData.h
    NAMESPACE PhaziteDrumData
    SOURCES
        resources/drums/Acoustic.json
        resources/drums/Percussion.json)

# Small data files compiled into the program (PhaziteData.h, namespace PhaziteData). Fonts don't go
# here: CLAUDE.md requires them as separate files next to the app.
juce_add_binary_data(phazite_data
    HEADER_NAME PhaziteData.h
    NAMESPACE PhaziteData
    SOURCES
        resources/keymaps/phazite.json
        resources/keymaps/fl_studio.json
        resources/keymaps/ableton_live.json
        # Song outlines: every file named *.outline.json here is one (src/model/arrangement/Outlines.h)
        resources/outlines/afrobeats.outline.json
        resources/outlines/blues.outline.json
        resources/outlines/bossa_nova.outline.json
        resources/outlines/cinematic.outline.json
        resources/outlines/country.outline.json
        resources/outlines/drill.outline.json
        resources/outlines/drum_and_bass.outline.json
        resources/outlines/dubstep.outline.json
        resources/outlines/electronic.outline.json
        resources/outlines/folk.outline.json
        resources/outlines/funk.outline.json
        resources/outlines/future_bass.outline.json
        resources/outlines/gospel.outline.json
        resources/outlines/hip_hop.outline.json
        resources/outlines/house.outline.json
        resources/outlines/indie_rock.outline.json
        resources/outlines/jazz.outline.json
        resources/outlines/lofi.outline.json
        resources/outlines/metal.outline.json
        resources/outlines/neo_soul.outline.json
        resources/outlines/pop.outline.json
        resources/outlines/punk.outline.json
        resources/outlines/reggae.outline.json
        resources/outlines/reggaeton.outline.json
        resources/outlines/rnb.outline.json
        resources/outlines/rock.outline.json
        resources/outlines/salsa.outline.json
        resources/outlines/soul.outline.json
        resources/outlines/synthwave.outline.json
        resources/outlines/techno.outline.json
        resources/outlines/trance.outline.json
        resources/outlines/trap.outline.json
        resources/outlines/uk_garage.outline.json
        # Chord progressions (src/model/chords/Progressions.h)
        resources/progressions/progressions.json
        # The licences and notices of the models Phazite downloads when asked (src/services/ModelStore.h)
        resources/models/basic_pitch.license.txt
        resources/models/basic_pitch.notice.txt
        # The example songs' notes (src/model/project/ExampleSongs.h); those of a song that someone else made and shared under
        # a free license (Exodus) are credited in resources/licenses/notices.json
        "resources/songs/Exodus.mid"
        "resources/songs/House Groove.mid"
        "resources/songs/Lo-fi Beat.mid"
        # The notices of the code and fonts from others that Phazite is built with, for the About box (src/model/engine/AppInfo.h)
        resources/licenses/notices.json
        # Phazite's logo, its own drawing (ui::createLogo()), from which the app's icon is made too (juce_add_gui_app below)
        resources/logo/phazite.svg
        # Lucide 1.55.0 icons (ISC; those that come from Feather: MIT): resources/icons/lucide/LICENSE
        resources/icons/lucide/align-vertical-space-around.svg
        resources/icons/lucide/app-window.svg
        resources/icons/lucide/arrow-right.svg
        resources/icons/lucide/arrow-up-to-line.svg
        resources/icons/lucide/audio-lines.svg
        resources/icons/lucide/check.svg
        resources/icons/lucide/chevron-down.svg
        resources/icons/lucide/chevron-left.svg
        resources/icons/lucide/chevron-right.svg
        resources/icons/lucide/circle.svg
        resources/icons/lucide/clipboard-list.svg
        resources/icons/lucide/circle-question-mark.svg
        resources/icons/lucide/circle-x.svg
        resources/icons/lucide/clock-arrow-down.svg
        resources/icons/lucide/clock.svg
        resources/icons/lucide/corner-down-left.svg
        resources/icons/lucide/copy.svg
        resources/icons/lucide/download.svg
        resources/icons/lucide/ellipsis.svg
        resources/icons/lucide/eraser.svg
        resources/icons/lucide/file-music.svg
        resources/icons/lucide/fold-vertical.svg
        resources/icons/lucide/folder-open.svg
        resources/icons/lucide/folder-plus.svg
        resources/icons/lucide/folder.svg
        resources/icons/lucide/funnel.svg
        resources/icons/lucide/ghost.svg
        resources/icons/lucide/git-branch.svg
        resources/icons/lucide/headphones.svg
        resources/icons/lucide/info.svg
        resources/icons/lucide/keyboard-music.svg
        resources/icons/lucide/layout-dashboard.svg
        resources/icons/lucide/library.svg
        resources/icons/lucide/link.svg
        resources/icons/lucide/list-checks.svg
        resources/icons/lucide/list-x.svg
        resources/icons/lucide/locate-fixed.svg
        resources/icons/lucide/magnet.svg
        resources/icons/lucide/maximize-2.svg
        resources/icons/lucide/menu.svg
        resources/icons/lucide/message-square.svg
        resources/icons/lucide/metronome.svg
        resources/icons/lucide/minimize-2.svg
        resources/icons/lucide/minus.svg
        resources/icons/lucide/mouse-pointer-2.svg
        resources/icons/lucide/move-horizontal.svg
        resources/icons/lucide/music.svg
        resources/icons/lucide/paintbrush.svg
        resources/icons/lucide/pencil.svg
        resources/icons/lucide/piano.svg
        resources/icons/lucide/play.svg
        resources/icons/lucide/plus.svg
        resources/icons/lucide/power.svg
        resources/icons/lucide/redo-2.svg
        resources/icons/lucide/repeat.svg
        resources/icons/lucide/rewind.svg
        resources/icons/lucide/rotate-ccw-clock.svg
        resources/icons/lucide/rotate-cw.svg
        resources/icons/lucide/scissors.svg
        resources/icons/lucide/search.svg
        resources/icons/lucide/send.svg
        resources/icons/lucide/settings.svg
        resources/icons/lucide/sliders-horizontal.svg
        resources/icons/lucide/snowflake.svg
        resources/icons/lucide/square-dashed.svg
        resources/icons/lucide/square.svg
        resources/icons/lucide/star.svg
        resources/icons/lucide/triangle-alert.svg
        resources/icons/lucide/undo-2.svg
        resources/icons/lucide/unfold-vertical.svg
        resources/icons/lucide/volume-2.svg
        resources/icons/lucide/volume-x.svg
        resources/icons/lucide/x.svg
        resources/icons/lucide/zap.svg
        resources/icons/lucide/zoom-in.svg)

# Rubber Band Library 4.0 (GPL-2.0-or-later), which stretches audio clips (src/devices/stretch/), compiled from its
# single-file build in RubberBandLibrary.cpp. Its code is third-party: MSVC's warnings are off for it there, GCC's and
# Clang's here.
target_include_directories(phazite_devices SYSTEM PRIVATE external/rubberband)

if(NOT MSVC)
    set_source_files_properties(src/devices/stretch/RubberBandLibrary.cpp PROPERTIES COMPILE_OPTIONS "-w")
endif()

# The drum sampler names its 128 pads' parameters and makes its table of 3,329 as the program compiles: within half a
# million of Clang's evaluation steps, whose default limit is about one million (GCC's and MSVC's are far higher), as
# core/ParameterTexts.h copies its texts by index. The limit is raised for room all the same: a standard library whose
# iterators check (MSVC's, in a debug build) multiplies the count. tools/clang-tidy.sh gives an MSVC build's clang-tidy
# the same.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set_source_files_properties(src/devices/drums/DrumSampler.cpp PROPERTIES COMPILE_OPTIONS "-fconstexpr-steps=16777216")
endif()

# r8brain-free-src 7.6 (MIT), header-only, which resamples audio files at another rate than the engine's
# (src/engine/audio/Resampler.cpp), and what the Amp's capture hears and plays at another (src/devices/amp/RateMatch.cpp).
# Its code is third-party: its folder is a system one, so that GCC and Clang keep its warnings to themselves, and the two
# files turn MSVC's off around it.
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/external/r8brain-free-src/CDSPResampler.h")
    message(FATAL_ERROR
        "external/r8brain-free-src is empty because the git submodules are not checked out. Run:\n"
        "  git submodule update --init --recursive --depth 1")
endif()

target_include_directories(phazite_engine SYSTEM PRIVATE external/r8brain-free-src)
target_include_directories(phazite_devices SYSTEM PRIVATE external/r8brain-free-src)

# NeuralAmpModelerCore 0.7.0 (MIT, with nlohmann's json.hpp 3.12.0, MIT, in it), which plays the Amp's captures
# (src/devices/amp/NamCapture.cpp), and Eigen 5.0.1 (MPL-2.0), the matrices it works with, header-only. The library's code is
# third-party, so it is a target of its own with its warnings off, and both folders are system ones, so that GCC and Clang
# keep their headers' warnings to themselves; NamCapture.cpp turns MSVC's off around them. The library's CMakeLists.txt, with
# its tools and the copy of Eigen it brings as a submodule of its own, isn't read.
phazite_require_submodules(external/NeuralAmpModelerCore external/eigen)
set(_phazite_nam_dir "${CMAKE_CURRENT_SOURCE_DIR}/external/NeuralAmpModelerCore")

# Not container.cpp, convnet.cpp and standard/a2/, whose networks the Amp doesn't play (src/devices/amp/CaptureFile.h), nor
# util.cpp, which nothing here calls.
add_library(phazite_nam STATIC
    "${_phazite_nam_dir}/NAM/activations.cpp"
    "${_phazite_nam_dir}/NAM/conv1d.cpp"
    "${_phazite_nam_dir}/NAM/dsp.cpp"
    "${_phazite_nam_dir}/NAM/get_dsp.cpp"
    "${_phazite_nam_dir}/NAM/linear.cpp"
    "${_phazite_nam_dir}/NAM/lstm.cpp"
    "${_phazite_nam_dir}/NAM/nam_file.cpp"
    "${_phazite_nam_dir}/NAM/ring_buffer.cpp"
    "${_phazite_nam_dir}/NAM/sequential.cpp"
    "${_phazite_nam_dir}/NAM/wav.cpp"
    "${_phazite_nam_dir}/NAM/wavenet/model.cpp"
    "${_phazite_nam_dir}/NAM/wavenet/slimmable.cpp")

target_compile_features(phazite_nam PUBLIC cxx_std_20)
target_include_directories(phazite_nam SYSTEM PUBLIC
    "${_phazite_nam_dir}"
    "${_phazite_nam_dir}/Dependencies/nlohmann"
    "${CMAKE_CURRENT_SOURCE_DIR}/external/eigen")

if(MSVC)
    target_compile_definitions(phazite_nam PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(phazite_nam PRIVATE /w /bigobj)
else()
    target_compile_options(phazite_nam PRIVATE -w)
endif()

phazite_optimize_in_debug(phazite_nam)
target_link_libraries(phazite_devices PRIVATE phazite_nam)

# LAME 4.0 (LGPL-2.0-or-later), which encodes the MP3s an export writes (src/player/project/Mp3Writer.cpp, the one file that
# includes its header). Its makers keep no git repository to make a submodule of, so its encoder's files are in this one, as
# they released them (external/lame/README.md). Its own configure script isn't run: what its files ask of a system is said
# here, the same for every compiler, and its assembler for 32-bit processors is left out. Its code is third-party: its
# warnings are off.
add_library(phazite_lame STATIC)

target_sources(phazite_lame PRIVATE
    external/lame/libmp3lame/VbrTag.c
    external/lame/libmp3lame/bitstream.c
    external/lame/libmp3lame/encoder.c
    external/lame/libmp3lame/fft.c
    external/lame/libmp3lame/gain_analysis.c
    external/lame/libmp3lame/id3tag.c
    external/lame/libmp3lame/lame.c
    external/lame/libmp3lame/newmdct.c
    external/lame/libmp3lame/presets.c
    external/lame/libmp3lame/psymodel.c
    external/lame/libmp3lame/quantize.c
    external/lame/libmp3lame/quantize_pvt.c
    external/lame/libmp3lame/reservoir.c
    external/lame/libmp3lame/set_get.c
    external/lame/libmp3lame/tables.c
    external/lame/libmp3lame/takehiro.c
    external/lame/libmp3lame/util.c
    external/lame/libmp3lame/vbrquantize.c
    external/lame/libmp3lame/version.c
    external/lame/libmp3lame/vector/xmm_quantize_sub.c)

target_include_directories(phazite_lame SYSTEM PUBLIC external/lame/include)
target_include_directories(phazite_lame PRIVATE external/lame/libmp3lame)

target_compile_definitions(phazite_lame PRIVATE
    LAME_LIBRARY_BUILD
    STDC_HEADERS
    HAVE_ERRNO_H
    HAVE_FCNTL_H
    HAVE_LIMITS_H
    HAVE_STDINT_H
    USE_FAST_LOG=1
    ieee754_float32_t=float)

# Its code for SSE2, which every 64-bit PC's processor has.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    target_compile_definitions(phazite_lame PRIVATE HAVE_XMMINTRIN_H MIN_ARCH_SSE)
endif()

target_compile_options(phazite_lame PRIVATE $<IF:$<BOOL:${MSVC}>,/w,-w>)

if(UNIX)
    target_link_libraries(phazite_lame PUBLIC m)
endif()

phazite_optimize_in_debug(phazite_lame)

# immer 0.9.1 (BSL-1.0), header-only: the song's values, held in src/model/ (model/base/internal/ValueArea.h; roadmap step
# S5.20), which tools/check-architecture.sh keeps there (immer-outside-model). The model's headers include it (through
# model/base/internal/Immer.h, which turns off MSVC's C4702 in immer's headers, which this mark doesn't reach), so its folder
# reaches every target that links the model: PUBLIC, and as the folder of a system's headers (SYSTEM), so that it raises no
# warning in Phazite's build. Its own CMakeLists.txt, with its tests, examples and extras, isn't read.
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/external/immer/immer/flex_vector.hpp")
    message(FATAL_ERROR
        "external/immer is empty because the git submodules are not checked out. Run:\n"
        "  git submodule update --init --recursive --depth 1")
endif()

target_include_directories(phazite_model SYSTEM PUBLIC "${CMAKE_SOURCE_DIR}/external/immer")

# immer's list of free nodes is off: threads share it without a lock, and it can hand one node to two of them
# (model/base/internal/Immer.h says how, and asserts that the setting is there). PUBLIC, as immer's folder is, so that every
# file that can read immer's headers is compiled with it and a program's values are all of one kind.
target_compile_definitions(phazite_model PUBLIC IMMER_NO_FREE_LIST=1)

# What src/model/engine/AppInfo.cpp says of Phazite.
target_compile_definitions(phazite_model PRIVATE
    PHAZITE_VERSION_STRING="${PROJECT_VERSION}"
    PHAZITE_COPYRIGHT_STRING="${PHAZITE_COPYRIGHT}"
    PHAZITE_SOURCE_URL="${PHAZITE_SOURCE_URL}")

if(WIN32)
    # Windows' device tree, to tell a Bluetooth output (src/player/engine/AudioDevices.cpp).
    target_link_libraries(phazite_player PRIVATE cfgmgr32)
endif()

# --- The strings table: the text the user reads, resources/strings/en/<area>.json (i18next's JSON format;
# resources/strings/README.md), each area made into its header, PhaziteText/<area>.h in the build's folder, by
# cmake/Strings.cmake: before anything that includes it compiles, and again whenever its file or the script changes, so that
# a changed text compiles again only the files that show its area's. A file with a mistake fails the build there, naming the
# file, the key and the mistake. Every area is listed here; a file in resources/strings/en that isn't, or an area named as
# the start of another's (whose namespace would hold the other's), stops the configure. ---
set(PHAZITE_STRINGS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources/strings/en")
set(PHAZITE_TEXT_AREAS
    lists
    devices-age devices-amp devices-chorus devices-compressor devices-curves devices-delay devices-drums devices-drumsampler
    devices-dsp devices-equalizer devices-filter devices-flanger devices-fmsynth devices-limiter devices-modulators
    devices-motion devices-multiband devices-phaser devices-reverb devices-sampler devices-samples devices-saturator
    devices-stereo devices-synth devices-time devices-tuner devices-vocoder devices-wavetables
    units
    model-arrangement model-automation model-base model-chords model-commands model-devices model-engine model-examples
    model-generator model-midi model-mixer model-modulation model-notes model-presets model-project model-scripting
    model-transport model-versions
    player-devices player-engine player-mixer player-playback player-plugins player-project player-transport
    services engine sandbox host
    ui-theme ui-components ui-input ui-devices ui-timeline ui-playlist ui-pianoroll ui-audioclip ui-mixer ui-browser ui-project
    ui-versions ui-shell
    app)
set(_phazite_text_folder "${CMAKE_BINARY_DIR}/text")

file(GLOB _phazite_text_files LIST_DIRECTORIES false RELATIVE "${PHAZITE_STRINGS_DIR}" "${PHAZITE_STRINGS_DIR}/*")

foreach(_phazite_file IN LISTS _phazite_text_files)
    string(REGEX REPLACE "\\.json$" "" _phazite_area "${_phazite_file}")

    if(NOT _phazite_file MATCHES "\\.json$" OR NOT _phazite_area IN_LIST PHAZITE_TEXT_AREAS)
        message(FATAL_ERROR "resources/strings/en/${_phazite_file} is no area of PHAZITE_TEXT_AREAS in CMakeLists.txt: list it there.")
    endif()
endforeach()

foreach(_phazite_area IN LISTS PHAZITE_TEXT_AREAS)
    foreach(_phazite_other IN LISTS PHAZITE_TEXT_AREAS)
        string(FIND "${_phazite_other}" "${_phazite_area}-" _phazite_at)

        if(_phazite_at EQUAL 0)
            message(FATAL_ERROR "The area ${_phazite_area} is the start of the area ${_phazite_other}, whose texts would be in its "
                                "namespace: name one of them otherwise.")
        endif()
    endforeach()
endforeach()

# Makes an area's header from its file, adding it to the list in the variable named.
function(phazite_add_text_area area input headers)
    set(_header "${_phazite_text_folder}/PhaziteText/${area}.h")
    add_custom_command(OUTPUT "${_header}"
        COMMAND "${CMAKE_COMMAND}" "-DAREA=${area}" "-DINPUT=${input}" "-DOUTPUT=${_header}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Strings.cmake"
        DEPENDS "${input}" cmake/Strings.cmake
        COMMENT "Making the text of ${area} from its strings"
        VERBATIM)
    set(${headers} ${${headers}} "${_header}" PARENT_SCOPE)
endfunction()

set(_phazite_text_headers "")

foreach(_phazite_area IN LISTS PHAZITE_TEXT_AREAS)
    phazite_add_text_area(${_phazite_area} "${PHAZITE_STRINGS_DIR}/${_phazite_area}.json" _phazite_text_headers)
endforeach()

add_custom_target(phazite_text_headers DEPENDS ${_phazite_text_headers})

# phazite_text: the table's support code, the bottom layer, with no JUCE; and the headers above, whose folder it hands on to
# whoever links it, and which are made before any file of theirs compiles.
add_library(phazite_text STATIC)

target_sources(phazite_text PRIVATE
    src/text/Text.cpp
    src/text/Text.h)

target_include_directories(phazite_text PUBLIC "${_phazite_text_folder}")
add_dependencies(phazite_text phazite_text_headers)

# --- What each layer links: the layers it may use (docs/architecture.md) and no other ---
# PUBLIC what its headers include, PRIVATE what its .cpp files alone do; each names all it includes itself, though it might
# come with another. The window's libraries and the programs do the same, further down.
target_link_libraries(phazite_text
    PUBLIC phazite_options)

target_link_libraries(phazite_devices
    PUBLIC phazite_juce
    PRIVATE phazite_text phazite_drum_data)

phazite_optimize_in_debug(phazite_devices)

target_link_libraries(phazite_engine
    PUBLIC phazite_devices phazite_juce
    PRIVATE phazite_text)

target_link_libraries(phazite_sandbox
    PUBLIC phazite_juce
    PRIVATE phazite_devices phazite_text)

target_link_libraries(phazite_model
    PUBLIC phazite_engine phazite_sandbox phazite_devices phazite_text phazite_juce
    PRIVATE phazite_data)

target_link_libraries(phazite_player
    PUBLIC phazite_model phazite_engine phazite_sandbox phazite_devices phazite_juce
    PRIVATE phazite_text phazite_lame)

target_link_libraries(phazite_services
    PUBLIC phazite_player phazite_model phazite_juce
    PRIVATE phazite_devices phazite_text phazite_data)

# --- Precompiled headers: JUCE's module headers, read once for each library's own files rather than by every file again,
# which took most of a full build's time (docs/building.md). Off in CI (.github/workflows/ci.yml): there the compiler cache
# (ccache) serves instead, which documents no support for MSVC's precompiled headers and needs its checks loosened for
# GCC's, and a build without them shows on every push that every file includes what it uses. Each library's headers are
# modules its layer may use and its files include, so that one it may not use isn't there unasked; JUCE's library, the
# text's and the helper's have none, and Rubber Band's unit, r8brain's two and the captures' library's (which turn
# warnings off around what they include) compile without, as do those that take the X headers with JUCE's own (WindowHints,
# LinuxWindow and HeldKeys with their tests, AppInFrontTests). ---
option(PHAZITE_PRECOMPILED_HEADERS "Precompile JUCE's module headers for Phazite's own files" ON)

set_source_files_properties(src/devices/stretch/RubberBandLibrary.cpp src/engine/audio/Resampler.cpp
    src/devices/amp/NamCapture.cpp src/devices/amp/RateMatch.cpp
    src/ui/components/LinuxWindow.cpp src/ui/input/HeldKeys.cpp src/ui/theme/WindowHints.cpp
    tests/AppInFrontTests.cpp tests/HeldKeysTests.cpp tests/LinuxWindowTests.cpp
    PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

# The layers below the window: no window modules, nor what they draw with (juce_graphics).
phazite_precompile_juce(phazite_devices juce_core juce_audio_basics juce_dsp)
phazite_precompile_juce(phazite_engine juce_core juce_audio_basics)
phazite_precompile_juce(phazite_sandbox juce_core juce_events)
phazite_precompile_juce(phazite_model juce_core juce_events juce_audio_basics juce_audio_formats)
phazite_precompile_juce(phazite_player juce_core juce_events juce_audio_basics juce_audio_formats)
phazite_precompile_juce(phazite_services juce_core juce_events juce_data_structures)

# The UI, the app and the tests: all of them.
set(PHAZITE_UI_MODULES
    juce_core juce_events juce_data_structures juce_audio_basics juce_dsp juce_graphics juce_audio_formats juce_gui_basics
    juce_gui_extra juce_audio_processors juce_audio_devices juce_audio_utils)

# --- The design tokens: resources/design/*.tokens.json (the Design Tokens Community Group's format; docs/designer-guide.md),
# made into the header src/ui/theme/DesignTokens.h includes, PhaziteDesignTokens.h in the build's folder, by
# cmake/DesignTokens.cmake: before anything that includes it compiles, and again whenever a token file or the script changes.
# A token file with a mistake fails the build there, naming the file, the token and the mistake. ---
set(PHAZITE_DESIGN_TOKENS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources/design")
set(_phazite_design_tokens_folder "${CMAKE_BINARY_DIR}/design-tokens")
set(_phazite_design_tokens_header "${_phazite_design_tokens_folder}/PhaziteDesignTokens.h")

add_custom_command(OUTPUT "${_phazite_design_tokens_header}"
    COMMAND "${CMAKE_COMMAND}" "-DTOKENS_DIR=${PHAZITE_DESIGN_TOKENS_DIR}" "-DOUTPUT=${_phazite_design_tokens_header}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/DesignTokens.cmake"
    DEPENDS
        resources/design/base.tokens.json
        resources/design/dark.tokens.json
        resources/design/high-contrast.tokens.json
        resources/design/light.tokens.json
        resources/design/porcelain-dark.tokens.json
        resources/design/porcelain-light.tokens.json
        resources/design/slate-dark.tokens.json
        resources/design/slate-light.tokens.json
        cmake/DesignTokens.cmake
    COMMENT "Making the design tokens' header from resources/design"
    VERBATIM)

add_custom_target(phazite_design_tokens DEPENDS "${_phazite_design_tokens_header}")

# A target whose files include src/ui/theme/DesignTokens.h: the generated header's folder on its include path, and the header
# made before any of its files compiles.
function(phazite_use_design_tokens target)
    target_include_directories(${target} PRIVATE "${_phazite_design_tokens_folder}")
    add_dependencies(${target} phazite_design_tokens)
endfunction()

# --- phazite_ui: the window's components and the look ---
# A static library, as each layer below it, so that the tests can build the real playlist, piano roll and mixer
# and drive them with the mouse.
add_library(phazite_ui STATIC)

target_sources(phazite_ui PRIVATE
    src/ui/audioclip/AudioClipEditor.cpp
    src/ui/audioclip/AudioClipEditor.h
    src/ui/browser/Browser.cpp
    src/ui/browser/Browser.h
    src/ui/browser/CataloguePage.cpp
    src/ui/browser/CataloguePage.h
    src/ui/browser/FilterBar.cpp
    src/ui/browser/FilterBar.h
    src/ui/browser/PluginPicker.cpp
    src/ui/browser/PluginPicker.h
    src/ui/browser/SoundView.cpp
    src/ui/browser/SoundView.h
    src/ui/browser/TreeState.cpp
    src/ui/browser/TreeState.h
    src/ui/components/ArmButton.cpp
    src/ui/components/ArmButton.h
    src/ui/components/DayText.cpp
    src/ui/components/DayText.h
    src/ui/components/DialogKeys.h
    src/ui/components/FrozenButton.cpp
    src/ui/components/FrozenButton.h
    src/ui/components/Controls.cpp
    src/ui/components/Controls.h
    src/ui/components/DisplayTicker.cpp
    src/ui/components/DisplayTicker.h
    src/ui/components/EdgeHold.cpp
    src/ui/components/EdgeHold.h
    src/ui/components/InputMeter.cpp
    src/ui/components/InputMeter.h
    src/ui/components/InUse.cpp
    src/ui/components/InUse.h
    src/ui/components/KeptComponents.h
    src/ui/components/LinuxWindow.cpp
    src/ui/components/LinuxWindow.h
    src/ui/components/ListenerNoteText.cpp
    src/ui/components/ListenerNoteText.h
    src/ui/components/ListRowHover.h
    src/ui/components/ModalCard.cpp
    src/ui/components/ModalCard.h
    src/ui/components/ModulatorDrag.h
    src/ui/components/ParameterText.cpp
    src/ui/components/ParameterText.h
    src/ui/components/PeakBar.cpp
    src/ui/components/PeakBar.h
    src/ui/components/PictureList.cpp
    src/ui/components/PictureList.h
    src/ui/components/PowerSwitch.cpp
    src/ui/components/PowerSwitch.h
    src/ui/components/ScrollBarFade.cpp
    src/ui/components/ScrollBarFade.h
    src/ui/components/SectionHeader.cpp
    src/ui/components/SectionHeader.h
    src/ui/components/SightWatcher.h
    src/ui/components/StepButton.cpp
    src/ui/components/StepButton.h
    src/ui/components/ToolRow.cpp
    src/ui/components/ToolRow.h
    src/ui/components/TrackSwitch.cpp
    src/ui/components/TrackSwitch.h
    src/ui/components/TypedField.cpp
    src/ui/components/TypedField.h
    src/ui/components/ValueText.cpp
    src/ui/components/ValueText.h
    src/ui/components/ViewTitle.cpp
    src/ui/components/ViewTitle.h
    src/ui/components/WheelBurst.cpp
    src/ui/components/WheelBurst.h
    src/ui/components/WheelLatch.cpp
    src/ui/components/WheelLatch.h
    src/ui/components/WindowFrame.cpp
    src/ui/components/WindowFrame.h
    src/ui/components/WindowServices.cpp
    src/ui/components/WindowServices.h
    src/ui/components/WrappedLabel.cpp
    src/ui/components/WrappedLabel.h
    src/ui/devices/AgeEditor.cpp
    src/ui/devices/AgeEditor.h
    src/ui/devices/AmpEditor.cpp
    src/ui/devices/AmpEditor.h
    src/ui/devices/CompressorEditor.cpp
    src/ui/devices/CompressorEditor.h
    src/ui/devices/DelayEditor.cpp
    src/ui/devices/DelayEditor.h
    src/ui/devices/DeviceEditorBase.cpp
    src/ui/devices/DeviceEditorBase.h
    src/ui/devices/DeviceEditors.cpp
    src/ui/devices/DeviceEditors.h
    src/ui/devices/DeviceGraph.cpp
    src/ui/devices/DeviceGraph.h
    src/ui/devices/DeviceLayout.cpp
    src/ui/devices/DeviceLayout.h
    src/ui/devices/DeviceMenus.cpp
    src/ui/devices/DeviceMenus.h
    src/ui/devices/DeviceTint.cpp
    src/ui/devices/DeviceTint.h
    src/ui/devices/DeviceWindowContent.cpp
    src/ui/devices/DeviceWindowContent.h
    src/ui/devices/DrumSamplerEditor.cpp
    src/ui/devices/DrumSamplerEditor.h
    src/ui/devices/DynamicsCurve.cpp
    src/ui/devices/DynamicsCurve.h
    src/ui/devices/EqEditor.cpp
    src/ui/devices/EqEditor.h
    src/ui/devices/FilterEditor.cpp
    src/ui/devices/FilterEditor.h
    src/ui/devices/FmEditor.cpp
    src/ui/devices/FmEditor.h
    src/ui/devices/GraphChoice.cpp
    src/ui/devices/GraphChoice.h
    src/ui/devices/GraphDot.cpp
    src/ui/devices/GraphDot.h
    src/ui/devices/LevelHistoryView.cpp
    src/ui/devices/LevelHistoryView.h
    src/ui/devices/LimiterEditor.cpp
    src/ui/devices/LimiterEditor.h
    src/ui/devices/ModulatorEditor.cpp
    src/ui/devices/ModulatorEditor.h
    src/ui/devices/MotionEditor.cpp
    src/ui/devices/MotionEditor.h
    src/ui/devices/MultibandEditor.cpp
    src/ui/devices/MultibandEditor.h
    src/ui/devices/ParameterControls.cpp
    src/ui/devices/ParameterControls.h
    src/ui/devices/ParameterMuteSolo.cpp
    src/ui/devices/ParameterMuteSolo.h
    src/ui/devices/ReverbEditor.cpp
    src/ui/devices/ReverbEditor.h
    src/ui/devices/SamplerEditor.cpp
    src/ui/devices/SamplerEditor.h
    src/ui/devices/SamplerInstrumentView.cpp
    src/ui/devices/SamplerInstrumentView.h
    src/ui/devices/SaturatorEditor.cpp
    src/ui/devices/SaturatorEditor.h
    src/ui/devices/SidechainMenus.cpp
    src/ui/devices/SidechainMenus.h
    src/ui/devices/StereoEditor.cpp
    src/ui/devices/StereoEditor.h
    src/ui/devices/SweepPicture.cpp
    src/ui/devices/SweepPicture.h
    src/ui/devices/SynthEditor.cpp
    src/ui/devices/SynthEditor.h
    src/ui/devices/SynthParts.cpp
    src/ui/devices/SynthParts.h
    src/ui/devices/TimeEditor.cpp
    src/ui/devices/TimeEditor.h
    src/ui/devices/TunerEditor.cpp
    src/ui/devices/TunerEditor.h
    src/ui/devices/VocoderEditor.cpp
    src/ui/devices/VocoderEditor.h
    src/ui/devices/WavePicture.cpp
    src/ui/devices/WavePicture.h
    src/ui/input/AppInFront.cpp
    src/ui/input/AppInFront.h
    src/ui/input/CommandBridge.cpp
    src/ui/input/CommandBridge.h
    src/ui/input/CommandUI.cpp
    src/ui/input/CommandUI.h
    src/ui/input/ComputerKeyboard.cpp
    src/ui/input/ComputerKeyboard.h
    src/ui/input/DropScroll.cpp
    src/ui/input/DropScroll.h
    src/ui/input/HeldKeys.cpp
    src/ui/input/HeldKeys.h
    src/ui/input/InputGate.cpp
    src/ui/input/InputGate.h
    src/ui/input/KeyDispatcher.cpp
    src/ui/input/KeyDispatcher.h
    src/ui/input/KeyShares.cpp
    src/ui/input/KeyShares.h
    src/ui/input/KeyboardLayout.cpp
    src/ui/input/KeyboardLayout.h
    src/ui/input/Keymap.cpp
    src/ui/input/Keymap.h
    src/ui/input/KeymapStore.cpp
    src/ui/input/KeymapStore.h
    src/ui/input/LibraryDrag.cpp
    src/ui/input/LibraryDrag.h
    src/ui/input/PluginKeys.cpp
    src/ui/input/PluginKeys.h
    src/ui/input/PresetPick.cpp
    src/ui/input/PresetPick.h
    src/ui/input/TextFieldRelease.cpp
    src/ui/input/TextFieldRelease.h
    src/ui/input/WindowKeys.cpp
    src/ui/input/WindowKeys.h
    src/ui/mixer/ChannelStrip.cpp
    src/ui/mixer/ChannelStrip.h
    src/ui/mixer/ContainerEditor.cpp
    src/ui/mixer/ContainerEditor.h
    src/ui/mixer/DeviceLists.cpp
    src/ui/mixer/DeviceLists.h
    src/ui/mixer/DeviceSlots.cpp
    src/ui/mixer/DeviceSlots.h
    src/ui/mixer/DevicesView.cpp
    src/ui/mixer/DevicesView.h
    src/ui/mixer/Inspector.cpp
    src/ui/mixer/Inspector.h
    src/ui/mixer/InspectorFields.cpp
    src/ui/mixer/InspectorFields.h
    src/ui/mixer/InspectorPage.cpp
    src/ui/mixer/InspectorPage.h
    src/ui/mixer/InspectorPages.cpp
    src/ui/mixer/InspectorPages.h
    src/ui/mixer/InspectorTrackPage.cpp
    src/ui/mixer/InspectorTrackPage.h
    src/ui/mixer/MasterStrip.cpp
    src/ui/mixer/MasterStrip.h
    src/ui/mixer/MixCheckView.cpp
    src/ui/mixer/MixCheckView.h
    src/ui/mixer/MixerView.cpp
    src/ui/mixer/MixerView.h
    src/ui/mixer/ModulatorSlots.cpp
    src/ui/mixer/ModulatorSlots.h
    src/ui/mixer/RoutingMenus.cpp
    src/ui/mixer/RoutingMenus.h
    src/ui/mixer/StripParts.cpp
    src/ui/mixer/StripParts.h
    src/ui/mixer/StripRows.cpp
    src/ui/mixer/StripRows.h
    src/ui/pianoroll/DrumRows.cpp
    src/ui/pianoroll/DrumRows.h
    src/ui/pianoroll/PianoRoll.cpp
    src/ui/pianoroll/PianoRoll.h
    src/ui/pianoroll/PianoRollCommands.cpp
    src/ui/pianoroll/PianoRollControlLane.cpp
    src/ui/pianoroll/PianoRollDrags.cpp
    src/ui/pianoroll/PianoRollDrags.h
    src/ui/pianoroll/PianoRollLanes.cpp
    src/ui/pianoroll/PianoRollNoteTools.cpp
    src/ui/pianoroll/PianoRollNotes.cpp
    src/ui/pianoroll/PianoRollParts.h
    src/ui/pianoroll/PianoRollRows.cpp
    src/ui/playlist/ChordLane.cpp
    src/ui/playlist/ChordLane.h
    src/ui/playlist/ClipComponent.cpp
    src/ui/playlist/ClipComponent.h
    src/ui/playlist/ClipWaveform.cpp
    src/ui/playlist/ClipWaveform.h
    src/ui/playlist/ListenerConversation.cpp
    src/ui/playlist/ListenerConversation.h
    src/ui/playlist/ListenerNotesLane.cpp
    src/ui/playlist/ListenerNotesLane.h
    src/ui/playlist/Playlist.cpp
    src/ui/playlist/Playlist.h
    src/ui/playlist/PlaylistAutomation.cpp
    src/ui/playlist/PlaylistDrags.cpp
    src/ui/playlist/PlaylistDrags.h
    src/ui/playlist/PlaylistDrops.cpp
    src/ui/playlist/PlaylistParts.h
    src/ui/playlist/PlaylistRecording.cpp
    src/ui/playlist/PlaylistRows.cpp
    src/ui/playlist/PlaylistTools.cpp
    src/ui/playlist/PlaylistTracks.cpp
    src/ui/playlist/SectionsStrip.cpp
    src/ui/playlist/SectionsStrip.h
    src/ui/playlist/TempoLane.cpp
    src/ui/playlist/TempoLane.h
    src/ui/playlist/TrackHeader.cpp
    src/ui/playlist/TrackHeader.h
    src/ui/playlist/TrackHeights.cpp
    src/ui/playlist/TrackHeights.h
    src/ui/project/ListenerNotesPane.cpp
    src/ui/project/ListenerNotesPane.h
    src/ui/project/ProjectView.cpp
    src/ui/project/ProjectView.h
    src/ui/shell/AboutPanel.cpp
    src/ui/shell/AboutPanel.h
    src/ui/shell/ActivityBar.cpp
    src/ui/shell/ActivityBar.h
    src/ui/shell/AppShell.cpp
    src/ui/shell/AppShell.h
    src/ui/shell/AssistantSettings.cpp
    src/ui/shell/AssistantSettings.h
    src/ui/shell/AssistantView.cpp
    src/ui/shell/AssistantView.h
    src/ui/shell/AudioToMidiPanel.cpp
    src/ui/shell/AudioToMidiPanel.h
    src/ui/shell/CleanUpPanel.cpp
    src/ui/shell/CleanUpPanel.h
    src/ui/shell/CommandPalette.cpp
    src/ui/shell/CommandPalette.h
    src/ui/shell/CrashReportPanel.cpp
    src/ui/shell/CrashReportPanel.h
    src/ui/shell/DeviceNotices.cpp
    src/ui/shell/DeviceNotices.h
    src/ui/shell/ExportPanel.cpp
    src/ui/shell/ExportPanel.h
    src/ui/shell/GenreGuidePanel.cpp
    src/ui/shell/GenreGuidePanel.h
    src/ui/shell/Guide.cpp
    src/ui/shell/Guide.h
    src/ui/shell/HintBar.cpp
    src/ui/shell/HintBar.h
    src/ui/shell/LessonCard.cpp
    src/ui/shell/LessonCard.h
    src/ui/shell/Lessons.cpp
    src/ui/shell/Lessons.h
    src/ui/shell/ListenerNoteNotices.cpp
    src/ui/shell/ListenerNoteNotices.h
    src/ui/shell/ModelPanel.cpp
    src/ui/shell/ModelPanel.h
    src/ui/shell/NewProjectPanel.cpp
    src/ui/shell/NewProjectPanel.h
    src/ui/shell/NoticeCard.cpp
    src/ui/shell/NoticeCard.h
    src/ui/shell/Notices.cpp
    src/ui/shell/Notices.h
    src/ui/shell/OutlineStrip.cpp
    src/ui/shell/OutlineStrip.h
    src/ui/shell/PackCard.cpp
    src/ui/shell/PackCard.h
    src/ui/shell/PackRow.cpp
    src/ui/shell/PackRow.h
    src/ui/shell/PanelLayout.cpp
    src/ui/shell/PanelLayout.h
    src/ui/shell/Panels.cpp
    src/ui/shell/Panels.h
    src/ui/shell/ProgressionsPanel.cpp
    src/ui/shell/ProgressionsPanel.h
    src/ui/shell/ProgressPanel.cpp
    src/ui/shell/ProgressPanel.h
    src/ui/shell/SettingsPanel.cpp
    src/ui/shell/SettingsPanel.h
    src/ui/shell/SharedSongsPanel.cpp
    src/ui/shell/SharedSongsPanel.h
    src/ui/shell/ShareForm.cpp
    src/ui/shell/ShareForm.h
    src/ui/shell/ShellLayout.cpp
    src/ui/shell/ShellLayout.h
    src/ui/shell/ShortcutsEditor.cpp
    src/ui/shell/ShortcutsEditor.h
    src/ui/shell/SoundGeneratorPanel.cpp
    src/ui/shell/SoundGeneratorPanel.h
    src/ui/shell/StatusBar.cpp
    src/ui/shell/StatusBar.h
    src/ui/shell/StatusItem.cpp
    src/ui/shell/StatusItem.h
    src/ui/shell/TempoStretchPanel.cpp
    src/ui/shell/TempoStretchPanel.h
    src/ui/shell/TitleBar.cpp
    src/ui/shell/TitleBar.h
    src/ui/shell/TopBar.cpp
    src/ui/shell/TopBar.h
    src/ui/shell/TransportDisplay.cpp
    src/ui/shell/TransportDisplay.h
    src/ui/shell/UpdatePanel.cpp
    src/ui/shell/UpdatePanel.h
    src/ui/shell/UsagePanels.cpp
    src/ui/shell/UsagePanels.h
    src/ui/shell/UsageWatch.cpp
    src/ui/shell/UsageWatch.h
    src/ui/shell/Welcome.cpp
    src/ui/shell/Welcome.h
    src/ui/theme/ButtonRole.cpp
    src/ui/theme/ButtonRole.h
    src/ui/theme/DesignTokens.cpp
    src/ui/theme/DesignTokens.h
    src/ui/theme/Icons.cpp
    src/ui/theme/Icons.h
    src/ui/theme/KeptText.cpp
    src/ui/theme/KeptText.h
    src/ui/theme/LookAndFeel.cpp
    src/ui/theme/LookAndFeel.h
    src/ui/theme/LookAndFeelWindows.cpp
    src/ui/theme/Materials.cpp
    src/ui/theme/Materials.h
    src/ui/theme/MaterialsClassic.cpp
    src/ui/theme/MaterialsLooks.h
    src/ui/theme/MaterialsPorcelain.cpp
    src/ui/theme/MaterialsShapes.cpp
    src/ui/theme/MaterialsShapes.h
    src/ui/theme/MaterialsSlate.cpp
    src/ui/theme/Popups.cpp
    src/ui/theme/Popups.h
    src/ui/theme/ThemeFile.cpp
    src/ui/theme/ThemeFile.h
    src/ui/theme/TrackHue.cpp
    src/ui/theme/TrackHue.h
    src/ui/theme/WindowButton.cpp
    src/ui/theme/WindowButton.h
    src/ui/theme/WindowHints.cpp
    src/ui/theme/WindowHints.h
    src/ui/timeline/EditorView.cpp
    src/ui/timeline/EditorView.h
    src/ui/timeline/FrameLog.cpp
    src/ui/timeline/FrameLog.h
    src/ui/timeline/KeptSong.cpp
    src/ui/timeline/KeptSong.h
    src/ui/timeline/PlayheadFollow.cpp
    src/ui/timeline/PlayheadFollow.h
    src/ui/timeline/RulerBars.cpp
    src/ui/timeline/RulerBars.h
    src/ui/timeline/SmartTool.cpp
    src/ui/timeline/SmartTool.h
    src/ui/timeline/SongPlaceText.cpp
    src/ui/timeline/SongPlaceText.h
    src/ui/timeline/TimeSignatureMenu.cpp
    src/ui/timeline/TimeSignatureMenu.h
    src/ui/timeline/TimelineEditor.cpp
    src/ui/timeline/TimelineEditor.h
    src/ui/timeline/TimelineGesture.cpp
    src/ui/timeline/TimelineGesture.h
    src/ui/timeline/TimelineGrid.cpp
    src/ui/timeline/TimelineGrid.h
    src/ui/timeline/TimelineOverview.cpp
    src/ui/timeline/TimelineOverview.h
    src/ui/timeline/TimelineParts.cpp
    src/ui/timeline/TimelineParts.h
    src/ui/timeline/TimelineScrolls.cpp
    src/ui/timeline/TimelineScrolls.h
    src/ui/timeline/TimelineView.cpp
    src/ui/timeline/TimelineView.h
    src/ui/timeline/ToolChoice.cpp
    src/ui/timeline/ToolChoice.h
    src/ui/timeline/ZoomHistory.h
    src/ui/versions/BranchPicker.cpp
    src/ui/versions/BranchPicker.h
    src/ui/versions/VersionsView.cpp
    src/ui/versions/VersionsView.h)

target_link_libraries(phazite_ui
    PUBLIC phazite_services phazite_player phazite_model phazite_devices phazite_text phazite_juce
    PRIVATE phazite_data)
phazite_use_design_tokens(phazite_ui)
phazite_precompile_juce(phazite_ui ${PHAZITE_UI_MODULES})

# --- phazite_app: the app's parts (the main window, the open project, the song's commands), in a library the tests
# link, so the app's logic can be tested without a window. The Phazite executable is Main.cpp. ---
add_library(phazite_app STATIC)

target_sources(phazite_app PRIVATE
    src/app/AppCommands.cpp
    src/app/AppCommands.h
    src/app/AppServices.cpp
    src/app/AppServices.h
    src/app/CrashWriter.cpp
    src/app/CrashWriter.h
    src/app/InputHold.cpp
    src/app/InputHold.h
    src/app/MainWindow.cpp
    src/app/MainWindow.h
    src/app/PluginWindow.cpp
    src/app/PluginWindow.h
    src/app/ProjectSession.cpp
    src/app/ProjectSession.h
    src/app/RunMarker.cpp
    src/app/RunMarker.h
    src/app/SandboxedEditor.cpp
    src/app/SandboxedEditor.h
    src/app/SessionEnd.cpp
    src/app/SessionEnd.h
    src/app/SessionState.cpp
    src/app/SessionState.h
    src/app/SideWindow.cpp
    src/app/SideWindow.h)

# A second start, of which JUCE tells the Phazite that runs on the other systems.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(phazite_app PRIVATE src/app/SecondStart.cpp src/app/SecondStart.h)
endif()

phazite_use_design_tokens(phazite_app)
phazite_precompile_juce(phazite_app ${PHAZITE_UI_MODULES})
target_link_libraries(phazite_app
    PUBLIC phazite_ui phazite_services phazite_player phazite_model phazite_juce
    PRIVATE phazite_devices phazite_text)

# --- The app ---
# Its icon (Windows' .ico, macOS's .icns) is made from Phazite's logo by JUCE's juceaide as CMake configures, so a change to
# the logo configures again.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS resources/logo/phazite.svg)

juce_add_gui_app(Phazite
    PRODUCT_NAME "Phazite"
    COMPANY_NAME "Phazite"
    COMPANY_COPYRIGHT "${PHAZITE_COPYRIGHT}"
    BUNDLE_ID "io.github.august-byrne.phazite"
    ICON_BIG resources/logo/phazite.svg
    MICROPHONE_PERMISSION_ENABLED TRUE
    NEEDS_CURL FALSE
    NEEDS_WEB_BROWSER FALSE
    PLUGINHOST_AU TRUE)

target_sources(Phazite PRIVATE src/app/Main.cpp)

target_compile_definitions(Phazite PRIVATE
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:Phazite,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:Phazite,JUCE_VERSION>")

phazite_use_design_tokens(Phazite)
target_link_libraries(Phazite PRIVATE phazite_app phazite_ui phazite_services phazite_player phazite_model phazite_text
    phazite_juce)
phazite_add_sanitizer_runtime(Phazite)
phazite_name_places(Phazite)

# --- PhaziteGallery: the design tokens, the base controls and the window's pieces on pages, in each theme and at each
# scale, for a designer who edits resources/design (docs/designer-guide.md, src/gallery/README.md). It reads the theme files
# as they are saved from the repository's resources/design, compiled in for this target alone, and Inter from the
# repository's resources/fonts. A tool of the repository's: never installed, not in the installer. ---
juce_add_gui_app(PhaziteGallery
    PRODUCT_NAME "PhaziteGallery"
    COMPANY_NAME "Phazite"
    COMPANY_COPYRIGHT "${PHAZITE_COPYRIGHT}"
    BUNDLE_ID "io.github.august-byrne.phazite.gallery"
    ICON_BIG resources/logo/phazite.svg
    NEEDS_CURL FALSE
    NEEDS_WEB_BROWSER FALSE)

target_sources(PhaziteGallery PRIVATE
    src/gallery/Gallery.cpp
    src/gallery/Gallery.h
    src/gallery/GalleryMain.cpp
    src/gallery/Pages.cpp
    src/gallery/Pages.h
    src/gallery/StandIns.cpp
    src/gallery/StandIns.h
    src/gallery/ThemeWatcher.cpp
    src/gallery/ThemeWatcher.h)

target_compile_definitions(PhaziteGallery PRIVATE
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:PhaziteGallery,JUCE_VERSION>"
    PHAZITE_DESIGN_TOKENS_SOURCE="${PHAZITE_DESIGN_TOKENS_DIR}")

phazite_use_design_tokens(PhaziteGallery)
target_link_libraries(PhaziteGallery PRIVATE phazite_ui phazite_services phazite_model phazite_text phazite_juce)
phazite_add_sanitizer_runtime(PhaziteGallery)

# --- PhaziteHost: the helper program that hosts plug-ins for Phazite, each in a process of its own or with others, so
# that one that crashes or hangs can't take the song with it. Its code is in phazite_host, which the tests' helper links
# too: with the sandbox's and the devices', and nothing of the song. It goes next to the app, which starts it. ---
add_library(phazite_host STATIC)
target_sources(phazite_host PRIVATE
    src/host/core/Editor.cpp
    src/host/core/Editor.h
    src/host/core/Host.cpp
    src/host/core/Host.h
    src/host/core/Instance.cpp
    src/host/core/Instance.h
    src/host/core/Platform.cpp)
target_link_libraries(phazite_host
    PUBLIC phazite_sandbox phazite_juce
    PRIVATE phazite_devices phazite_text)

juce_add_gui_app(PhaziteHost
    PRODUCT_NAME "PhaziteHost"
    COMPANY_NAME "Phazite"
    COMPANY_COPYRIGHT "${PHAZITE_COPYRIGHT}"
    BUNDLE_ID "io.github.august-byrne.phazite.host"
    ICON_BIG resources/logo/phazite.svg # the app's, so that Task Manager shows the helper as Phazite's
    NEEDS_CURL FALSE
    NEEDS_WEB_BROWSER FALSE
    PLUGINHOST_AU TRUE)

target_sources(PhaziteHost PRIVATE src/host/app/HostMain.cpp src/host/app/Formats.cpp)
target_compile_definitions(PhaziteHost PRIVATE JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:PhaziteHost,JUCE_VERSION>")
target_link_libraries(PhaziteHost PRIVATE phazite_host phazite_text phazite_juce)
phazite_add_sanitizer_runtime(PhaziteHost)

# Phazite's licence, and the notices of the code and fonts from others that it is built with, which their licences ask to go
# with every copy (resources/licenses/notices.json: JUCE and what it bundles, Rubber Band's GPL, r8brain-free-src, Inter's
# OFL, Lucide, VS Code's themes and the rest): written as CMake configures (cmake/PhaziteNotices.cmake) and put next to the
# app, licenses/ and NOTICES.txt, which the About box reads and the installer installs.
phazite_write_notices("${CMAKE_BINARY_DIR}/notices")

# What goes next to the app, which runs from there and which the installer packs (packaging/windows/Phazite.iss):
# - the plug-ins' helper, PhaziteHost, which the app starts;
# - the UI font, Inter, and the serif, Newsreader (both SIL Open Font License 1.1), as separate files with their licence texts
#   (fonts/Inter, fonts/Newsreader), as CLAUDE.md asks of fonts; ui::LookAndFeel loads them from there;
# - Phazite's own presets for its devices, data files that the browser and the devices' Presets menus list
#   (presets/<device>/<kind>); services/Library.h finds them there;
# - Phazite's own instruments, which its sampler plays (instruments/: model/devices/MeasuredInstrumentFile.h);
# - the catalogue of free plug-ins that can be installed from inside Phazite (catalogue/catalogue.json:
#   services/Catalogue.h);
# - the notices above (licenses/, NOTICES.txt).
# On every build of the app, made what the build has now (cmake/SyncAppFolder.cmake): a file deleted from the sources goes from
# there too, and the helper is the one just built.
add_custom_target(phazite_app_folder
    COMMAND "${CMAKE_COMMAND}" "-DAPP_FOLDER=$<TARGET_FILE_DIR:Phazite>"
            "-DFOLDERS=${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts=fonts$<SEMICOLON>${CMAKE_CURRENT_SOURCE_DIR}/resources/presets=presets$<SEMICOLON>${CMAKE_CURRENT_SOURCE_DIR}/resources/instruments=instruments$<SEMICOLON>${CMAKE_CURRENT_SOURCE_DIR}/resources/catalogue=catalogue$<SEMICOLON>${CMAKE_BINARY_DIR}/notices/licenses=licenses"
            "-DFILES=$<TARGET_FILE:PhaziteHost>$<SEMICOLON>${CMAKE_BINARY_DIR}/notices/NOTICES.txt"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/SyncAppFolder.cmake"
    COMMENT "Making what goes next to the app what the build has"
    VERBATIM)

add_dependencies(phazite_app_folder PhaziteHost)
add_dependencies(Phazite phazite_app_folder)

# --- The installer, on Windows: Inno Setup 6.6 or newer (tools\setup-windows.cmd installs it) compiles
# packaging/windows/Phazite.iss into build/<preset>/installer/Phazite-<version>-Setup.exe, from the app's folder and the
# notices, and writes beside it the installer's SHA-256 (cmake/WriteSha256.cmake) and the list of Phazite's functions that
# its crash reports are read with (cmake/MakePlacesList.cmake). Build it from the release preset:
#   cmake --build --preset windows-release --target installer
if(WIN32)
    set(_phazite_programs_x86 "ProgramFiles(x86)")
    find_program(PHAZITE_ISCC ISCC
        HINTS "$ENV{${_phazite_programs_x86}}/Inno Setup 6" "$ENV{ProgramFiles}/Inno Setup 6" "$ENV{LOCALAPPDATA}/Programs/Inno Setup 6"
        DOC "Inno Setup's compiler, which builds Phazite's installer (the installer target)")

    set(_phazite_installer_name "Phazite-${PROJECT_VERSION}-Setup")
    set(_phazite_installer_folder "${CMAKE_BINARY_DIR}/installer")
    # Where juceaide put the app's icon.ico. JUCE workaround B4 (docs/juce-workarounds.md).
    get_target_property(_phazite_generated Phazite JUCE_GENERATED_SOURCES_DIRECTORY)

    if(PHAZITE_ISCC)
        add_custom_target(installer
            COMMAND "${PHAZITE_ISCC}" /Q
                    "/DAppVersion=${PROJECT_VERSION}"
                    "/DCopyright=${PHAZITE_COPYRIGHT}"
                    "/DSourceUrl=${PHAZITE_SOURCE_URL}"
                    "/DAppFolder=$<PATH:NATIVE_PATH,$<TARGET_FILE_DIR:Phazite>>"
                    "/DNoticesFolder=$<PATH:NATIVE_PATH,${CMAKE_BINARY_DIR}/notices>"
                    "/DIconFile=$<PATH:NATIVE_PATH,${_phazite_generated}/icon.ico>"
                    "/DOutputFolder=$<PATH:NATIVE_PATH,${_phazite_installer_folder}>"
                    "/DOutputName=${_phazite_installer_name}"
                    "$<PATH:NATIVE_PATH,${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/Phazite.iss>"
            COMMAND "${CMAKE_COMMAND}" "-DINSTALLER=${_phazite_installer_folder}/${_phazite_installer_name}.exe"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteSha256.cmake"
            COMMAND "${CMAKE_COMMAND}" "-DMAP=${CMAKE_BINARY_DIR}/places/Phazite.map"
                    "-DLIST=${_phazite_installer_folder}/Phazite-${PROJECT_VERSION}-places.gz"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/MakePlacesList.cmake"
            COMMENT "Building Phazite's installer with Inno Setup"
            VERBATIM)
    else()
        add_custom_target(installer
            COMMAND "${CMAKE_COMMAND}" -E echo "Phazite's installer needs Inno Setup 6.6 or newer, which CMake didn't find. Run tools\\setup-windows.cmd, then configure again."
            COMMAND "${CMAKE_COMMAND}" -E false
            VERBATIM)
    endif()

    add_dependencies(installer Phazite) # and so PhaziteHost, which goes next to it
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include("${CMAKE_CURRENT_LIST_DIR}/cmake/LinuxInstall.cmake") # its rules for Linux, and an archive with a script (archive)
endif()

# --- phazite_soundkit: renders Phazite Sounds, the pack Phazite offers to download, from the recipes in the
# phazite-sounds repository (CC0 sample libraries and its own synthesis), and zips it for a release. It is run by hand
# when the sounds change, not as part of the build. ---
juce_add_console_app(phazite_soundkit)

target_sources(phazite_soundkit PRIVATE
    tools/soundkit/Effects.cpp
    tools/soundkit/Effects.h
    tools/soundkit/Loops.cpp
    tools/soundkit/Loops.h
    tools/soundkit/Recordings.cpp
    tools/soundkit/Recordings.h
    tools/soundkit/SoundKit.cpp
    tools/soundkit/Sounds.cpp
    tools/soundkit/Sounds.h
    tools/soundkit/Synthesis.cpp
    tools/soundkit/Synthesis.h)

target_link_libraries(phazite_soundkit PRIVATE phazite_engine phazite_devices phazite_juce)
phazite_add_sanitizer_runtime(phazite_soundkit)

# --- Tests: doctest (MIT, external/doctest). Run them with `ctest --preset <preset>`. ---
option(PHAZITE_BUILD_TESTS "Build Phazite's unit tests (phazite_tests and the small programs beside it)" ON)

if(PHAZITE_BUILD_TESTS)
    enable_testing()

    # What every test program is made with (tests/README.md): what runs the tests and fails one that a JUCE assertion fires in
    # (TestRunner.h), what a test needs of it (TestBasics.h), the audio thread's monitor, and what says where a test stalled or
    # crashed. An OBJECT library: each program that links it has all of it, the parts that nothing names too (the listener
    # doctest calls, the program's own malloc and free).
    add_library(phazite_test_support OBJECT)

    target_sources(phazite_test_support PRIVATE
        tests/AudioThreadMonitor.cpp
        tests/AudioThreadMonitor.h
        tests/CrashReport.cpp
        tests/CrashReport.h
        tests/StallReport.cpp
        tests/StallReport.h
        tests/TestBasics.h
        tests/TestRunner.cpp
        tests/TestRunner.h
        tests/ThreadStacks.cpp
        tests/ThreadStacks.h)

    target_link_libraries(phazite_test_support
        PUBLIC phazite_juce
        PRIVATE phazite_devices)
    target_include_directories(phazite_test_support SYSTEM PUBLIC external/doctest) # its warnings off: it is third-party

    # Makes a program a test program.
    function(phazite_make_test_program target)
        target_link_libraries(${target} PRIVATE phazite_test_support)
        phazite_add_sanitizer_runtime(${target})

        # On Linux it exports its symbols (-rdynamic): its own malloc and free, and its own pthread_mutex_lock and the other
        # functions a thread waits for another with, which the real-time audit counts allocations and locks with in place of
        # glibc's; and its functions' names, which name where they came from (tests/AudioThreadMonitor.cpp).
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            set_target_properties(${target} PROPERTIES ENABLE_EXPORTS ON)
        endif()
    endfunction()

    # Has a program that links some of the layers and none above them link the ones named whole: every file of theirs, not only
    # those the program reaches, so that a call from any of them to a layer above doesn't link.
    function(phazite_link_whole target)
        list(JOIN ARGN "," _libraries)
        set_target_properties(${target} PROPERTIES LINK_LIBRARY_OVERRIDE "WHOLE_ARCHIVE,${_libraries}")
    endfunction()

    # phazite_engine_tests: the engine and what is below it, with nothing above them.
    juce_add_console_app(phazite_engine_tests)

    target_sources(phazite_engine_tests PRIVATE
        tests/EngineTestMain.cpp
        tests/EngineAloneTests.cpp)

    phazite_make_test_program(phazite_engine_tests)
    target_link_libraries(phazite_engine_tests PRIVATE phazite_engine phazite_devices phazite_juce)
    phazite_link_whole(phazite_engine_tests phazite_engine phazite_devices phazite_text)

    # phazite_song_tests: the song with nothing to play it, in a program that has no player.
    juce_add_console_app(phazite_song_tests)

    target_sources(phazite_song_tests PRIVATE
        tests/SongTestMain.cpp
        tests/SongAloneTests.cpp)

    phazite_make_test_program(phazite_song_tests)
    target_link_libraries(phazite_song_tests PRIVATE phazite_model phazite_devices phazite_juce)
    phazite_link_whole(phazite_song_tests phazite_model)

    # phazite_tests: every other test, with the whole app.
    juce_add_console_app(phazite_tests)

    target_sources(phazite_tests PRIVATE
        tests/TestMain.cpp
        tests/TestHelpers.h
        tests/AboutPanelTests.cpp
        tests/ActivityBarTests.cpp
        tests/AgeTests.cpp
        tests/AiControlTests.cpp
        tests/AssistantChatTests.cpp
        tests/AssistantEditsTests.cpp
        tests/AssistantViewTests.cpp
        tests/AiToolsTests.cpp
        tests/AliasAudioTests.cpp
        tests/AliasNotesTests.cpp
        tests/AmpCaptureTests.cpp
        tests/AmpTests.cpp
        tests/AntialiasingTests.cpp
        tests/AppInfoTests.cpp
        tests/ApplyAlike.cpp
        tests/ApplyAlike.h
        tests/ApplyAlikeTests.cpp
        tests/ApplyFromTree.h
        tests/AppInFrontTests.cpp
        tests/AppScreen.h
        tests/AppShellTests.cpp
        tests/AppTests.cpp
        tests/AudioClipEditorTests.cpp
        tests/AudioDevicesTests.cpp
        tests/DeviceNoticesTests.cpp
        tests/AudioSettingsTests.cpp
        tests/AudioClipModelTests.cpp
        tests/AudioGlitchTests.cpp
        tests/AudioRecordingTests.cpp
        tests/AudioToMidiTests.cpp
        tests/AudioWorkTests.cpp
        tests/AutomationFollowsClipsTests.cpp
        tests/AutomationLaneTests.cpp
        tests/AutomationModelTests.cpp
        tests/AutomationOfTheGoneTests.cpp
        tests/BackgroundJobsTests.cpp
        tests/BasicPitchNetworkTests.cpp
        tests/BasicPitchNotesTests.cpp
        tests/BeatRangeTests.cpp
        tests/BeatsTests.cpp
        tests/BenchmarkGates.cpp
        tests/Benchmarks.cpp
        tests/BenchmarkSong.cpp
        tests/BenchmarkSong.h
        tests/BrowserFilterTests.cpp
        tests/BrowserModelTests.cpp
        tests/BrowserTests.cpp
        tests/BrowserTreeStateTests.cpp
        tests/ButtonIntentTests.cpp
        tests/ButtonIntentWalk.h
        tests/CatalogueInstallTests.cpp
        tests/CatalogueOnlineTests.cpp
        tests/CataloguePackTests.cpp
        tests/CataloguePageTests.cpp
        tests/CatalogueTestHelpers.h
        tests/CatalogueTests.cpp
        tests/ChangesAlike.cpp
        tests/ChangesAlike.h
        tests/ChatFormatsTests.cpp
        tests/ChatServer.h
        tests/ChatStreams.h
        tests/ChatSetupTests.cpp
        tests/ChordDetectionTests.cpp
        tests/ChordLaneTests.cpp
        tests/ChordLaneValueTests.cpp
        tests/CleanUpTests.cpp
        tests/ChordModelTests.cpp
        tests/ChordValueTests.cpp
        tests/ChorusTests.cpp
        tests/ClipboardTests.cpp
        tests/ClipTests.cpp
        tests/ClipWaveformTests.cpp
        tests/ClipAudioTests.cpp
        tests/CommandGoldenTests.cpp
        tests/CommandPaletteTests.cpp
        tests/CommandTests.cpp
        tests/CommandValueTests.cpp
        tests/CompilerProbeTests.cpp
        tests/CompressorEditorTests.cpp
        tests/CompressorTests.cpp
        tests/ComputerKeyboardTests.cpp
        tests/ConsolidateTests.cpp
        tests/ContainerChainTests.cpp
        tests/ContainerTests.cpp
        tests/ContainerUiTests.cpp
        tests/ControlGridTests.cpp
        tests/ControlLaneTests.cpp
        tests/ControlMessages.h
        tests/ControlsTests.cpp
        tests/ConvolutionTests.cpp
        tests/CrashReportsTests.cpp
        tests/CrashWriterTests.cpp
        tests/CurlStreamTests.cpp
        tests/CurveValuesTests.cpp
        tests/DawProjectTests.cpp
        tests/DelayTests.cpp
        tests/DesignTokenGeneratorTests.cpp
        tests/DesignTokenTests.cpp
        tests/DeviceConformanceTests.cpp
        tests/DeviceEditorTests.cpp
        tests/DeviceFrameTests.cpp
        tests/DeviceHeaderRowTests.cpp
        tests/DeviceInfoTests.cpp
        tests/DeviceListsTests.cpp
        tests/DevicePartsTests.cpp
        tests/DeviceReadersTests.cpp
        tests/DeviceStatesTests.cpp
        tests/DeviceStoreValueTests.cpp
        tests/DeviceWritersTests.cpp
        tests/DevicesKeeperTests.cpp
        tests/DevicesValueTests.cpp
        tests/DevicesVersionsTests.cpp
        tests/DevicesViewTests.cpp
        tests/DownloadTests.cpp
        tests/DragPointerTests.cpp
        tests/DropScrollTests.cpp
        tests/DrumRowTests.cpp
        tests/DrumSamplerEditorTests.cpp
        tests/DrumSamplerTests.cpp
        tests/DrumSynthesisTests.cpp
        tests/DspProbe.cpp
        tests/DspProbe.h
        tests/DspTests.cpp
        tests/DynamicsCurveTests.cpp
        tests/EditingWithoutPlayerTests.cpp
        tests/EditorDragTests.cpp
        tests/EditorScreens.h
        tests/EditorToolTests.cpp
        tests/ElementTreeTests.cpp
        tests/EnginePlayback.h
        tests/EnginePlaybackTests.cpp
        tests/EngineTests.cpp
        tests/EngineTransportTests.cpp
        tests/EffectDeviceTests.cpp
        tests/EffectEditorTests.cpp
        tests/EqEditorTests.cpp
        tests/EqualizerTests.cpp
        tests/ExampleSongTests.cpp
        tests/ExportPartTests.cpp
        tests/ExportPartWindowTests.cpp
        tests/ExportTests.cpp
        tests/FactoryPresetTests.cpp
        tests/FastMathTests.cpp
        tests/FilterTests.cpp
        tests/FmEditorTests.cpp
        tests/FmSynthTests.cpp
        tests/FrameLogTests.cpp
        tests/FuzzTests.cpp
        tests/Fuzzer.cpp
        tests/Fuzzer.h
        tests/FreezeTests.cpp
        tests/GenreGuideTests.cpp
        tests/GlideTests.cpp
        tests/GoldenDesignTokenTests.cpp
        tests/GoldenEditorTests.cpp
        tests/GoldenFiles.cpp
        tests/GoldenFiles.h
        tests/GoldenFormatTests.cpp
        tests/GoldenLiveTests.cpp
        tests/GoldenMetronomeTests.cpp
        tests/GoldenMixerTests.cpp
        tests/GoldenModulationTests.cpp
        tests/GoldenProjectTests.cpp
        tests/GoldenRenderTests.cpp
        tests/GraphAxesTests.cpp
        tests/GraphDragTests.cpp
        tests/GraphEditingTests.cpp
        tests/HeardNotesTests.cpp
        tests/HeldFile.cpp
        tests/HeldFile.h
        tests/HeldKeysTests.cpp
        tests/HeldNoteTests.cpp
        tests/HelperWindows.cpp
        tests/HelperWindows.h
        tests/HttpAnswerTests.cpp
        tests/HttpServerTests.cpp
        tests/HttpTestClient.h
        tests/GuideTests.cpp
        tests/HostedDevice.h
        tests/IconTests.cpp
        tests/ImportTests.cpp
        tests/InconsistentProjectTests.cpp
        tests/InspectorTests.cpp
        tests/InstrumentFiles.h
        tests/JsonTests.cpp
        tests/KeptComponentsTests.cpp
        tests/KeptTextTests.cpp
        tests/LeftOutPluginsTests.cpp
        tests/LibraryTests.cpp
        tests/LimiterEditorTests.cpp
        tests/LimiterTests.cpp
        tests/LessonsTests.cpp
        tests/LinuxWindowTests.cpp
        tests/ListenerConversationTests.cpp
        tests/ListenerNotesLaneTests.cpp
        tests/ListenerNotesTests.cpp
        tests/LiveInputTests.cpp
        tests/LockFreeTests.cpp
        tests/LookFrames.cpp
        tests/LookFrames.h
        tests/M4aFileTests.cpp
        tests/M4aFiles.cpp
        tests/M4aFiles.h
        tests/MidiExportTests.cpp
        tests/MidiFileWriterTests.cpp
        tests/MidiLinkTests.cpp
        tests/MidiLinksValueTests.cpp
        tests/MainThreadTests.cpp
        tests/MainWindowTests.cpp
        tests/MaterialsTests.cpp
        tests/McpServerTests.cpp
        tests/MeasuredHitTests.cpp
        tests/MeasuredInstrumentTests.cpp
        tests/MergeAlike.cpp
        tests/MergeAlike.h
        tests/MergeAlikeTests.cpp
        tests/MergeFromTree.h
        tests/LongRun.cpp
        tests/MessageQueueTests.cpp
        tests/MessageThreadWorkBenchmarks.cpp
        tests/MetronomeTests.cpp
        tests/ModelFuzzTests.cpp
        tests/ModelRunnerTests.cpp
        tests/ModelStoreTests.cpp
        tests/ModulationModelTests.cpp
        tests/ModulationValueTests.cpp
        tests/ModulationWritersTests.cpp
        tests/ModulationUiTests.cpp
        tests/MixCheckTests.cpp
        tests/MixCheckViewTests.cpp
        tests/MixMeterTests.cpp
        tests/MixerModelTests.cpp
        tests/MixerTests.cpp
        tests/MixerViewTests.cpp
        tests/MotionEffectTests.cpp
        tests/MotionTestHelpers.h
        tests/MotionTests.cpp
        tests/Mp3FileTests.cpp
        tests/MultibandEditorTests.cpp
        tests/MultibandTests.cpp
        tests/NewProjectTests.cpp
        tests/NoteIDTests.cpp
        tests/NoteTests.cpp
        tests/NoticesTests.cpp
        tests/NotesModelTests.cpp
        tests/NotesScreen.h
        tests/NumbersTests.cpp
        tests/OpusFiles.cpp
        tests/OpusFiles.h
        tests/OpusWriterTests.cpp
        tests/PackOfferTests.cpp
        tests/PaintCheck.cpp
        tests/PaintCheck.h
        tests/PaintTests.cpp
        tests/PanelLayoutTests.cpp
        tests/PanelsTests.cpp
        tests/ParameterHandleTests.cpp
        tests/PerformanceCounts.cpp
        tests/PerformanceCounts.h
        tests/PerformanceGateTests.cpp
        tests/PianoPackTests.cpp
        tests/PianoRollControlLaneTests.cpp
        tests/PianoRollTests.cpp
        tests/PictureChoiceTests.cpp
        tests/PiecesAlike.cpp
        tests/PiecesAlike.h
        tests/PlainFolder.h
        tests/PlanCheck.cpp
        tests/PlanCheck.h
        tests/PlanEndTests.cpp
        tests/PlanSwitchTests.cpp
        tests/PlaybackConditionTests.cpp
        tests/PlaybackConditions.h
        tests/PlaybackTests.cpp
        tests/PlayheadClockTests.cpp
        tests/PlayingTests.cpp
        tests/PlaylistModelTests.cpp
        tests/PluginKeysTests.cpp
        tests/PluginParametersTests.cpp
        tests/PluginWindowTests.cpp
        tests/PlaylistTests.cpp
        tests/PopupsTests.cpp
        tests/PresetReport.cpp
        tests/PresetTests.cpp
        tests/ProcessMemory.cpp
        tests/ProcessMemory.h
        tests/ProjectContentsTests.cpp
        tests/ProjectContextTests.cpp
        tests/ProjectPlayerTests.cpp
        tests/ProjectTests.cpp
        tests/ProjectViewTests.cpp
        tests/RandomEdits.cpp
        tests/RandomEdits.h
        tests/RandomSongTests.cpp
        tests/ReadmePicture.cpp
        tests/RealPaths.h
        tests/RealTimePlayback.h
        tests/RealtimeAuditTests.cpp
        tests/ReferenceApply.cpp
        tests/ReferenceApply.h
        tests/ReferenceDiff.cpp
        tests/ReferenceDiff.h
        tests/ReferenceMerge.cpp
        tests/ReferenceMerge.h
        tests/ReferenceSplitter.cpp
        tests/ReferenceSplitter.h
        tests/ReferencesTests.cpp
        tests/RenderAheadTests.cpp
        tests/RenderHarness.cpp
        tests/RenderHarness.h
        tests/RecordingFileTests.cpp
        tests/RecordingTests.cpp
        tests/RepresentativeSong.h
        tests/RoutingTests.cpp
        tests/ReverbEditorTests.cpp
        tests/ReverbImpulseTests.cpp
        tests/ReverbTests.cpp
        tests/RgbColourTests.cpp
        tests/SamplerEditorTests.cpp
        tests/SamplerInstrumentEditorTests.cpp
        tests/SamplerInstrumentModelTests.cpp
        tests/SamplerInstrumentTests.cpp
        tests/SamplerModelTests.cpp
        tests/SamplerTests.cpp
        tests/SavedNamesTests.cpp
        tests/SamplingProfile.cpp
        tests/SamplingProfile.h
        tests/SandboxBenchmarks.cpp
        tests/SandboxTests.cpp
        tests/SandboxedPluginTests.cpp
        tests/SandboxedPlugins.h
        tests/SaturatorTests.cpp
        tests/SavedCopyTests.cpp
        tests/SchemaTests.cpp
        tests/ScriptCommandTests.cpp
        tests/ScriptEditTests.cpp
        tests/ScriptTestHelpers.h
        tests/ScrollingFrameTests.cpp
        tests/SecondStartTests.cpp
        tests/SectionTests.cpp
        tests/SectionsValueTests.cpp
        tests/SelectionTests.cpp
        tests/SendsValueTests.cpp
        tests/SessionIdle.h
        tests/SessionStateTests.cpp
        tests/SettingsModalTests.cpp
        tests/SettingsPanelTests.cpp
        tests/SettingsTests.cpp
        tests/SfzCheck.cpp
        tests/SfzCheck.h
        tests/SfzReaderTests.cpp
        tests/ShellLayoutTests.cpp
        tests/SharedFileTests.cpp
        tests/SharedSongTests.cpp
        tests/SharedStemsTests.cpp
        tests/SharedNotes.h
        tests/SharedVersionsTests.cpp
        tests/SharingStandIn.h
        tests/SharingTests.cpp
        tests/SharingWindowsTests.cpp
        tests/ShippedProgramsTests.cpp
        tests/ShortcutTests.cpp
        tests/ShortcutsEditorTests.cpp
        tests/SidechainPresetTests.cpp
        tests/SidechainTests.cpp
        tests/SitePictures.cpp
        tests/SongCheck.cpp
        tests/SongCheck.h
        tests/SongDiffTests.cpp
        tests/SongHistoryTests.cpp
        tests/SongIDs.h
        tests/SongLinksTests.cpp
        tests/SongOwnAreasTests.cpp
        tests/SongOwnValueTests.cpp
        tests/SongPiecesTests.cpp
        tests/SongPlaceTextTests.cpp
        tests/SongStateTests.cpp
        tests/SongTextTests.cpp
        tests/SongValuesChordsTests.cpp
        tests/SongValuesClipsTests.cpp
        tests/SongValuesCurvesTests.cpp
        tests/SongValuesDevicesTests.cpp
        tests/SongValuesDeviceStoreTests.cpp
        tests/SongValuesMidiLinksTests.cpp
        tests/SongValuesModulationTests.cpp
        tests/SongValuesSectionsTests.cpp
        tests/SongValuesSendsTests.cpp
        tests/SongValuesSongOwnTests.cpp
        tests/SongValuesTempoTests.cpp
        tests/SongValuesTrackLeavesTests.cpp
        tests/SongValuesTracksKeeperTests.cpp
        tests/SongValuesTracksTests.cpp
        tests/SongValuesTests.cpp
        tests/SoundGeneratorPanelTests.cpp
        tests/SoundGeneratorTests.cpp
        tests/SoundKeyTests.cpp
        tests/SoundPackTestHelpers.h
        tests/SoundPackTests.cpp
        tests/SpectralLoopTests.cpp
        tests/StartupSoundTests.cpp
        tests/StatusBarTests.cpp
        tests/StemMasteringTests.cpp
        tests/StereoTests.cpp
        tests/StretchTests.cpp
        tests/StringsGeneratorTests.cpp
        tests/SwapTests.cpp
        tests/SwitchPictures.cpp
        tests/SwitchPlacementTests.cpp
        tests/SynthEditorTests.cpp
        tests/SynthModelTests.cpp
        tests/SynthTests.cpp
        tests/TestAudioDevice.cpp
        tests/TestAudioDevice.h
        tests/TestCataloguePacks.h
        tests/TestCaptures.h
        tests/TestClips.h
        tests/TestDeviceValues.cpp
        tests/TestDeviceValues.h
        tests/TestDevices.h
        tests/TestEngine.h
        tests/TestInstruments.h
        tests/TestKeyboardLayouts.h
        tests/TestLabels.cpp
        tests/TestLabels.h
        tests/TestModels.cpp
        tests/TestModels.h
        tests/TestPacks.h
        tests/TestPlugin.cpp
        tests/TestPlugin.h
        tests/TestProgramTests.cpp
        tests/TakeRecoveryTests.cpp
        tests/TempoLaneTests.cpp
        tests/TempoMapValueTests.cpp
        tests/TempoTests.cpp
        tests/TestSong.cpp
        tests/TestSong.h
        tests/TestSongOwn.cpp
        tests/TestSongOwn.h
        tests/TestSongTrees.cpp
        tests/TestSongTrees.h
        tests/TestTracks.cpp
        tests/TestTracks.h
        tests/TextFieldReleaseTests.cpp
        tests/TextTests.cpp
        tests/ThemeFileTests.cpp
        tests/TimeTests.cpp
        tests/TimeSignatureFlagTests.cpp
        tests/TimeSignatureTests.cpp
        tests/TimelineEditorPartsTests.cpp
        tests/TimelineGestureTests.cpp
        tests/TimelineModelTests.cpp
        tests/TimelineRulerTests.cpp
        tests/TimelineTests.cpp
        tests/TimelineViewTests.cpp
        tests/TitleBarTests.cpp
        tests/ToggleTests.cpp
        tests/ToolRowTests.cpp
        tests/TopBarTests.cpp
        tests/TrackHoldingsTests.cpp
        tests/TrackNamesTests.cpp
        tests/TrackReadersTests.cpp
        tests/TrackTests.cpp
        tests/TrackWritersTests.cpp
        tests/TracksValueTests.cpp
        tests/TracksVersionsTests.cpp
        tests/TransportModelTests.cpp
        tests/TreeForm.cpp
        tests/TreeForm.h
        tests/TruePeakTests.cpp
        tests/TunerTests.cpp
        tests/UiTestHelpers.cpp
        tests/UiTestHelpers.h
        tests/UndoCheck.cpp
        tests/UndoCheck.h
        tests/UndoTests.cpp
        tests/UpdatesTests.cpp
        tests/UsageNumbersTests.cpp
        tests/UsageWatchTests.cpp
        tests/ValueAreaTests.cpp
        tests/ValueListTests.cpp
        tests/ValueTextTests.cpp
        tests/VersionStoreTests.cpp
        tests/VersionsBranchTests.cpp
        tests/VersionsChangesTests.cpp
        tests/VersionsFolderCopyTests.cpp
        tests/VersionsGoingBackTests.cpp
        tests/VersionsHearingTests.cpp
        tests/VersionsKeptWholeTests.cpp
        tests/VersionsMergeTests.cpp
        tests/VersionsMergeWaitingTests.cpp
        tests/VersionsOpenTests.cpp
        tests/VersionsRecoveryTests.cpp
        tests/VersionsSweepTests.cpp
        tests/VersionsTests.cpp
        tests/VersionsTiedTests.cpp
        tests/VersionsTwoComputersTests.cpp
        tests/VersionsViewModelTests.cpp
        tests/VocoderTests.cpp
        tests/VoicePoolTests.cpp
        tests/VoiceStealTests.cpp
        tests/Vst3PluginTests.cpp
        tests/Vst3StateTests.cpp
        tests/WarpTests.cpp
        tests/WelcomeTests.cpp
        tests/WholeFileTests.cpp
        tests/WindowFrameTests.cpp
        tests/WindowKeysTests.cpp
        tests/WrappedLabelTests.cpp
        tests/XmlReaderTests.cpp
        tests/host/SandboxTestHelpers.h
        tests/host/TestPlugins.cpp
        tests/host/TestPlugins.h
        tests/host/ThreadCpu.cpp
        tests/host/ThreadCpu.h)

    phazite_make_test_program(phazite_tests)
    phazite_use_design_tokens(phazite_tests)
    target_link_libraries(phazite_tests PRIVATE
        phazite_app phazite_ui phazite_services phazite_player phazite_model phazite_sandbox phazite_engine phazite_devices
        phazite_text phazite_juce)

    # The Amp's tests compare it with the library that plays its captures, on the library's own example models.
    target_link_libraries(phazite_tests PRIVATE phazite_nam)
    target_compile_definitions(phazite_tests PRIVATE PHAZITE_NAM_EXAMPLES="${_phazite_nam_dir}/example_models")

    phazite_precompile_juce(phazite_tests ${PHAZITE_UI_MODULES} juce_cryptography)

    # In linux-asan this program nears the 2 GB within which its code must reach its variables (CMakePresets.json): 22 MB were
    # left on 2027-01-01. Much of it is UBSan's record of each of its checks, which AddressSanitizer guards as it does any
    # global variable: 128 bytes for one of 32. So the tests' own files go without that guard, and Phazite's keep it. What is
    # no longer found is a read past the end of a test's own table or literal, whoever makes it.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_FLAGS MATCHES "-fsanitize=address")
        target_compile_options(phazite_tests PRIVATE "SHELL:--param asan-globals=0")
    endif()

    # Whoever builds phazite_tests has the small programs too, so that ctest runs none made before.
    add_dependencies(phazite_tests phazite_engine_tests phazite_song_tests)

    # Phazite's version, which tests/AppInfoTests.cpp compares with what the app says.
    target_compile_definitions(phazite_tests PRIVATE PHAZITE_VERSION_STRING="${PROJECT_VERSION}")

    # The tests' helper: the app's, with the tests' stand-ins for plug-ins (tests/host/TestPlugins.h), which the tests
    # start in its place.
    juce_add_gui_app(phazite_test_host
        PRODUCT_NAME "phazite_test_host"
        COMPANY_NAME "Phazite"
        BUNDLE_ID "io.github.august-byrne.phazite.testhost"
        NEEDS_CURL FALSE
        NEEDS_WEB_BROWSER FALSE)

    target_sources(phazite_test_host PRIVATE
        src/host/app/HostMain.cpp
        tests/host/TestFormats.cpp
        tests/host/TestPlugins.cpp
        tests/host/TestPlugins.h)
    target_compile_definitions(phazite_test_host PRIVATE JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:phazite_test_host,JUCE_VERSION>")
    target_link_libraries(phazite_test_host PRIVATE phazite_host phazite_text phazite_juce)
    phazite_link_whole(phazite_test_host phazite_host phazite_sandbox)
    phazite_add_sanitizer_runtime(phazite_test_host)

    add_dependencies(phazite_tests phazite_test_host)
    target_compile_definitions(phazite_tests PRIVATE PHAZITE_TEST_HOST="$<TARGET_FILE:phazite_test_host>")

    # The program that the tests crash, to read what Phazite would write of it (tests/CrashWriterTests.cpp). A function's
    # address is that of the function in it, as in a release: with incremental linking it would be that of a jump to it.
    juce_add_console_app(phazite_crash_test)
    target_sources(phazite_crash_test PRIVATE
        src/app/CrashWriter.cpp
        src/app/CrashWriter.h
        tests/CrashProgram.cpp)
    target_link_libraries(phazite_crash_test PRIVATE phazite_juce)
    phazite_add_sanitizer_runtime(phazite_crash_test)
    phazite_name_places(phazite_crash_test)

    if(MSVC)
        target_link_options(phazite_crash_test PRIVATE /INCREMENTAL:NO)
    endif()

    add_dependencies(phazite_tests phazite_crash_test)
    target_compile_definitions(phazite_tests PRIVATE PHAZITE_CRASH_TEST="$<TARGET_FILE:phazite_crash_test>")

    # The tests' real VST3s (tests/vst3/TestVst3s.h): a small effect and a small instrument, built by JUCE's own plug-in
    # client, which the tests scan, load and play in the tests' helper as a user's plug-in loads (tests/Vst3PluginTests.cpp),
    # so that JUCE's VST3 host is tested as the app uses it. They are the one exception to "only phazite_juce links JUCE's
    # modules": a VST3 is a library of its own that another process loads, with JUCE's plug-in client in it, and JUCE
    # compiles that client and every module under it (juce_audio_processors, the GUI modules it needs, juce_core...) with
    # the plug-in's own definitions (JucePlugin_*, JUCE_SHARED_CODE), so each plug-in compiles those modules once more for
    # itself: about twenty more units each, a minute or two more of a full build. They are test code: built only because
    # phazite_tests needs them (never by the Phazite or installer targets), left in their own folders under the build
    # (COPY_PLUGIN_AFTER_BUILD off), never next to the app or in the installer. Without the VST3 manifest step
    # (VST3_AUTO_MANIFEST off), which would build a helper of JUCE's at build time and load the plug-in into it (and can't
    # load a plug-in built with a sanitizer); hosts don't need the manifest. The effect without JUCE's MIDI controllers as
    # parameters (JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=0), as many VST3s are: JUCE's host hands such a plug-in no
    # controller. The instrument with them (JUCE's default for a plug-in that takes MIDI), as VST3 instruments that take the
    # pitch bend have: a VST3 has no MIDI controller events, and JUCE's host hands a bend, a controller or the channel's
    # pressure on only as a change of the parameter the plug-in maps it to (a program change goes as a legacy MIDI event).
    function(phazite_add_test_vst3 target midiControllers)
        juce_add_plugin(${target} ${ARGN}
            COMPANY_NAME "Phazite Tests"
            PLUGIN_MANUFACTURER_CODE Phzt
            FORMATS VST3
            VST3_AUTO_MANIFEST FALSE
            COPY_PLUGIN_AFTER_BUILD FALSE
            NEEDS_CURL FALSE
            NEEDS_WEB_BROWSER FALSE)
        target_compile_features(${target} PRIVATE cxx_std_20)
        target_compile_definitions(${target} PUBLIC
            JUCE_VST3_CAN_REPLACE_VST2=0
            JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=${midiControllers}
            JUCE_USE_CURL=0
            JUCE_WEB_BROWSER=0)
        target_link_libraries(${target} PRIVATE juce::juce_audio_processors juce::juce_recommended_warning_flags)

        if(NOT MSVC) # as for phazite_options: JUCE workaround B2 (docs/juce-workarounds.md)
            target_link_libraries(${target} PRIVATE juce::juce_recommended_config_flags)
        endif()

        add_dependencies(phazite_tests ${target}_VST3)
    endfunction()

    phazite_add_test_vst3(phazite_test_vst3_effect 0
        PRODUCT_NAME "PhaziteTestVst3Effect"
        PLUGIN_NAME "Test VST3 Effect"
        BUNDLE_ID "io.github.august-byrne.phazite.tests.vst3-effect"
        PLUGIN_CODE Tvfx
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT FALSE)
    target_sources(phazite_test_vst3_effect PRIVATE tests/vst3/TestVst3Effect.cpp tests/vst3/TestVst3s.h)

    phazite_add_test_vst3(phazite_test_vst3_synth 1
        PRODUCT_NAME "PhaziteTestVst3Synth"
        PLUGIN_NAME "Test VST3 Synth"
        BUNDLE_ID "io.github.august-byrne.phazite.tests.vst3-synth"
        PLUGIN_CODE Tvsy
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE)
    target_sources(phazite_test_vst3_synth PRIVATE tests/vst3/TestVst3Synth.cpp tests/vst3/TestVst3s.h)

    # Where each .vst3 is (a bundle: a folder on every system), which the tests scan.
    target_compile_definitions(phazite_tests PRIVATE
        PHAZITE_TEST_VST3_EFFECT="$<GENEX_EVAL:$<TARGET_PROPERTY:phazite_test_vst3_effect_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>"
        PHAZITE_TEST_VST3_SYNTH="$<GENEX_EVAL:$<TARGET_PROPERTY:phazite_test_vst3_synth_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")

    # The helper that ships, which the tests start as well (tests/ShippedProgramsTests.cpp): built with the tests. Phazite
    # itself (PhaziteStarts, below) isn't: a build of phazite_tests alone must not link Phazite.exe, which can't be
    # replaced while the app runs, so its smoke test needs a full build of the preset, as ctest does anyway.
    add_dependencies(phazite_tests PhaziteHost)
    target_compile_definitions(phazite_tests PRIVATE PHAZITE_HOST_PROGRAM="$<TARGET_FILE:PhaziteHost>")

    # The licences' folder as the build writes it for the app (cmake/PhaziteNotices.cmake), which the tests check against the
    # list of notices.
    target_compile_definitions(phazite_tests PRIVATE PHAZITE_NOTICES_DIR="${CMAKE_BINARY_DIR}/notices")

    # The CMake that builds Phazite, which the tests run the design tokens' generator (cmake/DesignTokens.cmake) and the
    # strings table's (cmake/Strings.cmake) with on files of their own (tests/DesignTokenGeneratorTests.cpp,
    # tests/StringsGeneratorTests.cpp).
    target_compile_definitions(phazite_tests PRIVATE PHAZITE_CMAKE_COMMAND="${CMAKE_COMMAND}")

    # The strings table's area of the tests' own (tests/strings/tests.json), which the tests of the table's support read
    # (tests/TextTests.cpp), made as every area is.
    set(_phazite_test_text_headers "")
    phazite_add_text_area(tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/strings/tests.json" _phazite_test_text_headers)
    add_custom_target(phazite_test_text_headers DEPENDS ${_phazite_test_text_headers})
    add_dependencies(phazite_tests phazite_test_text_headers)

    # A CTest test for each test file, which runs its program with that file's tests only, so that CTest can run them side by
    # side (the test presets run 4 at once; -j <n> changes that). Each test program has a temporary folder of its own
    # (tests/TestRunner.cpp). The test named in others runs the tests in every other file of the program, so that none is left
    # out. Their names are added to _phazite_test_names.
    function(phazite_add_file_tests program others)
        get_target_property(_sources ${program} SOURCES)
        list(FILTER _sources INCLUDE REGEX "Tests\\.cpp$")
        set(_patterns "")
        set(_names ${_phazite_test_names})

        foreach(_source IN LISTS _sources)
            get_filename_component(_name "${_source}" NAME_WE)
            # doctest matches the whole path the compiler was given, with either slash: *tests?MixerTests.cpp leaves out
            # tests/GoldenMixerTests.cpp.
            string(REPLACE "/" "?" _pattern "*${_source}")
            add_test(NAME ${_name} COMMAND ${program} "--source-file=${_pattern}" --duration=true)
            list(APPEND _patterns "${_pattern}")
            list(APPEND _names ${_name})
        endforeach()

        list(JOIN _patterns "," _patterns)
        add_test(NAME ${others} COMMAND ${program} "--source-file-exclude=${_patterns}" --duration=true)
        set(_phazite_test_names ${_names} ${others} PARENT_SCOPE)
    endfunction()

    set(_phazite_test_names "")
    phazite_add_file_tests(phazite_tests OtherTestFiles)
    phazite_add_file_tests(phazite_engine_tests OtherEngineTestFiles)
    phazite_add_file_tests(phazite_song_tests OtherSongTestFiles)

    # A test file that hangs fails after 10 minutes rather than holding CI until its job's limit (the slowest,
    # FactoryPresetTests, takes about 4 minutes in a local Debug build and longer in linux-asan: a file that nears the limit
    # is split, as SidechainPresetTests was); what it printed (each test's duration as it ends, --duration) names the last test
    # that ended, and the file's next one hung.
    set_tests_properties(${_phazite_test_names} PROPERTIES TIMEOUT 600)

    # The presets' tests render every preset (each instrument's leveling, the kits' balance, each preset playing): about 3
    # minutes in a local Debug build and three times that in linux-asan, where they ran past 10 minutes now and then. They
    # get twice as long; a hang still ends there.
    set_tests_properties(FactoryPresetTests PROPERTIES TIMEOUT 1200)

    # In linux-asan a file takes about three times a local Debug build's time, and CI's runners differ from run to run: on
    # 2026-12-08 one took 1.8 times as long over every file as the run before it, which ended GoldenRenderTests (5 minutes
    # there as a rule) at 10 and FactoryPresetTests (11 as a rule) at 20. Twice as long there; a hang still ends there. The
    # same in linux-tsan, where a runner took 1.5 times as long over every file on 2026-12-30, which ended GoldenMixerTests
    # (6.5 minutes there as a rule) at 10.
    if(CMAKE_CXX_FLAGS MATCHES "-fsanitize=(address|thread)")
        set_tests_properties(${_phazite_test_names} PROPERTIES TIMEOUT 1200)
        set_tests_properties(FactoryPresetTests PROPERTIES TIMEOUT 2400)
    endif()

    # With MSVC's AddressSanitizer (windows-asan, a Debug build) everything takes several times as long: its first run
    # (the nightly workflow, 2026-11-15) ended AppShellTests and FuzzTests at 10 minutes, with PaintTests done in 8, and
    # its second, beside the fuzzer's many rounds, ended AppShellTests and PaintTests at 30. An hour there; the tests' own
    # waits are longer there too (tests/TestBasics.h: hangTimeout).
    if(PHAZITE_ADDRESS_SANITIZER)
        set_tests_properties(${_phazite_test_names} FactoryPresetTests PROPERTIES TIMEOUT 3600)
    endif()

    # It asserts that each of the audio device's calls played its block within a block's length, by the wall clock while the
    # song plays in real time: a test file beside it, busy on every core, could keep its device's thread from a core that
    # long (known bug 139). It runs alone. The other files that play in real time wait for blocks played rather than time
    # (tests/RealTimePlayback.h: waitForBlocks()), and count what the audio thread does, not how long it takes.
    set_tests_properties(VersionsHearingTests PROPERTIES RUN_SERIAL TRUE)

    # Phazite itself, started as the user starts it, in its smoke test (src/app/Main.cpp: --smoke-test): its window shows,
    # painted, with a new project open, and it quits by itself, failing on a JUCE assertion in a Debug build. Where there is
    # no display (Linux without X11 or Wayland, as on CI) it exits with 77, which ctest reports as skipped.
    add_test(NAME PhaziteStarts COMMAND Phazite --smoke-test)
    set_tests_properties(PhaziteStarts PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77)

    # The gallery, the same way (src/gallery/GalleryMain.cpp: --smoke-test): every page in every theme painted once off
    # screen and the repository's theme files read without a mistake, failing on a JUCE assertion in a Debug build; 77 where
    # there is no display.
    add_test(NAME PhaziteGalleryStarts COMMAND PhaziteGallery --smoke-test)
    set_tests_properties(PhaziteGalleryStarts PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77)
endif()
