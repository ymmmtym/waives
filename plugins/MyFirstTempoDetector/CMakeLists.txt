# Tempo (BPM) detector. The estimator lives in Source/TempoDetector.h; the
# formats, warning flags and the headless test harness are shared, see
# cmake/WaivesPlugin.cmake.

set(TEMPO_DETECTOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTempoDetector
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttempodetector"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mtem
    DESCRIPTION       "Onset-envelope tempo detector with a confidence readout"
    CLAP_ID           "com.myaudiolab.myfirsttempodetector"
    CLAP_FEATURES     audio-effect analyzer stereo
    SOURCES           ${TEMPO_DETECTOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstTempoDetectorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TEMPO_DETECTOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
