# Parallel (New York) compressor: a heavily compressed wet path blended under
# the untouched dry signal. Everything shared lives in cmake/WaivesPlugin.cmake.

set(PARALLEL_COMPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstParallelCompressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstparallelcompressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfpc
    DESCRIPTION       "Parallel compressor with a high-passed, blended crush path"
    CLAP_ID           "com.myaudiolab.myfirstparallelcompressor"
    CLAP_FEATURES     audio-effect compressor dynamics
    SOURCES           ${PARALLEL_COMPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstParallelCompressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${PARALLEL_COMPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
