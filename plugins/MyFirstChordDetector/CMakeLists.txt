# Chroma / chord analyser: audio passes through untouched while the editor
# names the triad that owns the spectrum. Everything shared (formats, warning
# flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(CHORD_DETECTOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstChordDetector
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstchorddetector"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfcd
    DESCRIPTION       "Live chord recognition from a twelve-bin chroma analysis"
    CLAP_ID           "com.myaudiolab.myfirstchorddetector"
    CLAP_FEATURES     audio-effect analyzer
    SOURCES           ${CHORD_DETECTOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstChordDetectorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CHORD_DETECTOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
