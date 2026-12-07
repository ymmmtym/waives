# Stereo correlation meter: passes audio through untouched and reports how
# mono-compatible the signal is. Everything shared (formats, warning flags, the
# test harness) lives in cmake/WaivesPlugin.cmake.

set(CORRELATION_METER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstCorrelationMeter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstcorrelationmeter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfcm
    DESCRIPTION       "Stereo correlation and width meter for mono compatibility"
    CLAP_ID           "com.myaudiolab.myfirstcorrelationmeter"
    CLAP_FEATURES     audio-effect analyser stereo
    SOURCES           ${CORRELATION_METER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstCorrelationMeterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CORRELATION_METER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
