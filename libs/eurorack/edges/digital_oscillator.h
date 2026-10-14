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
// Sampled oscillator.
//
// Modified for BespokeSynth: the AVR assembly and avrlibx fixed-point helpers
// were replaced by portable C++ equivalents, and the oscillator renders into a
// caller-provided buffer instead of the global DAC ring buffer. The rendered
// samples are 12-bit unsigned values (centered on 2048), produced at the
// original 48.048kHz rate (see kSampleRate).

#ifndef EDGES_DIGITAL_OSCILLATOR_H_
#define EDGES_DIGITAL_OSCILLATOR_H_

#include <stdint.h>

namespace edges {

enum OscillatorShape {
  OSC_TRIANGLE,
  OSC_NES_TRIANGLE,
  OSC_PITCHED_NOISE,
  OSC_NES_NOISE_LONG,
  OSC_NES_NOISE_SHORT,
  OSC_SINE,
  OSC_LAST
};

class DigitalOscillator {
 public:
  // 32MHz / 666 (the timer counts from 0 to 665).
  static constexpr float kSampleRate = 32000000.0f / 666.0f;

  DigitalOscillator() { }
  ~DigitalOscillator() { }

  void Init() {
    phase_ = 0;
    phase_increment_ = 0;
    sample_ = 2048;
    aux_phase_ = 0;
    cv_pw_ = 0;
    UpdatePitch(60 << 7, OSC_TRIANGLE);
    Gate(true);
    rng_state_ = 1;
  }

  // Pitch is a MIDI note number in 9.7 fixed point.
  void UpdatePitch(int16_t pitch, OscillatorShape shape) {
    pitch_ = pitch;
    shape_ = shape;
  }

  void Gate(bool gate) {
    gate_ = gate;
  }

  // Bit-crushing amount for the sine shape (0 = no bit-crushing).
  inline void set_cv_pw(uint8_t pw) {
    cv_pw_ = pw;
  }

  void Render(uint16_t* out, int size);

 private:
  void ComputePhaseIncrement();

  void RenderSilence(uint16_t* out, int size);
  void RenderSine(uint16_t* out, int size);
  void RenderBandlimitedTriangle(uint16_t* out, int size);
  void RenderNoiseNES(uint16_t* out, int size);
  void RenderNoise(uint16_t* out, int size);

  OscillatorShape shape_;
  int16_t pitch_;
  bool gate_;

  uint8_t note_;
  // 24-bit phase and phase increment: 16 bits integral, 8 bits fractional.
  uint32_t phase_;
  uint32_t phase_increment_;
  uint16_t sample_;
  uint16_t rng_state_;
  uint16_t aux_phase_;
  uint8_t cv_pw_;
};

}  // namespace edges

#endif  // EDGES_DIGITAL_OSCILLATOR_H_
