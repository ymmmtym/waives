# Formant filter: three parallel band-pass sections tuned to the F1/F2/F3
# resonances of a vowel. Everything shared lives in cmake/WaivesPlugin.cmake.

set(FORMANT_FILTER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstFormantFilter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstformantfilter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfff
    DESCRIPTION       "Vowel formant filter with morphing A/E/I/O/U formants"
    CLAP_ID           "com.myaudiolab.myfirstformantfilter"
    CLAP_FEATURES     audio-effect filter creative
    SOURCES           ${FORMANT_FILTER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstFormantFilterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${FORMANT_FILTER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
