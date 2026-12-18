# Spectrogram: the audio path is untouched, the editor scrolls the short-time
# spectrum of what passes through. Shared setup lives in cmake/WaivesPlugin.cmake.

set(SPECTROGRAM_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSpectrogram
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstspectrogram"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsp
    DESCRIPTION       "Real-time spectrogram (waterfall) with display tilt and scroll speed"
    CLAP_ID           "com.myaudiolab.myfirstspectrogram"
    CLAP_FEATURES     audio-effect analyser stereo
    SOURCES           ${SPECTROGRAM_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSpectrogramTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SPECTROGRAM_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
