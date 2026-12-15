# Spectral freeze: hold the current spectrum and resynthesise it, so a single
# moment of audio turns into a sustained pad. Everything shared (formats,
# warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(SPECTRAL_FREEZE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSpectralFreeze
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstspectralfreeze"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsf
    DESCRIPTION       "Spectral freeze with spectrum blur and mix"
    CLAP_ID           "com.myaudiolab.myfirstspectralfreeze"
    CLAP_FEATURES     audio-effect freeze spectral
    SOURCES           ${SPECTRAL_FREEZE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSpectralFreezeTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SPECTRAL_FREEZE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
