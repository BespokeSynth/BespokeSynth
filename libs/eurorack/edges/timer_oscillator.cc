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
// Modified for BespokeSynth: see timer_oscillator.h.

#include "edges/timer_oscillator.h"

#include "edges/resources.h"

namespace edges {

static const int16_t kOctave = 12 << 7;
static const int16_t kFirstNoteNormalMode = 24 << 7;
static const int16_t kFirstNoteLFOMode = -(12 << 7);

const uint8_t pulse_widths[] = {
  128, 85, 64, 32, 13, 10
};

void TimerOscillator::UpdateTimerParameters(
    int16_t pitch,
    PulseWidth pulse_width) {
  int8_t shifts = 0;
  // Lowest note: E0.
  pitch -= prescaler_ == 64
      ? kFirstNoteLFOMode
      : kFirstNoteNormalMode;
  // Transpose the lowest octave up.
  while (pitch < 0) {
    pitch += kOctave;
  }
  while (pitch >= kOctave) {
    pitch -= kOctave;
    ++shifts;
  }
  uint16_t index_integral = static_cast<uint16_t>(pitch) >> 4;
  uint16_t index_fractional = (pitch & 0xf) * 16;
  uint16_t count = lut_res_timer_count[index_integral];
  uint16_t next = lut_res_timer_count[index_integral + 1];
  count -= ((count - next) * index_fractional) >> 8;
  period_ = count >> shifts;
  uint8_t pw = pulse_width == PULSE_WIDTH_CV_CONTROLLED
      ? cv_pw_
      : pulse_widths[pulse_width];
  value_ = (period_ * pw) >> 8;
}

}  // namespace edges
