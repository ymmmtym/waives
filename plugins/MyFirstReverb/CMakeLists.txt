# Feedback-delay-network reverb: pre-delay, RT60 decay, damping, size, width
# and mix. Everything shared lives in cmake/WaivesPlugin.cmake.

set(REVERB_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstReverb
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstreverb"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfrv
    DESCRIPTION       "Algorithmic feedback-delay-network reverb"
    CLAP_ID           "com.myaudiolab.myfirstreverb"
    CLAP_FEATURES     audio-effect reverb stereo
    SOURCES           ${REVERB_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstReverbTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${REVERB_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
