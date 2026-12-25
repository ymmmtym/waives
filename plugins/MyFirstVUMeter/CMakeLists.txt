# Stereo VU meter: classic 300 ms RMS ballistics with a calibrated 0 VU
# reference, sample-peak readout and bit-exact audio passthrough. Everything
# shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(VU_METER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstVUMeter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstvumeter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfvu
    DESCRIPTION       "Calibrated stereo VU meter with peak hold"
    CLAP_ID           "com.myaudiolab.myfirstvumeter"
    CLAP_FEATURES     audio-effect analyser stereo
    SOURCES           ${VU_METER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstVUMeterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${VU_METER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
