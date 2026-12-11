# Reverse delay: each period plays the previous period's input backwards.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(REVERSEDELAY_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstReverseDelay
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstreversedelay"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfrd
    DESCRIPTION       "Reverse delay with damping and feedback"
    CLAP_ID           "com.myaudiolab.myfirstreversedelay"
    CLAP_FEATURES     audio-effect delay stereo
    SOURCES           ${REVERSEDELAY_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstReverseDelayTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${REVERSEDELAY_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
