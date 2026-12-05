# Mastering dither: word-length reduction, TPDF dither and error-feedback
# noise shaping. Everything shared (formats, warning flags, the test harness)
# lives in cmake/WaivesPlugin.cmake.

set(DITHER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDither
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdither"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfdt
    DESCRIPTION       "Bit-depth reduction with TPDF dither and noise shaping"
    CLAP_ID           "com.myaudiolab.myfirstdither"
    CLAP_FEATURES     audio-effect mastering utility
    SOURCES           ${DITHER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils)

waives_add_plugin_tests(MyFirstDitherTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DITHER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils)
