# Multi-tap delay: a rhythmic pattern of up to eight taps with per-tap decay,
# stereo spread and a filtered feedback path. Everything shared (formats,
# warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(MULTI_TAP_DELAY_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultiTapDelay
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultitapdelay"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfmt
    DESCRIPTION       "Rhythmic multi-tap delay with stereo spread"
    CLAP_ID           "com.myaudiolab.myfirstmultitapdelay"
    CLAP_FEATURES     audio-effect delay stereo
    SOURCES           ${MULTI_TAP_DELAY_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMultiTapDelayTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTI_TAP_DELAY_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
