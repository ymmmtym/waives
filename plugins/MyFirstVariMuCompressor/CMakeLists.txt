# Variable-mu tube compressor: soft, wide knee, dual-stage release and an
# asymmetric bias stage for the even harmonics a vari-mu adds. Everything
# shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(VARIMU_COMPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstVariMuCompressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstvarimucompressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfvm
    DESCRIPTION       "Variable-mu tube compressor with dual-stage release and bias colour"
    CLAP_ID           "com.myaudiolab.myfirstvarimucompressor"
    CLAP_FEATURES     audio-effect compressor
    SOURCES           ${VARIMU_COMPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstVariMuCompressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${VARIMU_COMPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
