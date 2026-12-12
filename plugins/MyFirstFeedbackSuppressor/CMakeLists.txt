# Automatic feedback suppressor: an FFT peak detector feeds a bank of notches
# that fade in, refresh while the howl persists and release after the hold
# time. Everything shared lives in cmake/WaivesPlugin.cmake.

set(FEEDBACK_SUPPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstFeedbackSuppressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstfeedbacksuppressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfbs
    DESCRIPTION       "Automatic feedback suppressor with self-releasing notches"
    CLAP_ID           "com.myaudiolab.myfirstfeedbacksuppressor"
    CLAP_FEATURES     audio-effect filter
    SOURCES           ${FEEDBACK_SUPPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstFeedbackSuppressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${FEEDBACK_SUPPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
