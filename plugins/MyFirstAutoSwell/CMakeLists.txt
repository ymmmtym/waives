# Input-triggered auto volume swell (Slow Gear style): threshold, swell time,
# curve, mix and output trim. Everything shared (formats, warning flags, the
# test harness) lives in cmake/WaivesPlugin.cmake.

set(AUTOSWELL_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstAutoSwell
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstautoswell"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfas
    DESCRIPTION       "Input-triggered auto volume swell with curve and mix"
    CLAP_ID           "com.myaudiolab.myfirstautoswell"
    CLAP_FEATURES     audio-effect dynamics stereo
    SOURCES           ${AUTOSWELL_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstAutoSwellTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${AUTOSWELL_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
