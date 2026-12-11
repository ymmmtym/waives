# Stereo time/phase aligner: a fixed 20 ms lookahead on both channels plus an
# extra sample-accurate delay on one of them. Everything shared (formats,
# warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(STEREO_ALIGNER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstStereoAligner
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirststereoaligner"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfal
    DESCRIPTION       "Sample-accurate stereo time and phase alignment with auto-align"
    CLAP_ID           "com.myaudiolab.myfirststereoaligner"
    CLAP_FEATURES     audio-effect stereo utility
    SOURCES           ${STEREO_ALIGNER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils)

waives_add_plugin_tests(MyFirstStereoAlignerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${STEREO_ALIGNER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils)
