# True-peak meter: measures inter-sample peaks with a 4x polyphase
# interpolator. Everything shared lives in cmake/WaivesPlugin.cmake.

set(TRUE_PEAK_METER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTruePeakMeter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttruepeakmeter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfpm
    DESCRIPTION       "True-peak (inter-sample) meter with sample-peak comparison"
    CLAP_ID           "com.myaudiolab.myfirsttruepeakmeter"
    CLAP_FEATURES     audio-effect analyzer utility
    SOURCES           ${TRUE_PEAK_METER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstTruePeakMeterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TRUE_PEAK_METER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
