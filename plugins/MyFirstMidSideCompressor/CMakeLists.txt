# Mid/side compressor: one peak compressor per channel of the M/S pair, so the
# centre and the stereo image can be controlled independently.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(MIDSIDECOMPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMidSideCompressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmidsidecompressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfms
    DESCRIPTION       "Mid/side compressor with independent centre and stereo control"
    CLAP_ID           "com.myaudiolab.myfirstmidsidecompressor"
    CLAP_FEATURES     audio-effect compressor stereo
    SOURCES           ${MIDSIDECOMPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMidSideCompressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MIDSIDECOMPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
