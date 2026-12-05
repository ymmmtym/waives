# Lookahead brickwall limiter: ceiling, lookahead, release and mix.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(LIMITER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstLimiter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstlimiter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mflm
    DESCRIPTION       "Lookahead brickwall limiter with ceiling, release and mix"
    CLAP_ID           "com.myaudiolab.myfirstlimiter"
    CLAP_FEATURES     audio-effect limiter stereo
    SOURCES           ${LIMITER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstLimiterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${LIMITER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
