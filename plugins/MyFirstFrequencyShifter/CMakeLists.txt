# Frequency shifter: a windowed Hilbert transformer produces the quadrature
# signal, which is rotated against a sine/cosine pair so the whole spectrum moves
# by a fixed number of hertz. Everything shared (formats, warning flags, the test
# harness) lives in cmake/WaivesPlugin.cmake.

set(FREQUENCY_SHIFTER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstFrequencyShifter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstfrequencyshifter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mffs
    DESCRIPTION       "Frequency shifter with stereo offset, mix and output trim"
    CLAP_ID           "com.myaudiolab.myfirstfrequencyshifter"
    CLAP_FEATURES     audio-effect pitch stereo
    SOURCES           ${FREQUENCY_SHIFTER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstFrequencyShifterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${FREQUENCY_SHIFTER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
