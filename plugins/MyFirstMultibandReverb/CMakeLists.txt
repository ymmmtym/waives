# Three-band reverb sends: the low, mid and high bands each feed their own
# reverb, so the low end can stay dry while the highs bloom.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(MULTIBAND_REVERB_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandReverb
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibandreverb"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mbrv
    DESCRIPTION       "Three-band reverb with independent low, mid and high sends"
    CLAP_ID           "com.myaudiolab.myfirstmultibandreverb"
    CLAP_FEATURES     audio-effect reverb multiband
    SOURCES           ${MULTIBAND_REVERB_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMultibandReverbTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTIBAND_REVERB_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
