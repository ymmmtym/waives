# Loudness meter (ITU-R BS.1770-4). The measurement core lives in
# Source/LoudnessMeter.h; everything shared is in cmake/WaivesPlugin.cmake.

set(LOUDNESS_METER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstLoudnessMeter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstloudnessmeter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfld
    DESCRIPTION       "ITU-R BS.1770-4 loudness meter with momentary, short-term and integrated readouts"
    CLAP_ID           "com.myaudiolab.myfirstloudnessmeter"
    CLAP_FEATURES     audio-effect analyzer stereo
    SOURCES           ${LOUDNESS_METER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstLoudnessMeterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${LOUDNESS_METER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
