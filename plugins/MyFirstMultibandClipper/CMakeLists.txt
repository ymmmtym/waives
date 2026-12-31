# Three-band clipper: the low, mid and high bands each get their own drive and
# peak ceiling. Everything shared (formats, warning flags, the test harness)
# lives in cmake/WaivesPlugin.cmake.

set(MULTIBAND_CLIPPER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandClipper
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibandclipper"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mbcl
    DESCRIPTION       "Three-band clipper with per-band drive and ceiling"
    CLAP_ID           "com.myaudiolab.myfirstmultibandclipper"
    CLAP_FEATURES     audio-effect clipping mastering
    SOURCES           ${MULTIBAND_CLIPPER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMultibandClipperTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTIBAND_CLIPPER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
