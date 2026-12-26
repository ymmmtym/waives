# Moog-style 4-pole ladder lowpass with nonlinear drive and resonance.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(LADDER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstLadderFilter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstladderfilter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mflt
    DESCRIPTION       "4-pole ladder lowpass with drive and self-oscillating resonance"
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
