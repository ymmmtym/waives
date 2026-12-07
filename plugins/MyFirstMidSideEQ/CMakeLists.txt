# Mid/Side EQ: independent low/high shelves on the mid and side signals, plus
# an output trim. Everything shared (formats, warning flags, the test harness)
# lives in cmake/WaivesPlugin.cmake.

set(MIDSIDEEQ_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMidSideEQ
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmidsideeq"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfms
    DESCRIPTION       "Mid/Side EQ: independent shelves on the mid and side signals"
    CLAP_ID           "com.myaudiolab.myfirstmidsideeq"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${MIDSIDEEQ_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMidSideEQTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MIDSIDEEQ_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
