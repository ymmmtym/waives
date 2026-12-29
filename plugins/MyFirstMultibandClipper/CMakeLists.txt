# Three-band soft clipper: each band has its own ceiling, so only the band that
# needs peak control is clipped. Everything shared (formats, warning flags, the
# test harness) lives in cmake/WaivesPlugin.cmake.

set(MULTIBAND_CLIPPER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandClipper
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibandclipper"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfcl
    DESCRIPTION       "Three-band soft clipper with an independent ceiling per band"
    CLAP_ID           "com.myaudiolab.myfirstmultibandclipper"
    CLAP_FEATURES     audio-effect distortion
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
