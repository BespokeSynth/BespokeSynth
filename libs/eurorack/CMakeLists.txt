project(eurorack VERSION 0.0.0 LANGUAGES CXX)

# DSP code from Emilie Gillet's open source eurorack module firmware.
# See README.md in this directory for provenance, licensing and local modifications.

add_library(${PROJECT_NAME} STATIC
        beads/dsp/delay_clock.cc
        beads/dsp/delay_controller.cc
        beads/dsp/mu_law.cc
        beads/dsp/processor.cc
        beads/dsp/trigger_generator.cc
        beads/resources.cc
        braids/analog_oscillator.cc
        braids/digital_oscillator.cc
        braids/macro_oscillator.cc
        braids/quantizer.cc
        braids/resources.cc
        clouds/dsp/correlator.cc
        clouds/dsp/granular_processor.cc
        clouds/dsp/mu_law.cc
        clouds/dsp/pvoc/frame_transformation.cc
        clouds/dsp/pvoc/phase_vocoder.cc
        clouds/dsp/pvoc/stft.cc
        clouds/resources.cc
        elements/dsp/exciter.cc
        elements/dsp/multistage_envelope.cc
        elements/dsp/ominous_voice.cc
        elements/dsp/part.cc
        elements/dsp/resonator.cc
        elements/dsp/string.cc
        elements/dsp/tube.cc
        elements/dsp/voice.cc
        elements/resources.cc
        grids/pattern_generator.cc
        grids/resources.cc
        plaits/dsp/chords/chord_bank.cc
        plaits/dsp/engine/additive_engine.cc
        plaits/dsp/engine/bass_drum_engine.cc
        plaits/dsp/engine/chord_engine.cc
        plaits/dsp/engine/fm_engine.cc
        plaits/dsp/engine/grain_engine.cc
        plaits/dsp/engine/hi_hat_engine.cc
        plaits/dsp/engine/modal_engine.cc
        plaits/dsp/engine/noise_engine.cc
        plaits/dsp/engine/particle_engine.cc
        plaits/dsp/engine/snare_drum_engine.cc
        plaits/dsp/engine/speech_engine.cc
        plaits/dsp/engine/string_engine.cc
        plaits/dsp/engine/swarm_engine.cc
        plaits/dsp/engine/virtual_analog_engine.cc
        plaits/dsp/engine/waveshaping_engine.cc
        plaits/dsp/engine/wavetable_engine.cc
        plaits/dsp/engine2/chiptune_engine.cc
        plaits/dsp/engine2/phase_distortion_engine.cc
        plaits/dsp/engine2/six_op_engine.cc
        plaits/dsp/engine2/string_machine_engine.cc
        plaits/dsp/engine2/virtual_analog_vcf_engine.cc
        plaits/dsp/engine2/wave_terrain_engine.cc
        plaits/dsp/fm/algorithms.cc
        plaits/dsp/fm/dx_units.cc
        plaits/dsp/physical_modelling/modal_voice.cc
        plaits/dsp/physical_modelling/resonator.cc
        plaits/dsp/physical_modelling/string.cc
        plaits/dsp/physical_modelling/string_voice.cc
        plaits/dsp/speech/lpc_speech_synth.cc
        plaits/dsp/speech/lpc_speech_synth_controller.cc
        plaits/dsp/speech/lpc_speech_synth_phonemes.cc
        plaits/dsp/speech/lpc_speech_synth_words.cc
        plaits/dsp/speech/naive_speech_synth.cc
        plaits/dsp/speech/sam_speech_synth.cc
        plaits/dsp/voice.cc
        plaits/resources.cc
        rings/dsp/fm_voice.cc
        rings/dsp/part.cc
        rings/dsp/resonator.cc
        rings/dsp/string.cc
        rings/dsp/string_synth_part.cc
        rings/resources.cc
        stmlib/dsp/atan.cc
        stmlib/dsp/units.cc
        stmlib/utils/random.cc
        warps/dsp/filter_bank.cc
        warps/dsp/modulator.cc
        warps/dsp/oscillator.cc
        warps/dsp/vocoder.cc
        warps/resources.cc
        )

# This means external code says include plaits/dsp/blah, stmlib/blah, etc.
target_include_directories(${PROJECT_NAME} PUBLIC .)

# TEST selects the portable (non-ARM) code paths in stmlib and the module code.
target_compile_definitions(${PROJECT_NAME} PUBLIC TEST)

set_target_properties(${PROJECT_NAME} PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_definitions(${PROJECT_NAME} PUBLIC _USE_MATH_DEFINES "__attribute__(x)=")
    target_compile_options(${PROJECT_NAME} PRIVATE /W0)
else()
    target_compile_options(${PROJECT_NAME} PRIVATE -w)
endif()

add_library(bespoke::${PROJECT_NAME} ALIAS ${PROJECT_NAME})
