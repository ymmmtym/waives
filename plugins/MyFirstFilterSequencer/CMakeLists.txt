# Tempo-synced 16-step filter sequencer. Everything shared (formats, warning
# flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(FILTERSEQUENCER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstFilterSequencer
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstfilterseqencer"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mffq
    DESCRIPTION       "Tempo-synced 16-step filter sequencer"
    CLAP_ID           "com.myaudiolab.myfirstfilterseqencer"
    CLAP_FEATURES     audio-effect filter sequencer
    SOURCES           ${FILTERSEQUENCER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstFilterSequencerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${FILTERSEQUENCER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
