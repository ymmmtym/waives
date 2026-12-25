# Dispersion: a cascade of first-order allpass filters with staggered cutoffs.
# Magnitude response stays flat, the phase response does all the work, so
# transients smear without the level or the tone changing. Everything shared
# (formats, warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(DISPERSION_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDispersion
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdispersion"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfds
    DESCRIPTION       "Allpass dispersion: cascaded allpass stages that smear phase"
    CLAP_ID           "com.myaudiolab.myfirstdispersion"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${DISPERSION_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDispersionTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DISPERSION_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
