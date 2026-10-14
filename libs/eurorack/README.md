# eurorack

DSP code from Emilie Gillet's open source eurorack module firmware, used by
several BespokeSynth modules.

- Source: https://github.com/pichenettes/eurorack
- Revision: `f4cfa7697095a28d292bff758beb51deb49b5a86` (including the `stmlib`
  submodule at `e3bd7c9cc00e4364166f9905c0509b6ffd0535ec`)
- Licenses: MIT for the STM32 firmware code, GPLv3 for the AVR firmware code
  (`grids/`, `edges/`). See [LICENSE](LICENSE). Every source file keeps its
  original copyright and license notice. A copy of the license is bundled with
  the application in `resource/licenses/eurorack.txt`, so that it
  accompanies binary distributions. Keep the two in sync.

Only the DSP parts of each firmware are included. Hardware drivers, UI code,
bootloaders, calibration and settings storage are left out.

## Trademark

"Mutable Instruments" is a registered trademark. The upstream repository asks
that derivative works not use that name, and recommends against using the
original module names. The BespokeSynth modules built on this code therefore
have descriptive names, and the module names aren't used in the UI. Please keep
it that way.

## Module mapping

| Directory | BespokeSynth module | Source file |
|---|---|---|
| `plaits/` | `macrooscillator` (variant "p") | `Source/MacroOscillator.cpp` |
| `braids/` | `macrooscillator` (variant "b") | `Source/MacroOscillator.cpp` |
| `clouds/` | `texturesynth` (variant "c") | `Source/TextureSynth.cpp` |
| `beads/` | `texturesynth` (variant "b") | `Source/TextureSynth.cpp` |
| `elements/` | `modalsynth` | `Source/ModalSynth.cpp` |
| `rings/` | `resonator` | `Source/Resonator.cpp` |
| `warps/` | `crossmodulator` | `Source/CrossModulator.cpp` |
| `tides/` | `slopegenerator` | `Source/SlopeGenerator.cpp` |
| `tides2/` | `multislopegenerator` | `Source/MultiSlopeGenerator.cpp` |
| `stages/` | `segmentgenerator` | `Source/SegmentGenerator.cpp` |
| `marbles/` | `randomsampler` | `Source/RandomSampler.cpp` |
| `peaks/` | `triggerconverter` | `Source/TriggerConverter.cpp` |
| `frames/` | `keyframer` | `Source/Keyframer.cpp` |
| `streams/` | `dynamicsgate` | `Source/DynamicsGate.cpp` |
| `grids/` | `patternexplorer` | `Source/PatternExplorer.cpp` |
| `edges/` | `chiptuneoscillator` | `Source/ChiptuneOscillator.cpp` |
| (none) | `bernoulligate` | `Source/BernoulliGate.cpp` |

`bernoulligate` reimplements the few lines of routing logic from the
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

- `tides2/`: the namespace was renamed from `tides` to `tides2`, so that it
  can be linked alongside the original `tides`. `stages/segment_generator.*`
  refers to the renamed namespace.
- `frames/poly_lfo.h`: added a `value()` accessor for the full-resolution
  output.
- `marbles/preset_scales.h`: new file. It holds the preset scale table
  extracted from `marbles/settings.cc`, which isn't included.
- `grids/`: `pattern_generator.*` was rewritten as an instanceable class
  containing only the pattern evaluation logic. The original is a hardware
  singleton driven by the clock inputs. `resources.*` had their AVR
  program-memory qualifiers removed.
- `edges/`: `digital_oscillator.*` had its AVR assembly and avrlibx helpers
  replaced with portable C++, and renders into a caller-provided buffer.
  `timer_oscillator.*` keep only the computation of the timer settings, and
  expose the resulting frequency and duty cycle so that the pulse waves can be
  synthesized in software. `resources.*` had their program-memory qualifiers
  removed, and an out-of-range table value written as the value the AVR
  compiler truncated it to.

Each modified file has a note describing the change.

## Updating

To update to a newer upstream revision, copy the same files from the upstream
repository, then reapply the modifications above. The list of `.cc` files to
build is in `CMakeLists.txt`.
