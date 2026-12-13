# Stereo oscilloscope: triggered waveform display, audio passes through untouched.

set(OSCILLOSCOPE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstOscilloscope
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstoscilloscope"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mosc
    DESCRIPTION       "Triggered stereo oscilloscope with channel and trigger controls"
    CLAP_ID           "com.myaudiolab.myfirstoscilloscope"
    CLAP_FEATURES     audio-effect analyser
    SOURCES           ${OSCILLOSCOPE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils)

waives_add_plugin_tests(MyFirstOscilloscopeTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${OSCILLOSCOPE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils)
