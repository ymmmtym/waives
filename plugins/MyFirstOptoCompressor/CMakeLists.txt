# Opto-style leveling amplifier: program-dependent release, soft knee and an
# emphasis filter in the sidechain. Everything shared (formats, warning flags,
# the test harness) lives in cmake/WaivesPlugin.cmake.

set(OPTO_COMPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstOptoCompressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstoptocompressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfoc
    DESCRIPTION       "Opto-style compressor with program-dependent release and sidechain emphasis"
    CLAP_ID           "com.myaudiolab.myfirstoptocompressor"
    CLAP_FEATURES     audio-effect compressor
    SOURCES           ${OPTO_COMPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstOptoCompressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${OPTO_COMPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
