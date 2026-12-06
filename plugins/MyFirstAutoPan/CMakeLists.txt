# Auto-pan: an LFO moves the stereo image left and right, free-running or
# locked to the host tempo. Everything shared (formats, warning flags, the test
# harness) lives in cmake/WaivesPlugin.cmake.

set(AUTO_PAN_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstAutoPan
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstautopan"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfap
    DESCRIPTION       "Tempo-synced stereo auto-panner"
    CLAP_ID           "com.myaudiolab.myfirstautopan"
    CLAP_FEATURES     audio-effect stereo modulation
    SOURCES           ${AUTO_PAN_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstAutoPanTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${AUTO_PAN_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
