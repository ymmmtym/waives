# Automatic double tracking: two short, slowly drifting delay taps (left and
# right offset) that turn one take into a wide double.

set(DOUBLER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDoubler
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdoubler"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mdbl
    DESCRIPTION       "Automatic double tracking with drift, tone and stereo spread"
    CLAP_ID           "com.myaudiolab.myfirstdoubler"
    CLAP_FEATURES     audio-effect modulation stereo
    SOURCES           ${DOUBLER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDoublerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DOUBLER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
