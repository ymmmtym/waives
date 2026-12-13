# Stereo oscilloscope: audio passes through untouched while a lock-free ring
# buffer feeds the waveform display. Everything shared (formats, warning flags,
# the test harness) lives in cmake/WaivesPlugin.cmake.

set(OSCILLOSCOPE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstOscilloscope
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstoscilloscope"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfos
    DESCRIPTION       "Stereo oscilloscope with a rising-edge trigger"
    CLAP_ID           "com.myaudiolab.myfirstoscilloscope"
    CLAP_FEATURES     audio-effect analyser stereo
    SOURCES           ${OSCILLOSCOPE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstOscilloscopeTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${OSCILLOSCOPE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
