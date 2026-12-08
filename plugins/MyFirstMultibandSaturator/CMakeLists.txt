# Three-band saturator: the signal is split by Linkwitz-Riley crossovers and
# each band gets its own drive, so only the band that needs the harmonics is
# pushed. Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(MULTIBAND_SATURATOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandSaturator
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibandsaturator"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfms
    DESCRIPTION       "Three-band saturator with independent drive per band"
    CLAP_ID           "com.myaudiolab.myfirstmultibandsaturator"
    CLAP_FEATURES     audio-effect distortion
    SOURCES           ${MULTIBAND_SATURATOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMultibandSaturatorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTIBAND_SATURATOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
