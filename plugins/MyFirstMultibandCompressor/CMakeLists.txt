# Three-band compressor: Linkwitz-Riley crossovers, per-band threshold and
# ratio, shared attack / release, output trim and mix.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(MULTIBAND_COMPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandCompressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibandcompressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfmb
    DESCRIPTION       "Three-band compressor with Linkwitz-Riley crossovers"
    CLAP_ID           "com.myaudiolab.myfirstmultibandcompressor"
    CLAP_FEATURES     audio-effect compressor multiband stereo
    SOURCES           ${MULTIBAND_COMPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils)

waives_add_plugin_tests(MyFirstMultibandCompressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTIBAND_COMPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils)
