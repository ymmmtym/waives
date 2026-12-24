# Per-bin delay line: every FFT bin is delayed by its own amount, so low and
# high frequencies echo at different times. Everything shared (formats, warning
# flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(SPECTRAL_DELAY_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSpectralDelay
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstspectraldelay"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Msdl
    DESCRIPTION       "Spectral delay with per-bin delay times and feedback"
    CLAP_ID           "com.myaudiolab.myfirstspectraldelay"
    CLAP_FEATURES     audio-effect delay spectral stereo
    SOURCES           ${SPECTRAL_DELAY_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSpectralDelayTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SPECTRAL_DELAY_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
