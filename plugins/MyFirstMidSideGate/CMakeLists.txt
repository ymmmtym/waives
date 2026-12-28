# Independent gates on the mid and side signals: the side gate removes wide
# noise and reverb tails without touching the centre, and the mid gate does the
# opposite. Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(MIDSIDEGATE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMidSideGate
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmidsidegate"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mmsg
    DESCRIPTION       "Mid/side gate with independent thresholds"
    CLAP_ID           "com.myaudiolab.myfirstmidsidegate"
    CLAP_FEATURES     audio-effect gate stereo
    SOURCES           ${MIDSIDEGATE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMidSideGateTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MIDSIDEGATE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
