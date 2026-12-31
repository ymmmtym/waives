# Bass enhancer: the band below FOCUS is driven into tanh and the resulting
# harmonics are high-passed back into the mix, so the bass keeps its pitch but
# gains the overtones small speakers can reproduce.

set(BASS_ENHANCER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstBassEnhancer
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstbassenhancer"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfbe
    DESCRIPTION       "Bass enhancer that adds in-band harmonics without shifting pitch"
    CLAP_ID           "com.myaudiolab.myfirstbassenhancer"
    CLAP_FEATURES     audio-effect enhancer bass stereo
    SOURCES           ${BASS_ENHANCER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstBassEnhancerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${BASS_ENHANCER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
