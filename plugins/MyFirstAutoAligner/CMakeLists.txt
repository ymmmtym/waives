# Automatic stereo aligner: cross-correlates left and right, delays the earlier
# channel by the measured offset and can flip the polarity of the right one.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(AUTO_ALIGNER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstAutoAligner
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstautoaligner"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfaa
    DESCRIPTION       "Automatic stereo time and polarity alignment"
    CLAP_ID           "com.myaudiolab.myfirstautoaligner"
    CLAP_FEATURES     audio-effect utility stereo
    SOURCES           ${AUTO_ALIGNER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstAutoAlignerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${AUTO_ALIGNER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
