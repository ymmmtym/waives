# Gain utility: input / output trim, polarity inversion and a bass-mono maker.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(GAIN_UTILITY_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstGainUtility
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstgainutility"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfgu
    DESCRIPTION       "Gain utility with polarity inversion and a bass-mono maker"
    CLAP_ID           "com.myaudiolab.myfirstgainutility"
    CLAP_FEATURES     audio-effect utility stereo
    SOURCES           ${GAIN_UTILITY_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstGainUtilityTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${GAIN_UTILITY_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
