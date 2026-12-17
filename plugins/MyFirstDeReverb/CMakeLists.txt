# De-reverb: shortens ambience tails with a transient-aware downward gate.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(DE_REVERB_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDeReverb
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdereverb"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mdrb
    DESCRIPTION       "De-reverb that shortens ambience tails while keeping the direct sound"
    CLAP_ID           "com.myaudiolab.myfirstdereverb"
    CLAP_FEATURES     audio-effect gate
    SOURCES           ${DE_REVERB_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDeReverbTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DE_REVERB_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
