# Spectral compressor: per-bin dynamics above a threshold, so only the loud
# parts of the spectrum are pulled down. Everything shared lives in
# cmake/WaivesPlugin.cmake.

set(SPECTRAL_COMPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSpectralCompressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstspectralcompressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsc
    DESCRIPTION       "FFT spectral compressor with per-bin threshold, ratio and timing"
    CLAP_ID           "com.myaudiolab.myfirstspectralcompressor"
    CLAP_FEATURES     audio-effect compressor mastering
    SOURCES           ${SPECTRAL_COMPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSpectralCompressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SPECTRAL_COMPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
