// Copyright 2014 Emilie Gillet.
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
// Vocoder.
//
// Modified for BespokeSynth: added output makeup gain, and a warm-up period so
// that freezing never captures silence. See Vocoder::Process().

#include "warps/dsp/vocoder.h"

#include <algorithm>

#include "stmlib/dsp/cosine_oscillator.h"
#include "stmlib/dsp/units.h"

namespace warps {

using namespace std;
using namespace stmlib;

void Vocoder::Init(float sample_rate) {
  modulator_filter_bank_.Init(sample_rate);
  carrier_filter_bank_.Init(sample_rate);
  limiter_.Init();

  release_time_ = 0.5f;
  formant_shift_ = 0.5f;

  sample_rate_ = sample_rate;
  freeze_warmup_ = 0.0f;
  
  BandGain zero;
  zero.carrier = 0.0f;
  zero.vocoder = 0.0f;
  fill(&previous_gain_[0], &previous_gain_[kNumBands], zero);
  fill(&gain_[0], &gain_[kNumBands], zero);
  
  for (int32_t i = 0; i < kNumBands; ++i) {
    follower_[i].Init();
  }
}

void Vocoder::Process(
    const float* modulator,
    const float* carrier,
    float* out,
    size_t size) {
  // Run through filter banks.
  modulator_filter_bank_.Analyze(modulator, size);
  carrier_filter_bank_.Analyze(carrier, size);
  
  // Modified for BespokeSynth: freezing while the envelopes are empty (for
  // example, when a patch loads with the vocoder already frozen) would hold
  // silence forever. Instead, keep following the modulator with a moderate
  // release time until it has had signal for a moment, then freeze.
  bool freeze = release_time_ > 0.995f;
  float release_time = release_time_;
  if (freeze) {
    float max_peak = 0.0f;
    for (int32_t i = 0; i < kNumBands; ++i) {
      max_peak = max(max_peak, follower_[i].peak());
    }
    const float kSilenceThreshold = 0.001f;
    const float kWarmupTime = 0.25f;
    if (max_peak < kSilenceThreshold) {
      freeze_warmup_ = kWarmupTime;
    }
    if (freeze_warmup_ > 0.0f) {
      freeze_warmup_ -= static_cast<float>(size) / sample_rate_;
      freeze = false;
      release_time = 0.5f;
    }
  } else {
    freeze_warmup_ = 0.0f;
  }

  // Set the attack/release release_time of envelope followers.
  float f = 80.0f * SemitonesToRatio(-72.0f * release_time);
  for (int32_t i = 0; i < kNumBands; ++i) {
    float decay = f / modulator_filter_bank_.band(i).sample_rate;
    follower_[i].set_attack(decay * 2.0f);
    follower_[i].set_decay(decay * 0.5f);
    follower_[i].set_freeze(freeze);
    f *= 1.2599f;  // 2 ** (4/12.0), a third octave.
  }
  
  // Compute the amplitude (or modulation amount) in all bands.
  float formant_shift_amount = 2.0f * fabs(formant_shift_ - 0.5f);
  formant_shift_amount *= (2.0f - formant_shift_amount);
  formant_shift_amount *= (2.0f - formant_shift_amount);
  float envelope_increment = 4.0f * SemitonesToRatio(-48.0f * formant_shift_);
  float envelope = 0.0f;
  const float kLastBand = kNumBands - 1.0001f;
  for (int32_t i = 0; i < kNumBands; ++i) {
    float source_band = envelope;
    CONSTRAIN(source_band, 0.0f, kLastBand);
    MAKE_INTEGRAL_FRACTIONAL(source_band);
    float a = follower_[source_band_integral].peak();
    float b = follower_[source_band_integral + 1].peak();
    float band_gain = (a + (b - a) * source_band_fractional);
    float attenuation = envelope - kLastBand;
    if (attenuation >= 0.0f) {
      band_gain *= 1.0f / (1.0f + 1.0f * attenuation);
    }
    envelope += envelope_increment;

    gain_[i].carrier = band_gain * formant_shift_amount;
    gain_[i].vocoder = 1.0f - formant_shift_amount;
  }
        
  for (int32_t i = 0; i < kNumBands; ++i) {
    size_t band_size = size / modulator_filter_bank_.band(i).decimation_factor;
    const float step = 1.0f / static_cast<float>(band_size);

    float* carrier = carrier_filter_bank_.band(i).samples;
    float* modulator = modulator_filter_bank_.band(i).samples;
    float* envelope = tmp_;

    follower_[i].Process(modulator, envelope, band_size);
    
    float vocoder_gain = previous_gain_[i].vocoder;
    float vocoder_gain_increment = (gain_[i].vocoder - vocoder_gain) * step;
    float carrier_gain = previous_gain_[i].carrier;
    float carrier_gain_increment = (gain_[i].carrier - carrier_gain) * step;
    for (size_t j = 0; j < band_size; ++j) {
      carrier[j] *= (carrier_gain + vocoder_gain * envelope[j]);
      vocoder_gain += vocoder_gain_increment;
      carrier_gain += carrier_gain_increment;
    }
    
    previous_gain_[i] = gain_[i];
  }

  carrier_filter_bank_.Synthesize(out, size);
  // Modified for BespokeSynth: 4x (+12dB) makeup gain. The vocoder's output
  // scales with the product of the carrier and modulator levels, so it's much
  // quieter than the cross-modulation algorithms at typical levels. The
  // limiter keeps hot signals in range.
  limiter_.Process(out, 1.4f * 4.0f, size);
}

}  // namespace warps
