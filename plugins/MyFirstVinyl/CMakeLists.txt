# Vinyl record simulator: wow / flutter modulation, crackle, hiss, rumble and a
# tone high-cut. Everything shared (formats, warning flags, the test harness)
# lives in cmake/WaivesPlugin.cmake.

set(VINYL_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstVinyl
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstvinyl"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfvl
    DESCRIPTION       "Vinyl record simulator with wow, flutter, crackle, hiss and rumble"
    CLAP_ID           "com.myaudiolab.myfirstvinyl"
    CLAP_FEATURES     audio-effect distortion stereo
    SOURCES           ${VINYL_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstVinylTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${VINYL_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
