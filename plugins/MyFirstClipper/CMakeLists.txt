# Soft-knee clipper: threshold, knee, output trim and mix. Everything shared
# (formats, warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(CLIPPER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstClipper
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstclipper"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfcp
    DESCRIPTION       "Soft-knee clipper with threshold, knee, output trim and mix"
    CLAP_ID           "com.myaudiolab.myfirstclipper"
    CLAP_FEATURES     audio-effect distortion stereo
    SOURCES           ${CLIPPER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstClipperTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CLIPPER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
