// Copyright 2012 Emilie Gillet.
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
// Digital oscillator generated from a timer.
//
// Modified for BespokeSynth: see digital_oscillator.h.

#include "edges/digital_oscillator.h"

#include "edges/resources.h"

namespace edges {

static const uint8_t kMaxZone = 7;
static const int16_t kOctave = 12 * 128;
static const int16_t kPitchTableStart = 116 * 128;

static inline uint32_t U24Add(uint32_t a, uint32_t b) {
  return (a + b) & 0xffffff;
}

static inline uint16_t Integral(uint32_t phase) {
  return phase >> 8;
}

// Linear interpolation in a 513-sample table, indexed by a 16-bit phase.
// Returns the 16-bit accumulator (8 bits integral, 8 bits fractional).
static inline uint16_t InterpolateSample16(
    const uint8_t* table,
    uint16_t phase) {
  uint16_t index = phase >> 7;
  uint8_t fractional = static_cast<uint8_t>(phase << 1);
  return table[index + 1] * fractional + table[index] * (255 - fractional);
}

static inline uint8_t InterpolateSample(
    const uint8_t* table,
    uint16_t phase) {
  return InterpolateSample16(table, phase) >> 8;
}

static inline uint16_t InterpolateTwoTables(
    const uint8_t* table_a, const uint8_t* table_b,
    uint16_t phase, uint8_t gain_a, uint8_t gain_b) {
  uint16_t result = 0;
  result += InterpolateSample(table_a, phase) * gain_a;
  result += InterpolateSample(table_b, phase) * gain_b;
  return result;
}

void DigitalOscillator::ComputePhaseIncrement() {
  int16_t ref_pitch = pitch_ - kPitchTableStart;
  uint8_t num_shifts = shape_ >= OSC_PITCHED_NOISE ? 0 : 1;
  while (ref_pitch < 0) {
    ref_pitch += kOctave;
    ++num_shifts;
  }
  uint16_t pitch_lookup_index_integral = static_cast<uint16_t>(ref_pitch) >> 4;
  uint8_t pitch_lookup_index_fractional =
      static_cast<uint8_t>(static_cast<uint8_t>(ref_pitch) << 4);
  if (pitch_lookup_index_integral >= LUT_RES_OSCILLATOR_INCREMENTS_SIZE - 1) {
    pitch_lookup_index_integral = LUT_RES_OSCILLATOR_INCREMENTS_SIZE - 2;
    pitch_lookup_index_fractional = 255;
  }
  uint16_t increment16 =
      lut_res_oscillator_increments[pitch_lookup_index_integral];
  uint16_t increment16_next =
      lut_res_oscillator_increments[pitch_lookup_index_integral + 1];
  uint32_t increment = static_cast<uint16_t>(increment16 +
      (((increment16_next - increment16) * pitch_lookup_index_fractional) >> 8));
  increment <<= 8;
  increment >>= num_shifts;

  note_ = static_cast<uint16_t>(pitch_) >> 7;
  if (note_ < 12) {
    note_ = 12;
  }
  phase_increment_ = increment & 0xffffff;
}

void DigitalOscillator::Render(uint16_t* out, int size) {
  if (!gate_) {
    RenderSilence(out, size);
    return;
  }
  ComputePhaseIncrement();
  switch (shape_) {
    case OSC_TRIANGLE:
    case OSC_NES_TRIANGLE:
      RenderBandlimitedTriangle(out, size);
      break;
    case OSC_PITCHED_NOISE:
      RenderNoise(out, size);
      break;
    case OSC_NES_NOISE_LONG:
    case OSC_NES_NOISE_SHORT:
      RenderNoiseNES(out, size);
      break;
    case OSC_SINE:
    default:
      RenderSine(out, size);
      break;
  }
}

void DigitalOscillator::RenderSilence(uint16_t* out, int size) {
  while (size--) {
    *out++ = 2048;
  }
}

void DigitalOscillator::RenderSine(uint16_t* out, int size) {
  uint16_t aux_phase_increment = lut_res_bitcrusher_increments[cv_pw_];
  uint32_t phase = phase_;
  while (size--) {
    phase = U24Add(phase, phase_increment_);
    aux_phase_ += aux_phase_increment;
    if (aux_phase_ < aux_phase_increment || !aux_phase_increment) {
      sample_ = InterpolateSample16(
          wav_res_bandlimited_triangle_6,
          Integral(phase));
    }
    *out++ = sample_ >> 4;
  }
  phase_ = phase;
}

void DigitalOscillator::RenderBandlimitedTriangle(uint16_t* out, int size) {
  uint8_t zone = note_ - 12;
  uint8_t balance_index = static_cast<uint8_t>((zone << 4) | (zone >> 4));
  uint8_t gain_2 = balance_index & 0xf0;
  uint8_t gain_1 = ~gain_2;

  uint8_t wave_index = balance_index & 0xf;
  uint8_t base_resource_id = (shape_ == OSC_NES_TRIANGLE)
      ? WAV_RES_BANDLIMITED_NES_TRIANGLE_0
      : WAV_RES_BANDLIMITED_TRIANGLE_0;

  if (wave_index > kMaxZone) {
    wave_index = kMaxZone;
  }
  const uint8_t* wave_1 = waveform_table[base_resource_id + wave_index];
  wave_index = wave_index + 1 > kMaxZone ? kMaxZone : wave_index + 1;
  const uint8_t* wave_2 = waveform_table[base_resource_id + wave_index];

  uint32_t phase = phase_;
  while (size--) {
    phase = U24Add(phase, phase_increment_);
    uint16_t sample = InterpolateTwoTables(
        wave_1, wave_2,
        Integral(phase), gain_1, gain_2);
    *out++ = sample >> 4;
  }
  phase_ = phase;
}

void DigitalOscillator::RenderNoiseNES(uint16_t* out, int size) {
  uint16_t rng_state = rng_state_;
  uint16_t sample = sample_;
  uint32_t phase = phase_;
  while (size--) {
    phase = U24Add(phase, phase_increment_);
    if (Integral(phase) < Integral(phase_increment_)) {
      uint8_t tap = rng_state >> 1;
      if (shape_ == OSC_NES_NOISE_SHORT) {
        tap >>= 5;
      }
      uint8_t random_bit = (rng_state ^ tap) & 1;
      rng_state >>= 1;
      if (random_bit) {
        rng_state |= 0x4000;
        sample = 0x0300;
      } else {
        sample = 0x0cff;
      }
    }
    *out++ = sample;
  }
  phase_ = phase;
  rng_state_ = rng_state;
  sample_ = sample;
}

void DigitalOscillator::RenderNoise(uint16_t* out, int size) {
  uint16_t rng_state = rng_state_;
  uint16_t sample = sample_;
  uint32_t phase = phase_;
  while (size--) {
    phase = U24Add(phase, phase_increment_);
    if (Integral(phase) < Integral(phase_increment_)) {
      rng_state = (rng_state >> 1) ^ (-(rng_state & 1) & 0xb400);
      sample = rng_state & 0x0fff;
      sample = 512 + ((sample * 3) >> 2);
    }
    *out++ = sample;
  }
  phase_ = phase;
  rng_state_ = rng_state;
  sample_ = sample;
}

}  // namespace edges
