# Standalone spectrum analyzer: the audio path is untouched, the editor draws
# the FFT of what passes through. Shared setup lives in cmake/WaivesPlugin.cmake.

set(SPECTRUMANALYZER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSpectrumAnalyzer
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstspectrumanalyzer"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsa
    DESCRIPTION       "Real-time spectrum analyzer with display tilt and smoothing"
    CLAP_ID           "com.myaudiolab.myfirstspectrumanalyzer"
    CLAP_FEATURES     audio-effect analyser stereo
    SOURCES           ${SPECTRUMANALYZER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSpectrumAnalyzerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SPECTRUMANALYZER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
