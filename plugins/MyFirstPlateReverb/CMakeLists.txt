# Dattorro plate reverb: four input diffusers into two cross-coupled tanks.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(PLATE_REVERB_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstPlateReverb
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstplatereverb"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfpl
    DESCRIPTION       "Dattorro plate reverb with a modulated cross-coupled tank"
    CLAP_ID           "com.myaudiolab.myfirstplatereverb"
    CLAP_FEATURES     audio-effect reverb stereo
    SOURCES           ${PLATE_REVERB_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstPlateReverbTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${PLATE_REVERB_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
