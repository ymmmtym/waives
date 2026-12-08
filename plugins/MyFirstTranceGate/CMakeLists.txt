# Tempo-synced rhythmic gate: sixteen switchable steps, each held for one
# note division of the host's timeline.

set(TRANCEGATE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTranceGate
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttrancegate"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mftg
    DESCRIPTION       "Tempo-synced 16-step rhythmic gate"
    CLAP_ID           "com.myaudiolab.myfirsttrancegate"
    CLAP_FEATURES     audio-effect gate rhythmic
    SOURCES           ${TRANCEGATE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstTranceGateTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TRANCEGATE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
