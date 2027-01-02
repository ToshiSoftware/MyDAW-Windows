cmake_minimum_required(VERSION 3.22)

project(MyDAW VERSION 6.3 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The C/C++ runtime is linked statically, so MyDAW.exe runs on a PC without
# the Visual C++ Redistributable (the installer does not have to install it).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)   # extract archives with the current timestamp
endif()

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
# ASIO is on whenever the ASIO SDK (used under GPLv3, see THIRD_PARTY_NOTICES.md)
# is present in ThirdParty/ASIOSDK.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/ASIOSDK/common/asio.h")
    set(_mydaw_asio_default ON)
else()
    set(_mydaw_asio_default OFF)
endif()
option(MYDAW_ENABLE_ASIO
       "Build with ASIO support (needs the Steinberg ASIO SDK in ThirdParty/ASIOSDK)"
       ${_mydaw_asio_default})

# Must bundle VST3 SDK 3.8 or later (MIT licensed); checked below.
set(MYDAW_JUCE_VERSION "8.0.11" CACHE STRING
    "JUCE release to download when ThirdParty/JUCE is not present")

# ---------------------------------------------------------------------------
# JUCE: a local checkout in ThirdParty/JUCE wins; otherwise download a release
# archive (no git needed).
# ---------------------------------------------------------------------------
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/JUCE/CMakeLists.txt")
    set(MYDAW_JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/JUCE")
    add_subdirectory(ThirdParty/JUCE EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        URL "https://github.com/juce-framework/JUCE/archive/refs/tags/${MYDAW_JUCE_VERSION}.tar.gz")
    FetchContent_MakeAvailable(JUCE)
    set(MYDAW_JUCE_DIR "${juce_SOURCE_DIR}")
endif()

# License check: the VST3 SDK bundled with JUCE must be 3.8 or later (MIT).
# Older SDKs were GPLv3 / Steinberg proprietary, which THIRD_PARTY_NOTICES.md
# does not cover.
file(GLOB_RECURSE _mydaw_vsttypes "${MYDAW_JUCE_DIR}/modules/vsttypes.h")
list(FILTER _mydaw_vsttypes INCLUDE REGEX "/VST3_SDK/pluginterfaces/vst/vsttypes\\.h$")
if(NOT _mydaw_vsttypes)
    message(FATAL_ERROR "VST3 SDK not found in JUCE (${MYDAW_JUCE_DIR}); cannot check its license")
endif()
list(GET _mydaw_vsttypes 0 _mydaw_vsttypes)
file(STRINGS "${_mydaw_vsttypes}" _mydaw_vst_major REGEX "#define[ \t]+kVstVersionMajor[ \t]+[0-9]+")
file(STRINGS "${_mydaw_vsttypes}" _mydaw_vst_minor REGEX "#define[ \t]+kVstVersionMinor[ \t]+[0-9]+")
string(REGEX MATCH "[0-9]+$" _mydaw_vst_major "${_mydaw_vst_major}")
string(REGEX MATCH "[0-9]+$" _mydaw_vst_minor "${_mydaw_vst_minor}")
if("${_mydaw_vst_major}.${_mydaw_vst_minor}" VERSION_LESS "3.8")
    message(FATAL_ERROR
        "JUCE ${MYDAW_JUCE_VERSION} bundles VST3 SDK ${_mydaw_vst_major}.${_mydaw_vst_minor}; "
        "3.8 or later (MIT) is required. Set MYDAW_JUCE_VERSION to a newer JUCE release.")
endif()
message(STATUS "JUCE: ${MYDAW_JUCE_DIR} (VST3 SDK ${_mydaw_vst_major}.${_mydaw_vst_minor})")

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
# juceaide (which makes icon.ico) cannot read paths with non-ASCII characters,
# such as a Google Drive folder named マイドライブ: give it a copy in the build tree.
configure_file(Resources/AppIcon.png "${CMAKE_CURRENT_BINARY_DIR}/AppIcon.png" COPYONLY)

juce_add_gui_app(MyDAW
    PRODUCT_NAME "MyDAW"
    COMPANY_NAME "ToshiSoftware"
    VERSION ${PROJECT_VERSION}
    ICON_BIG "${CMAKE_CURRENT_BINARY_DIR}/AppIcon.png"
)

# Files embedded in the exe (looked up by file name, Source/Models/Resources.h).
# LICENSE and THIRD_PARTY_NOTICES.md are shown in About MyDAW.
set(MYDAW_BINARY_DATA
    Resources/ja.lproj/Localizable.strings
    Resources/ja.lproj/Windows.strings
    Resources/AppIcon.png
    LICENSE
    THIRD_PARTY_NOTICES.md
)
set(_mydaw_asio_logo "ThirdParty/ASIOSDK/Steinberg ASIO Logo Artwork/ASIO-compatible-logo-Steinberg-TM-BW.png")
if(MYDAW_ENABLE_ASIO AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_mydaw_asio_logo}")
    list(APPEND MYDAW_BINARY_DATA "${_mydaw_asio_logo}")
endif()
juce_add_binary_data(MyDAWData SOURCES ${MYDAW_BINARY_DATA})

# The project model (no GUI): shared by the app and the tests.
set(MYDAW_MODEL_SOURCES
    Source/Models/Json.cpp
    Source/Models/Json.h
    Source/Models/SafeFile.cpp
    Source/Models/SafeFile.h
    Source/Models/AutosaveFiles.cpp
    Source/Models/AutosaveFiles.h
    Source/Models/SessionRecord.cpp
    Source/Models/SessionRecord.h
    Source/Platform/UnicodeText.cpp
    Source/Platform/UnicodeText.h
    Source/Models/ProjectDocument.cpp
    Source/Models/ProjectDocument.h
    Source/Models/ClipLayering.cpp
    Source/Models/ClipLayering.h
    Source/Models/ClipEditing.cpp
    Source/Models/ClipEditing.h
    Source/Models/AutomaticFades.cpp
    Source/Models/AutomaticFades.h
    Source/Models/ClipPitchEditing.cpp
    Source/Models/ClipPitchEditing.h
    Source/Models/SilenceStripping.cpp
    Source/Models/SilenceStripping.h
    Source/Models/Takes.cpp
    Source/Models/Takes.h
    Source/Models/FolderGroup.cpp
    Source/Models/FolderGroup.h
    Source/Models/RecordingFileName.cpp
    Source/Models/RecordingFileName.h
    Source/Models/Audibility.cpp
    Source/Models/Audibility.h
    Source/Models/KWeighting.h
    Source/Models/MixerScale.cpp
    Source/Models/MixerScale.h
    Source/Models/VolumeAutomation.cpp
    Source/Models/VolumeAutomation.h
    Source/Models/Vst3Preset.cpp
    Source/Models/Vst3Preset.h
    Source/Models/BinaryPlist.cpp
    Source/Models/BinaryPlist.h
    Source/Models/MIDITiming.h
    Source/Models/TempoMap.cpp
    Source/Models/TempoMap.h
    Source/Models/ClipTempo.cpp
    Source/Models/ClipTempo.h
    Source/Models/ClipARAEdit.cpp
    Source/Models/ClipARAEdit.h
    Source/Models/MIDIPlaybackPlan.cpp
    Source/Models/MIDIPlaybackPlan.h
    Source/Models/MIDIRecording.cpp
    Source/Models/MIDIRecording.h
    Source/Models/StandardMIDIFile.cpp
    Source/Models/StandardMIDIFile.h
    Source/Models/NoteEditing.cpp
    Source/Models/NoteEditing.h
    Source/Models/SustainConversion.cpp
    Source/Models/SustainConversion.h
    Source/Models/DrumMap.cpp
    Source/Models/DrumMap.h
    Source/Models/ExportEncoder.cpp
    Source/Models/ExportEncoder.h
    Source/Models/RecordingOptimizer.cpp
    Source/Models/RecordingOptimizer.h
    Source/Models/ChordTrack.cpp
    Source/Models/ChordTrack.h
    Source/Models/ChordTones.cpp
    Source/Models/ChordTones.h
)

# The built-in effects' DSP (juce_core only): shared by the app and the tests.
set(MYDAW_DSP_SOURCES
    Source/BuiltIn/MyFX.cpp
    Source/BuiltIn/MyFX.h
    Source/BuiltIn/MyAmbient.cpp
    Source/BuiltIn/MyAmbient.h
    Source/BuiltIn/MyChannelStrip.cpp
    Source/BuiltIn/MyChannelStrip.h
    Source/BuiltIn/MyChorusPan.cpp
    Source/BuiltIn/MyChorusPan.h
    Source/BuiltIn/MyDeEsser.cpp
    Source/BuiltIn/MyDeEsser.h
    Source/BuiltIn/MyDelay.cpp
    Source/BuiltIn/MyDelay.h
    Source/BuiltIn/MyExpander.cpp
    Source/BuiltIn/MyExpander.h
    Source/BuiltIn/MyMaximizer.cpp
    Source/BuiltIn/MyMaximizer.h
    Source/BuiltIn/MyOverDrive.cpp
    Source/BuiltIn/MyOverDrive.h
    Source/BuiltIn/MyReverb.cpp
    Source/BuiltIn/MyReverb.h
    Source/BuiltIn/MyTuner.cpp
    Source/BuiltIn/MyTuner.h
)

target_sources(MyDAW PRIVATE
    ${MYDAW_MODEL_SOURCES}
    ${MYDAW_DSP_SOURCES}
    Source/AppInfo.h
    Source/BuiltIn/BuiltInCatalog.cpp
    Source/BuiltIn/BuiltInCatalog.h
    Source/BuiltIn/BuiltInProcessor.cpp
    Source/BuiltIn/BuiltInProcessor.h
    Source/BuiltIn/Editor/AmbientEditor.cpp
    Source/BuiltIn/Editor/BasicEditors.cpp
    Source/BuiltIn/Editor/ChannelStripEditor.cpp
    Source/BuiltIn/Editor/DeEsserEditor.cpp
    Source/BuiltIn/Editor/Editors.h
    Source/BuiltIn/Editor/MaximizerEditor.cpp
    Source/BuiltIn/Editor/MyFXEditor.cpp
    Source/BuiltIn/Editor/MyFXEditor.h
    Source/BuiltIn/Editor/ExpanderEditor.cpp
    Source/BuiltIn/Editor/OverDriveEditor.cpp
    Source/BuiltIn/Editor/Pictures.cpp
    Source/BuiltIn/Editor/Pictures.h
    Source/Chat/ChatCenter.cpp
    Source/Chat/ChatCenter.h
    Source/Chat/ChatHistory.cpp
    Source/Chat/ChatHistory.h
    Source/Chat/ChatItem.h
    Source/Chat/ChatPanel.cpp
    Source/Chat/ChatPanel.h
    Source/Chat/ClaudeLocator.cpp
    Source/Chat/ClaudeLocator.h
    Source/Chat/ClaudeProcess.cpp
    Source/Chat/ClaudeProcess.h
    Source/Control/AnalyzeViewCommands.cpp
    Source/Control/AudioAnalysis.cpp
    Source/Control/AudioAnalysis.h
    Source/Control/AutomationCommands.cpp
    Source/Control/ChordCommands.cpp
    Source/Control/ClipCommands.cpp
    Source/Control/CommandHelpers.h
    Source/Control/CommandRegistry.cpp
    Source/Control/CommandRegistry.h
    Source/Control/ControlCenter.cpp
    Source/Control/ControlCenter.h
    Source/Control/ControlProtocol.cpp
    Source/Control/ControlProtocol.h
    Source/Control/ControlReferences.cpp
    Source/Control/ControlReferences.h
    Source/Control/ControlServer.cpp
    Source/Control/ControlServer.h
    Source/Control/ExportCommands.cpp
    Source/Control/MIDICommands.cpp
    Source/Control/PluginCommands.cpp
    Source/Control/TakeCommands.cpp
    Source/Control/TrackCommands.cpp
    Source/Control/TransportCommands.cpp
    Source/Main.cpp
    Source/MainWindow.cpp
    Source/MainWindow.h
    Source/Audio/AudioDeviceService.cpp
    Source/Audio/AudioDeviceService.h
    Source/Audio/AudioEngine.cpp
    Source/Audio/AudioEngine.h
    Source/Audio/AudioLoadMonitor.cpp
    Source/Audio/AudioLoadMonitor.h
    Source/Audio/ChannelMeterAnalyzer.cpp
    Source/Audio/ChannelMeterAnalyzer.h
    Source/Audio/ChannelMeterCapture.h
    Source/Audio/InstrumentHost.cpp
    Source/Audio/InstrumentHost.h
    Source/Audio/MIDIInputService.cpp
    Source/Audio/MIDIInputService.h
    Source/Audio/MIDIMonitorFeed.cpp
    Source/Audio/MIDIMonitorFeed.h
    Source/Audio/PluginCatalog.cpp
    Source/Audio/PluginCatalog.h
    Source/Audio/PluginHost.cpp
    Source/Audio/PluginGuard.h
    Source/Audio/PluginHost.h
    Source/Audio/RealtimeSwap.h
    Source/Audio/SoundLoading.h
    Source/Audio/ARAClipEditor.cpp
    Source/Audio/ARAClipEditor.h
    Source/Audio/ARAClipHost.cpp
    Source/Audio/ARAClipHost.h
    Source/Audio/ARAHost.cpp
    Source/Audio/ARAHost.h
    Source/Audio/ARATempoBridge.cpp
    Source/Audio/ARATempoBridge.h
    Source/Audio/ARAWatchdog.cpp
    Source/Audio/ARAWatchdog.h
    Source/Audio/BasePitch.cpp
    Source/Audio/BasePitch.h
    Source/Audio/ClipStretching.cpp
    Source/Audio/ClipStretching.h
    Source/Audio/TimeStretch.cpp
    Source/Audio/TimeStretch.h
    Source/Audio/TrackRenderer.cpp
    Source/Audio/TrackRenderer.h
    Source/Models/AppSettings.cpp
    Source/Models/AppSettings.h
    Source/Models/AutosaveController.cpp
    Source/Models/AutosaveController.h
    Source/Models/Localization.cpp
    Source/Models/Localization.h
    Source/Models/ProjectState.cpp
    Source/Models/ProjectState.h
    Source/Models/ProjectStateARA.cpp
    Source/Models/ProjectStateChordTrack.cpp
    Source/Models/ProjectStateControl.cpp
    Source/Models/ProjectStateEditing.cpp
    Source/Models/ProjectStateExport.cpp
    Source/Models/ProjectStateFiles.cpp
    Source/Models/ProjectStateFolderGroup.cpp
    Source/Models/ProjectStatePitch.cpp
    Source/Models/ProjectStateSilence.cpp
    Source/Models/ProjectStateMIDI.cpp
    Source/Models/ProjectStateMixer.cpp
    Source/Models/ProjectStatePlugins.cpp
    Source/Models/ProjectStateRecovery.cpp
    Source/Models/ProjectStateRouting.cpp
    Source/Models/ProjectStateRows.cpp
    Source/Models/SnapIndicator.cpp
    Source/Models/SnapIndicator.h
    Source/Platform/PluginWindowActivity.cpp
    Source/Platform/PluginWindowActivity.h
    Source/Models/ProjectStateFollowTempo.cpp
    Source/Models/ProjectStateTakes.cpp
    Source/Models/ProjectStateTempoMap.cpp
    Source/Models/PianoRollController.cpp
    Source/Models/PianoRollController.h
    Source/Models/RecentProjects.cpp
    Source/Models/RecentProjects.h
    Source/Models/Resources.cpp
    Source/Models/Resources.h
    Source/Models/UpdateChecker.cpp
    Source/Models/UpdateChecker.h
    Source/Platform/ProcessUtils.cpp
    Source/Platform/ProcessUtils.h
    Source/Views/AboutDialog.cpp
    Source/Views/AboutDialog.h
    Source/Views/ArrangerView.cpp
    Source/Views/ArrangerView.h
    Source/Views/AudioLoadIndicator.cpp
    Source/Views/AudioLoadIndicator.h
    Source/Views/ChannelMeterWindow.cpp
    Source/Views/ChannelMeterWindow.h
    Source/Views/ChordLane.cpp
    Source/Views/ChordLane.h
    Source/Views/TempoLane.cpp
    Source/Views/TempoLane.h
    Source/Views/MIDIInputIndicator.h
    Source/Views/MIDIMonitorWindow.cpp
    Source/Views/MIDIMonitorWindow.h
    Source/Views/MyDAWLookAndFeel.cpp
    Source/Views/MyDAWLookAndFeel.h
    Source/Views/LaneSetupDialog.cpp
    Source/Views/LaneSetupDialog.h
    Source/Views/ColourPalette.cpp
    Source/Views/ColourPalette.h
    Source/Views/FadeSettingsDialog.cpp
    Source/Views/FadeSettingsDialog.h
    Source/Views/FolderHeader.cpp
    Source/Views/FolderHeader.h
    Source/Views/ExportGuard.cpp
    Source/Views/ExportGuard.h
    Source/Views/MainDAWView.cpp
    Source/Views/MainDAWView.h
    Source/Views/MasterExportDialog.cpp
    Source/Views/MasterExportDialog.h
    Source/Views/MixerControls.cpp
    Source/Views/MixerControls.h
    Source/Views/MixerView.cpp
    Source/Views/MixerView.h
    Source/Views/PianoRollView.cpp
    Source/Views/PianoRollView.h
    Source/Views/PluginWindow.cpp
    Source/Views/PluginWindow.h
    Source/Views/ProjectSelectionView.cpp
    Source/Views/ProjectSelectionView.h
    Source/Views/SettingsDialog.cpp
    Source/Views/SettingsDialog.h
    Source/Views/ClipPitchWindow.cpp
    Source/Views/ClipPitchWindow.h
    Source/Views/SilenceStripWindow.cpp
    Source/Views/SilenceStripWindow.h
    Source/Views/StartupSplash.cpp
    Source/Views/StartupSplash.h
    Source/Views/Theme.h
    Source/Views/TakeHeader.cpp
    Source/Views/TakeHeader.h
    Source/Views/TrackHeader.cpp
    Source/Views/TrackHeader.h
    Source/Views/TransportBar.cpp
    Source/Views/TransportBar.h
    Source/Views/TunerWindow.cpp
    Source/Views/TunerWindow.h
    Source/Views/UpdateNotice.cpp
    Source/Views/UpdateNotice.h
    Source/Views/VolumeAutomationLane.cpp
    Source/Views/VolumeAutomationLane.h
    Source/Views/WaveformCache.cpp
    Source/Views/WaveformCache.h
    Source/Models/WaveformSampleWindows.h
)

# The version shown in the GUI with the build time (AppInfo::version), written
# on every build, as the Mac version's scripts/build.sh does.
set(_mydaw_build_stamp "${CMAKE_CURRENT_BINARY_DIR}/generated/BuildStamp.cpp")
set(_mydaw_build_stamp_command "${CMAKE_COMMAND}" -DVERSION=${PROJECT_VERSION}
    "-DOUTPUT=${_mydaw_build_stamp}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteBuildStamp.cmake")
execute_process(COMMAND ${_mydaw_build_stamp_command})
add_custom_target(MyDAWBuildStamp
    COMMAND ${_mydaw_build_stamp_command}
    BYPRODUCTS "${_mydaw_build_stamp}"
    COMMENT "Writing the build time")
add_dependencies(MyDAW MyDAWBuildStamp)
target_sources(MyDAW PRIVATE "${_mydaw_build_stamp}")
target_include_directories(MyDAW PRIVATE Source)
# Signalsmith Stretch (MIT, headers only), included in the repository.
target_include_directories(MyDAW SYSTEM PRIVATE ThirdParty/signalsmith)

target_compile_definitions(MyDAW PRIVATE
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:MyDAW,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:MyDAW,JUCE_VERSION>"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    # Audio I/O: WASAPI always, ASIO when the SDK is available
    JUCE_WASAPI=1
    JUCE_DIRECTSOUND=0
    $<$<BOOL:${MYDAW_ENABLE_ASIO}>:JUCE_ASIO=1>
    # Plug-in hosting: VST3 only (Audio Units do not exist on Windows)
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=0
    JUCE_PLUGINHOST_LADSPA=0
)

# The relay between AI clients and MyDAW (Tools/mydaw-mcp; external control):
# a console program next to MyDAW.exe, juce_core only.
juce_add_console_app(MyDAWRelay PRODUCT_NAME "mydaw-mcp" VERSION ${PROJECT_VERSION})
target_sources(MyDAWRelay PRIVATE Tools/mydaw-mcp/Main.cpp)
# PRODUCT_NAME does not name a console app's file: set it here.
set_target_properties(MyDAWRelay PROPERTIES OUTPUT_NAME "mydaw-mcp")
target_compile_definitions(MyDAWRelay PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
if(MSVC)
    target_compile_options(MyDAWRelay PRIVATE /utf-8)
endif()
target_link_libraries(MyDAWRelay PRIVATE juce::juce_core
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_dependencies(MyDAW MyDAWRelay)
add_custom_command(TARGET MyDAW POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:MyDAWRelay>" "$<TARGET_FILE_DIR:MyDAW>"
    COMMENT "Copying mydaw-mcp.exe next to MyDAW.exe")

if(MYDAW_ENABLE_ASIO)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/ASIOSDK/common/asio.h")
        message(FATAL_ERROR "MYDAW_ENABLE_ASIO=ON but ThirdParty/ASIOSDK/common/asio.h was not found")
    endif()
    target_include_directories(MyDAW PRIVATE ThirdParty/ASIOSDK/common)
endif()

# The VST3 SDK's interface headers (MIT) bundled with JUCE: the plug-in
# scanner reads a module's factory with them (Source/Audio/PluginCatalog.cpp).
get_filename_component(_mydaw_vst3_sdk "${_mydaw_vsttypes}" DIRECTORY)        # pluginterfaces/vst
get_filename_component(_mydaw_vst3_sdk "${_mydaw_vst3_sdk}/../.." ABSOLUTE)   # VST3_SDK
set_source_files_properties(Source/Audio/PluginCatalog.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${_mydaw_vst3_sdk}")
# ARA plug-ins such as Melodyne are reached through the same headers and the
# ARA SDK's (Apache 2.0, included in the repository).
set_source_files_properties(Source/Audio/ARAHost.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${_mydaw_vst3_sdk};${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/ara")

if(MSVC)
    # Source files are UTF-8 (Japanese comments and strings)
    target_compile_options(MyDAW PRIVATE /utf-8)
endif()

target_link_libraries(MyDAW
    PRIVATE
        MyDAWData
        iphlpapi
        juce::juce_audio_utils
        juce::juce_cryptography
        juce::juce_data_structures
        juce::juce_audio_processors
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_dsp
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# ---------------------------------------------------------------------------
# Tests: .mydaw compatibility (scripts/build.ps1 -Test runs them)
# ---------------------------------------------------------------------------
juce_add_console_app(MyDAWTests PRODUCT_NAME "MyDAWTests")
target_sources(MyDAWTests PRIVATE ${MYDAW_MODEL_SOURCES} ${MYDAW_DSP_SOURCES}
    tests/ProjectDocumentRoundTrip.cpp tests/MixingTests.cpp tests/PluginTests.cpp tests/BuiltInTests.cpp tests/MIDITests.cpp tests/ExportTests.cpp tests/LayeringTests.cpp tests/AutomaticFadeTests.cpp tests/SilenceTests.cpp tests/TakeTests.cpp tests/FolderGroupTests.cpp tests/RecoveryTests.cpp Source/Platform/ProcessUtils.cpp
    tests/ChannelMeterTests.cpp Source/Audio/ChannelMeterAnalyzer.cpp
    tests/TempoMapTests.cpp Source/Audio/TimeStretch.cpp
    tests/ClipPitchTests.cpp Source/Audio/BasePitch.cpp
    tests/ARATests.cpp)
target_include_directories(MyDAWTests SYSTEM PRIVATE ThirdParty/signalsmith)
target_compile_definitions(MyDAWTests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    MYDAW_TEST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
if(MSVC)
    target_compile_options(MyDAWTests PRIVATE /utf-8)
endif()
target_link_libraries(MyDAWTests
    PRIVATE
        iphlpapi
        juce::juce_core
        juce::juce_cryptography
        juce::juce_audio_formats
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
# JUCE makes the version resource of an .exe only once: one with another
# version is removed here, so that the next build makes it anew.
foreach(_mydaw_target MyDAW MyDAWRelay MyDAWTests)
    if(TARGET ${_mydaw_target})
        get_target_property(_mydaw_rc ${_mydaw_target} JUCE_GENERATED_SOURCES_DIRECTORY)
        set(_mydaw_rc "${_mydaw_rc}/${_mydaw_target}_resources.rc")
        if(EXISTS "${_mydaw_rc}")
            get_target_property(_mydaw_rc_version ${_mydaw_target} JUCE_VERSION)
            file(READ "${_mydaw_rc}" _mydaw_rc_text)
            string(FIND "${_mydaw_rc_text}" "\"FileVersion\",  \"${_mydaw_rc_version}\\0\"" _mydaw_rc_found)
            if(_mydaw_rc_found EQUAL -1)
                file(REMOVE "${_mydaw_rc}")
            endif()
        endif()
    endif()
endforeach()
