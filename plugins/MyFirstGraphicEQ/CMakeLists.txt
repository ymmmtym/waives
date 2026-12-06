# Graphic EQ: ten ISO octave bands with a ±12 dB range, plus an output trim.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(GRAPHIC_EQ_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstGraphicEQ
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstgraphiceq"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfge
    DESCRIPTION       "10-band ISO graphic EQ with ±12 dB per band"
    CLAP_ID           "com.myaudiolab.myfirstgraphiceq"
    CLAP_FEATURES     audio-effect filter equalizer stereo
    SOURCES           ${GRAPHIC_EQ_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstGraphicEQTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${GRAPHIC_EQ_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
