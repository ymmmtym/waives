# Single-band dynamic EQ: a bell whose gain follows the level inside its own
# band, so only the loud parts of that band are pulled down.

set(DYNAMIC_EQ_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDynamicEQ
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdynamiceq"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfde
    DESCRIPTION       "Level-dependent bell EQ for taming resonances and harshness"
    CLAP_ID           "com.myaudiolab.myfirstdynamiceq"
    CLAP_FEATURES     audio-effect eq compressor stereo
    SOURCES           ${DYNAMIC_EQ_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDynamicEQTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DYNAMIC_EQ_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
