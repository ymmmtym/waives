# Transient shaper: shapes the attack and the body of a signal with two
# envelope followers. Everything shared (formats, warning flags, the test
# harness) lives in cmake/WaivesPlugin.cmake.

set(TRANSIENT_SHAPER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTransientShaper
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttransientshaper"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfts
    DESCRIPTION       "Transient shaper with attack and sustain control"
    CLAP_ID           "com.myaudiolab.myfirsttransientshaper"
    CLAP_FEATURES     audio-effect transient-shaper stereo
    SOURCES           ${TRANSIENT_SHAPER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstTransientShaperTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TRANSIENT_SHAPER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
