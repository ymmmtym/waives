# Bass mono maker: a Linkwitz-Riley split whose low band is replaced by its
# mono sum. Everything shared lives in cmake/WaivesPlugin.cmake.

set(MONO_MAKER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMonoMaker
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmonomaker"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfmm
    DESCRIPTION       "Bass mono maker with a Linkwitz-Riley split and band monitor"
    CLAP_ID           "com.myaudiolab.myfirstmonomaker"
    CLAP_FEATURES     audio-effect stereo utility
    SOURCES           ${MONO_MAKER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMonoMakerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MONO_MAKER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
