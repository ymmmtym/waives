# Three-band lookahead limiter: a subtractive split into low / mid / high,
# one linked gain per band, and a final brickwall that catches the sum.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(MULTIBAND_LIMITER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandLimiter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibandlimiter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfml
    DESCRIPTION       "Three-band lookahead limiter with subtractive crossovers"
    CLAP_ID           "com.myaudiolab.myfirstmultibandlimiter"
    CLAP_FEATURES     audio-effect limiter mastering
    SOURCES           ${MULTIBAND_LIMITER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMultibandLimiterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTIBAND_LIMITER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
