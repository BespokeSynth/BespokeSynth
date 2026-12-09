// Copyright 2011 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.
//
// -----------------------------------------------------------------------------
//
// Pattern generator.
//
// Modified for BespokeSynth: the original firmware implements this as a
// singleton with static members, driven by hardware clock inputs and storing
// its options in EEPROM. This version is an instanceable class containing only
// the pattern evaluation logic (drum map interpolation, density thresholds,
// randomness perturbation, accents and euclidean patterns). Clocking is done
// one step at a time by the host.

#ifndef GRIDS_PATTERN_GENERATOR_H_
#define GRIDS_PATTERN_GENERATOR_H_

#include <stdint.h>
#include <string.h>

namespace grids {

const uint8_t kNumParts = 3;
const uint8_t kStepsPerPattern = 32;

enum OutputMode {
  OUTPUT_MODE_EUCLIDEAN,
  OUTPUT_MODE_DRUMS
};

struct PatternGeneratorSettings {
  // Drums mode.
  uint8_t x;
  uint8_t y;
  uint8_t randomness;
  // Euclidean mode.
  uint8_t euclidean_length[kNumParts];
  // Both modes.
  uint8_t density[kNumParts];
};

class PatternGenerator {
 public:
  PatternGenerator() { }
  ~PatternGenerator() { }

  void Init(uint16_t seed) {
    rng_state_ = seed ? seed : 1;
    output_mode_ = OUTPUT_MODE_DRUMS;
    memset(&settings_, 0, sizeof(settings_));
    memset(part_perturbation_, 0, sizeof(part_perturbation_));
    Reset();
  }

  void Reset() {
    step_ = 0;
    memset(euclidean_step_, 0, sizeof(euclidean_step_));
  }

  // Evaluates the current step, then advances to the next one. Returns a
  // bitmask: bits 0-2 are the triggers of the three parts, bits 3-5 are the
  // accents of the three parts (drums mode), or the "pattern start" flags of
  // the three euclidean patterns (euclidean mode).
  uint8_t Tick();

  inline uint8_t step() const { return step_; }
  inline void set_step(uint8_t step) { step_ = step % kStepsPerPattern; }

  inline OutputMode output_mode() const { return output_mode_; }
  inline void set_output_mode(OutputMode mode) { output_mode_ = mode; }

  inline PatternGeneratorSettings* mutable_settings() { return &settings_; }

  // Returns the level of the drum map for a part at a step, without the
  // randomness perturbation.
  static uint8_t ReadDrumMap(
      uint8_t step,
      uint8_t instrument,
      uint8_t x,
      uint8_t y);

  // Returns whether the euclidean pattern of a part has a trigger at a step.
  bool ReadEuclidean(uint8_t part, uint8_t step) const;

  // Returns the step of the euclidean pattern of a part that will be
  // evaluated next (each part has its own length, so they progress
  // independently).
  uint8_t euclidean_step(uint8_t part) const {
    uint8_t length = (settings_.euclidean_length[part] >> 3) + 1;
    return euclidean_step_[part] % length;
  }

 private:
  uint8_t EvaluateDrums();
  uint8_t EvaluateEuclidean();

  uint8_t GetRandomByte() {
    // Galois LFSR with feedback polynomial = x^16 + x^14 + x^13 + x^11.
    // Period: 65535.
    rng_state_ = (rng_state_ >> 1) ^ (-(rng_state_ & 1) & 0xb400);
    return rng_state_ >> 8;
  }

  OutputMode output_mode_;
  uint8_t step_;
  uint8_t euclidean_step_[kNumParts];
  uint8_t part_perturbation_[kNumParts];
  uint16_t rng_state_;
  PatternGeneratorSettings settings_;
};

}  // namespace grids

#endif  // GRIDS_PATTERN_GENERATOR_H_
