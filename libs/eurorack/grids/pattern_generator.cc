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
// Modified for BespokeSynth: see pattern_generator.h.

#include "grids/pattern_generator.h"

#include "grids/resources.h"

namespace grids {

static inline uint8_t U8Mix(uint8_t a, uint8_t b, uint8_t balance) {
  return (a * (255 - balance) + b * balance) >> 8;
}

static inline uint8_t U8U8MulShift8(uint8_t a, uint8_t b) {
  return (a * b) >> 8;
}

static const uint8_t* drum_map[5][5] = {
  { node_10, node_8, node_0, node_9, node_11 },
  { node_15, node_7, node_13, node_12, node_6 },
  { node_18, node_14, node_4, node_5, node_3 },
  { node_23, node_16, node_21, node_1, node_2 },
  { node_24, node_19, node_17, node_20, node_22 },
};

/* static */
uint8_t PatternGenerator::ReadDrumMap(
    uint8_t step,
    uint8_t instrument,
    uint8_t x,
    uint8_t y) {
  uint8_t i = x >> 6;
  uint8_t j = y >> 6;
  const uint8_t* a_map = drum_map[i][j];
  const uint8_t* b_map = drum_map[i + 1][j];
  const uint8_t* c_map = drum_map[i][j + 1];
  const uint8_t* d_map = drum_map[i + 1][j + 1];
  uint8_t offset = (instrument * kStepsPerPattern) + step;
  uint8_t a = a_map[offset];
  uint8_t b = b_map[offset];
  uint8_t c = c_map[offset];
  uint8_t d = d_map[offset];
  return U8Mix(
      U8Mix(a, b, static_cast<uint8_t>(x << 2)),
      U8Mix(c, d, static_cast<uint8_t>(x << 2)),
      static_cast<uint8_t>(y << 2));
}

uint8_t PatternGenerator::EvaluateDrums() {
  // At the beginning of a pattern, decide on perturbation levels.
  if (step_ == 0) {
    for (uint8_t i = 0; i < kNumParts; ++i) {
      uint8_t randomness = settings_.randomness >> 2;
      part_perturbation_[i] = U8U8MulShift8(GetRandomByte(), randomness);
    }
  }

  uint8_t state = 0;
  uint8_t instrument_mask = 1;
  uint8_t x = settings_.x;
  uint8_t y = settings_.y;
  uint8_t accent_bits = 0;
  for (uint8_t i = 0; i < kNumParts; ++i) {
    uint8_t level = ReadDrumMap(step_, i, x, y);
    if (level < 255 - part_perturbation_[i]) {
      level += part_perturbation_[i];
    } else {
      // The sequencer from Anushri uses a weird clipping rule here. Comment
      // this line to reproduce its behavior.
      level = 255;
    }
    uint8_t threshold = ~settings_.density[i];
    if (level > threshold) {
      if (level > 192) {
        accent_bits |= instrument_mask;
      }
      state |= instrument_mask;
    }
    instrument_mask <<= 1;
  }
  state |= accent_bits << 3;
  return state;
}

bool PatternGenerator::ReadEuclidean(uint8_t part, uint8_t step) const {
  uint8_t length = (settings_.euclidean_length[part] >> 3) + 1;
  uint8_t density = settings_.density[part] >> 3;
  uint16_t address = (length - 1) * 32 + density;
  step %= length;
  uint32_t step_mask = 1L << static_cast<uint32_t>(step);
  uint32_t pattern_bits = lut_res_euclidean[address];
  return (pattern_bits & step_mask) != 0;
}

uint8_t PatternGenerator::EvaluateEuclidean() {
  // Refresh only on sixteenth notes.
  if (step_ & 1) {
    return 0;
  }

  // Euclidean pattern generation
  uint8_t state = 0;
  uint8_t instrument_mask = 1;
  uint8_t reset_bits = 0;
  for (uint8_t i = 0; i < kNumParts; ++i) {
    uint8_t length = (settings_.euclidean_length[i] >> 3) + 1;
    while (euclidean_step_[i] >= length) {
      euclidean_step_[i] -= length;
    }
    if (ReadEuclidean(i, euclidean_step_[i])) {
      state |= instrument_mask;
    }
    if (euclidean_step_[i] == 0) {
      reset_bits |= instrument_mask;
    }
    instrument_mask <<= 1;
  }
  state |= reset_bits << 3;
  return state;
}

uint8_t PatternGenerator::Tick() {
  uint8_t state = output_mode_ == OUTPUT_MODE_EUCLIDEAN
      ? EvaluateEuclidean()
      : EvaluateDrums();

  if (!(step_ & 1)) {
    for (uint8_t i = 0; i < kNumParts; ++i) {
      ++euclidean_step_[i];
    }
  }
  ++step_;
  if (step_ >= kStepsPerPattern) {
    step_ -= kStepsPerPattern;
  }
  return state;
}

}  // namespace grids
