# Slew-rate limiter: caps how far the waveform may move between two samples,
# which rounds off the fastest edges (harshness, digital clicks) without
# touching slow material. Everything shared (formats, warning flags, the test
# harness) lives in cmake/WaivesPlugin.cmake.

set(SLEW_LIMITER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSlewLimiter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstslewlimiter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsl
    DESCRIPTION       "Slew-rate limiter / transient softener"
    CLAP_ID           "com.myaudiolab.myfirstslewlimiter"
    CLAP_FEATURES     audio-effect distortion mastering
    SOURCES           ${SLEW_LIMITER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSlewLimiterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SLEW_LIMITER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
