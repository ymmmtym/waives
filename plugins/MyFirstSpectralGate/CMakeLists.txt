# Spectral noise gate: an STFT denoiser that attenuates only the bins below the
# threshold, so steady noise and bleed disappear without gating the whole signal.
# Everything shared lives in cmake/WaivesPlugin.cmake.

set(SPECTRAL_GATE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSpectralGate
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstspectralgate"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsg
    DESCRIPTION       "STFT spectral gate that attenuates the bins below the threshold"
    CLAP_ID           "com.myaudiolab.myfirstspectralgate"
    CLAP_FEATURES     audio-effect gate stereo
    SOURCES           ${SPECTRAL_GATE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSpectralGateTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SPECTRAL_GATE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
