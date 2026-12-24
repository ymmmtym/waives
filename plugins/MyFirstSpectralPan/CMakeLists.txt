# Frequency-dependent panner: a two-way subtractive crossover splits the
# signal into low / mid / high and each band gets its own balance control.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(SPECTRAL_PAN_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSpectralPan
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstspectralpan"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mspp
    DESCRIPTION       "Three-band frequency-dependent stereo panner"
    CLAP_ID           "com.myaudiolab.myfirstspectralpan"
    CLAP_FEATURES     audio-effect stereo
    SOURCES           ${SPECTRAL_PAN_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSpectralPanTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SPECTRAL_PAN_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
