# Tilt EQ: one knob tilts the spectrum around a pivot, with a separate output
# trim. Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(TILT_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTiltEQ
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttilteq"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfte
    DESCRIPTION       "Tilt EQ: one-knob spectral tilt around a pivot"
    CLAP_ID           "com.myaudiolab.myfirsttilteq"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${TILT_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstTiltEQTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TILT_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
