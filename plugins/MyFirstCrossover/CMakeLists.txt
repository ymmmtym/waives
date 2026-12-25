# Three-band Linkwitz-Riley splitter with per-band gain and solo, so a band can
# be driven through a parallel chain or checked on its own.

set(CROSSOVER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstCrossover
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstcrossover"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfxo
    DESCRIPTION       "Three-band Linkwitz-Riley crossover with per-band gain and solo"
    CLAP_ID           "com.myaudiolab.myfirstcrossover"
    CLAP_FEATURES     audio-effect filter stereo utility
    SOURCES           ${CROSSOVER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstCrossoverTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CROSSOVER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
