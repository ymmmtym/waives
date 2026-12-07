# Click and pop repair: a look-ahead detector that replaces a damaged region
# with a ramp between the samples either side. Everything shared lives in
# cmake/WaivesPlugin.cmake.

set(DECLICKER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDeclicker
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdeclicker"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfdc
    DESCRIPTION       "Look-ahead click and pop repair for restoration"
    CLAP_ID           "com.myaudiolab.myfirstdeclicker"
    CLAP_FEATURES     audio-effect stereo utility
    SOURCES           ${DECLICKER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDeclickerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DECLICKER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
