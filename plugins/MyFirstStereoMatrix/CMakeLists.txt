# 2x2 stereo matrix: four input-to-output gains that cover polarity, channel
# swap, mono fold-down and mid/side in one clean utility. Everything shared
# (formats, warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(STEREO_MATRIX_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstStereoMatrix
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirststereomatrix"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsm
    DESCRIPTION       "2x2 stereo matrix for polarity, swap, mono fold and mid/side"
    CLAP_ID           "com.myaudiolab.myfirststereomatrix"
    CLAP_FEATURES     audio-effect stereo utility
    SOURCES           ${STEREO_MATRIX_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstStereoMatrixTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${STEREO_MATRIX_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
