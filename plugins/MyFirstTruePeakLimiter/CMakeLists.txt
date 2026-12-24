# 4x oversampled true-peak limiter: ceiling, lookahead, release and mix.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(LIMITER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTruePeakLimiter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttruepeaklimiter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mftl
    DESCRIPTION       "4x oversampled true-peak limiter with ceiling, lookahead, release and mix"
    CLAP_ID           "com.myaudiolab.myfirsttruepeaklimiter"
    CLAP_FEATURES     audio-effect limiter mastering stereo
    SOURCES           ${LIMITER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstTruePeakLimiterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${LIMITER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
