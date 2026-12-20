# eurorack

DSP code from Emilie Gillet's open source eurorack module firmware, used by
several BespokeSynth modules.

- Source: https://github.com/pichenettes/eurorack
- Revision: `f4cfa7697095a28d292bff758beb51deb49b5a86` (including the `stmlib`
  submodule at `e3bd7c9cc00e4364166f9905c0509b6ffd0535ec`)
- Licenses: MIT for the STM32 firmware code, GPLv3 for the AVR firmware code
  (`grids/`). See [LICENSE](LICENSE). Every source file keeps its
  original copyright and license notice. A copy of the license is bundled with
  the application in `resource/licenses/eurorack.txt`, so that it
  accompanies binary distributions. Keep the two in sync.

Only the DSP parts of each firmware are included. Hardware drivers, UI code,
bootloaders, calibration and settings storage are left out.

## Trademark

"Mutable Instruments" is a registered trademark. The upstream repository asks
that derivative works not use that name, and recommends against using the
original module names. The BespokeSynth modules built on this code therefore
have descriptive names. The original module names only appear in each module's
tooltip, as attribution ("adapted from emilie gillet's ..."). Please don't use
the "Mutable Instruments" name anywhere in the UI.

## Module mapping

| Directory | BespokeSynth module | Source file |
|---|---|---|
| `plaits/` | `macrosynth` | `Source/MacroSynth.cpp` |
| `braids/` | `shapesynth` | `Source/ShapeSynth.cpp` |
| `clouds/` | `texturizer` | `Source/Texturizer.cpp` |
| `beads/` | `graindelay` | `Source/GrainDelay.cpp` |
| `elements/` | `modalsynth` | `Source/ModalSynth.cpp` |
| `rings/` | `resonator` | `Source/Resonator.cpp` |
| `warps/` | `crossmodulator` | `Source/CrossModulator.cpp` |
| `grids/` | `patternexplorer` | `Source/PatternExplorer.cpp` |
| (none) | `pulsedecider` | `Source/PulseDecider.cpp` |

`pulsedecider` reimplements the few lines of routing logic from the
`branches` firmware (GPLv3) inside BespokeSynth (also GPLv3), so no code for it
lives here.

Not ported:

- `yarns` is a MIDI-to-CV interface. Its features (voice allocation,
  arpeggiator, sequencer, clock) are already BespokeSynth modules.
- The other modules in the repository (`blades`, `blinds`, `ears`, `kinks`,
  `links`, `ripples`, `shades`, `shelves`, `veils`, `volts`) are analog, and
  have no firmware.

The wrappers run the code at its original sample rate and block size, and
convert to and from BespokeSynth's sample rate with a windowed-sinc resampler
(`Source/EurorackUtils.cpp`).

## Local modifications

The code builds with `TEST` defined, which selects the portable (non-ARM)
code paths of stmlib and the firmware. Beyond that, these files differ from
upstream:

- `stmlib/stmlib.h`: includes `<cstdio>` when `TEST` is defined (the mock
  flash functions in `plaits/user_data.h` use `printf`), and defines
  `__attribute__` away on MSVC.
- `beads/dsp/`: the variable length arrays in `processor.cc`,
  `trigger_generator.cc` and `granular_processor.h` are fixed-size arrays of
  `kMaxBlockSize` (declared in `trigger_generator.h`), since MSVC doesn't
  support variable length arrays.
- `plaits/dsp/fm/algorithms.h`: the explicit specialization declarations of
  `opcodes_` and `renderers_` are skipped on MSVC, which treats them as
  definitions without initializers.
- `*/resources.*`: removed the empty (and unused) lookup tables, since MSVC
  doesn't allow zero-size arrays.
- `*/dsp/fx/fx_engine.h`: `Clear()` fills the buffer with `T(0)` instead of
  `0`, since MSVC warns about the int to float conversion where the template
  is instantiated (in BespokeSynth's own sources, which build with `/WX`).
- `grids/`: `pattern_generator.*` was rewritten as an instanceable class
  containing only the pattern evaluation logic. The original is a hardware
  singleton driven by the clock inputs. `resources.*` had their AVR
  program-memory qualifiers removed.
- `warps/dsp/modulator.h`: `SaturatingAmplifier` applies its post-gain to
  the unclipped signal as well, so that the vocoder isn't much quieter than
  the cross-modulation algorithms.
- `warps/dsp/vocoder.*`: added 4x makeup gain before the output limiter, for
  the same reason. Freezing waits until the envelopes have captured signal
  for a moment, so that the vocoder doesn't freeze silence (for example, when
  a patch loads with the algorithm at the end of its range).
- `rings/dsp/`: `PerformanceState` gained a strike `strength` and a
  `strength_to_brightness` amount, so that note velocity sets how hard the
  internal exciter strikes, and optionally darkens softer strikes. `part.*`
  remembers the strength of each voice and applies it to the modal impulse,
  the plucker (`plucker.h`, which gained an amplitude), and the fm voice's
  internal envelope (`fm_voice.h`). `string_synth_part.*` applies it to the
  level and registration of each chord group. Voices can also be released:
  `Patch` gained a `release_damping` amount (with helpers in `patch.h`), and
  `part.*` and `string_synth_part.*` gained `active_voice()` and
  `set_released()`. Released voices decay faster, and never sustain forever.
- `clouds/dsp/window.h`: `Start()` marks the window as playing, without
  which the "stretch" mode is silent. `clouds/dsp/correlator.cc` avoids a
  shift by 32 bits, which behaves differently off the original hardware.
- `plaits/dsp/voice.*`: added `lpg_bypassed()` and `lpg_gain()` accessors,
  so that the host can tell when the low pass gate has closed and a note has
  finished. Also added `Reset()`, which silences the previous note when a voice
  is reused.
- `plaits/dsp/engine/{bass_drum,snare_drum,hi_hat}_engine.cc` and
  `plaits/dsp/engine2/six_op_engine.cc`: `Reset()`, which was empty, stops the
  previous note.

Each modified file has a note describing the change.

## Updating

To update to a newer upstream revision, copy the same files from the upstream
repository, then reapply the modifications above. The list of `.cc` files to
build is in `CMakeLists.txt`.
