# Split-band harmonic exciter: the band above SPLIT is driven into tanh, and
# the harmonics are blended back, so air and presence come up without
# distorting the low end.

set(EXCITER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstExciter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstexciter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfex
    DESCRIPTION       "Split-band harmonic exciter with drive and mix"
    CLAP_ID           "com.myaudiolab.myfirstexciter"
    CLAP_FEATURES     audio-effect distortion exciter stereo
    SOURCES           ${EXCITER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstExciterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${EXCITER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
