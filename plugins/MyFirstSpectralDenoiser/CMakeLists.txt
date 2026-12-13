# Spectral noise reduction: learn the noise floor of a take, then subtract it.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(DENOISER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSpectralDenoiser
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstspectraldenoiser"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsn
    DESCRIPTION       "Spectral noise reduction with a learned noise profile"
    CLAP_ID           "com.myaudiolab.myfirstspectraldenoiser"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${DENOISER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSpectralDenoiserTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DENOISER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
