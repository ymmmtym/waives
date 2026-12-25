# Ladder filter: a Moog-style 24 dB/oct (or 12 dB/oct) transistor-ladder
# low-pass with resonance that reaches self-oscillation and a drive stage.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(LADDER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstLadderFilter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstladderfilter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mflf
    DESCRIPTION       "Ladder filter: Moog-style low-pass with resonance and drive"
    CLAP_ID           "com.myaudiolab.myfirstladderfilter"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${LADDER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstLadderFilterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${LADDER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
