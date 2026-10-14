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
// Square oscillator generated from a timer.
//
// Modified for BespokeSynth: on the hardware, the square waves are generated
// by the XMEGA timers in dual-slope PWM mode, and this class only computes the
// timer period, compare value and prescaler. This version keeps that
// computation (including the integer quantization of the period, which gives
// the module its characteristic tuning) and exposes the resulting frequency
// and duty cycle, so that the waveform can be synthesized by the host.

#ifndef EDGES_TIMER_OSCILLATOR_H_
#define EDGES_TIMER_OSCILLATOR_H_

#include <stdint.h>

namespace edges {

enum PulseWidth {
  PULSE_WIDTH_50,
  PULSE_WIDTH_66,
  PULSE_WIDTH_75,
  PULSE_WIDTH_87,
  PULSE_WIDTH_95,
  PULSE_WIDTH_CV_CONTROLLED,
  PULSE_WIDTH_LAST
};

class TimerOscillator {
 public:
  static constexpr float kClockFrequency = 32000000.0f;

  TimerOscillator() { }
  ~TimerOscillator() { }

  void Init() {
    prescaler_ = 8;
    period_ = 0xffff;
    value_ = 0;
    cv_pw_ = 128;
  }

  // Pitch is a MIDI note number in 9.7 fixed point.
  void UpdatePitch(int16_t pitch, PulseWidth pulse_width) {
    if (pitch < (24 << 7) && prescaler_ != 64) {
      prescaler_ = 64;
    }
    if (pitch > (104 << 7) && prescaler_ != 8) {
      prescaler_ = 8;
    }
    UpdateTimerParameters(pitch, pulse_width);
  }

  // Value of the pulse width when the mode is set to "cv controlled".
  inline void set_cv_pw(uint8_t pw) {
    if (pw > 250) {
      pw = 250;
    }
    if (pw < 6) {
      pw = 6;
    }
    cv_pw_ = pw;
  }

  inline uint16_t period() const { return period_; }
  inline uint16_t value() const { return value_; }
  inline uint8_t prescaler() const { return prescaler_; }

  // In dual-slope mode, the timer counts up to the period, then back down.
  inline float frequency() const {
    return period_ == 0 ? 0.0f
        : kClockFrequency / (2.0f * prescaler_ * static_cast<float>(period_));
  }

  inline float duty_cycle() const {
    return period_ == 0 ? 0.0f
        : static_cast<float>(value_) / static_cast<float>(period_);
  }

 private:
  void UpdateTimerParameters(int16_t pitch, PulseWidth pulse_width);

  uint16_t value_;
  uint16_t period_;
  uint8_t cv_pw_;
  uint8_t prescaler_;
};

}  // namespace edges

#endif  // EDGES_TIMER_OSCILLATOR_H_
