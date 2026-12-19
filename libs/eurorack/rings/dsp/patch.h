// Copyright 2015 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
// 
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
// 
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
// 
// See http://creativecommons.org/licenses/MIT/ for more information.
//
// -----------------------------------------------------------------------------
//
// Patch parameters.

#ifndef RINGS_DSP_PATCH_H_
#define RINGS_DSP_PATCH_H_

#include <algorithm>

namespace rings {

struct Patch {
  float structure;
  float brightness;
  float damping;
  float position;

  // Added for BespokeSynth: how much shorter released voices ring (0 to 1).
  float release_damping = 0.0f;
};

// Added for BespokeSynth: the damping setting for a voice, given how far it is
// into being released (0: held, 1: released). As in the rest of this code, a
// lower damping setting decays faster. The range above 0.9 sustains forever in
// some models, so a released voice is kept below it.
inline float ReleasedDamping(
    float damping,
    float release_damping,
    float release) {
  if (release_damping <= 0.0f) {
    return damping;
  }
  float target = std::min(damping, 0.9f) * (1.0f - release_damping);
  return damping + (target - damping) * release;
}

// Added for BespokeSynth: per-block step of the ramp between held and released,
// to prevent clicks (20 blocks, or 10ms).
const float kReleaseIncrement = 0.05f;

inline float UpdateRelease(float release, bool released) {
  return released
      ? std::min(release + kReleaseIncrement, 1.0f)
      : std::max(release - kReleaseIncrement, 0.0f);
}

}  // namespace rings

#endif  // RINGS_DSP_PATCH_H_
