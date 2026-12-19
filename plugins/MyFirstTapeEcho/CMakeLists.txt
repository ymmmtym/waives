# Tape echo: a modulated delay line with saturation and tone shaping in the
# feedback path, so every repeat gets darker and dirtier.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(TAPE_ECHO_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTapeEcho
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttapeecho"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mftx
    DESCRIPTION       "Tape echo with wow and flutter, feedback saturation and tone"
    CLAP_ID           "com.myaudiolab.myfirsttapeecho"
    CLAP_FEATURES     audio-effect delay tape
    SOURCES           ${TAPE_ECHO_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstTapeEchoTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TAPE_ECHO_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
