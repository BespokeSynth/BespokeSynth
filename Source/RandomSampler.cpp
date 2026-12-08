/**
    bespoke synth, a software modular synthesizer
    Copyright (C) 2026 Ryan Challinor (contact: awwbees@gmail.com)

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
**/
/*
  ==============================================================================

    RandomSampler.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "RandomSampler.h"
#include "SynthGlobals.h"
#include "ModularSynth.h"
#include "PatchCableSource.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include "marbles/random/random_generator.h"
#include "marbles/random/random_stream.h"
#include "marbles/random/t_generator.h"
#include "marbles/random/x_y_generator.h"
#include "marbles/preset_scales.h"
#include "stmlib/dsp/hysteresis_quantizer.h"

#include <algorithm>

namespace
{
   const float kSampleRate = 32000;
   const int kBlockSize = 5;
   const float kPulseGateMs = 2;
   const int kNumScales = 6;

   const marbles::Ratio kYDividerRatios[] = {
      { 1, 64 }, { 1, 48 }, { 1, 32 }, { 1, 24 }, { 1, 16 }, { 1, 12 }, { 1, 8 }, { 1, 6 }, { 1, 4 }, { 1, 3 }, { 1, 2 }, { 1, 1 }
   };

   const int kLoopLength[] = {
      1,
      2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
      3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
      4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
      5, 5, 5, 5,
      6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
      7, 7,
      8, 8, 8, 8, 8, 8, 8, 8, 8,
      10, 10, 10,
      12, 12, 12, 12, 12, 12, 12,
      14, 14,
      16
   };
}

RandomSampler::RandomSampler()
{
   mRandomGenerator = MakeEurorackObject<marbles::RandomGenerator>();
   mRandomGenerator->Init((uint32_t)gRandom());
   mRandomStream = MakeEurorackObject<marbles::RandomStream>();
   mRandomStream->Init(mRandomGenerator.get());
   mTGenerator = MakeEurorackObject<marbles::TGenerator>();
   mTGenerator->Init(mRandomStream.get(), kSampleRate);
   mXYGenerator = MakeEurorackObject<marbles::XYGenerator>();
   mXYGenerator->Init(mRandomStream.get(), kSampleRate);
   for (int i = 0; i < kNumScales; ++i)
      mXYGenerator->LoadScale(i, marbles::preset_scales[i]);
   mDejaVuLengthQuantizer = MakeEurorackObject<stmlib::HysteresisQuantizer2>();
   mDejaVuLengthQuantizer->Init(sizeof(kLoopLength) / sizeof(kLoopLength[0]), 0.25f, false);
   mBlockProcessor.Init(1, kNumSignals, kSampleRate, kBlockSize);
   mEventScratch.reserve(256);
}

RandomSampler::~RandomSampler()
{
   TheTransport->RemoveAudioPoller(this);
}

void RandomSampler::Init()
{
   IDrawableModule::Init();
   TheTransport->AddAudioPoller(this);
}

void RandomSampler::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 110);
   DROPDOWN(mTClockSourceSelector, "t clock", &mTClockSource, 50);
   FLOATSLIDER(mTRateSlider, "t rate", &mTRate, -60, 60);
   FLOATSLIDER(mTBiasSlider, "t bias", &mTBias, 0, 1);
   FLOATSLIDER(mTJitterSlider, "t jitter", &mTJitter, 0, 1);
   DROPDOWN(mTModelSelector, "t mode", &mTModel, 90);
   DROPDOWN(mTRangeSelector, "t range", &mTRange, 50);
   DROPDOWN(mTDejaVuSelector, "t deja vu", &mTDejaVu, 50);
   FLOATSLIDER(mGateLengthSlider, "gate len", &mGateLength, 0, 1);
   FLOATSLIDER(mGateLengthRandomSlider, "gate len rnd", &mGateLengthRandom, 0, 1);
   UIBLOCK_NEWCOLUMN();
   FLOATSLIDER(mDejaVuSlider, "deja vu", &mDejaVu, 0, 1);
   FLOATSLIDER(mLengthSlider, "length", &mLength, 0, 1);
   FLOATSLIDER(mXSpreadSlider, "x spread", &mXSpread, 0, 1);
   FLOATSLIDER(mXBiasSlider, "x bias", &mXBias, 0, 1);
   FLOATSLIDER(mXStepsSlider, "x steps", &mXSteps, 0, 1);
   DROPDOWN(mXDejaVuSelector, "x deja vu", &mXDejaVu, 50);
   DROPDOWN(mXControlModeSelector, "x mode", &mXControlMode, 60);
   DROPDOWN(mXRangeSelector, "x range", &mXRange, 50);
   DROPDOWN(mXScaleSelector, "x scale", &mXScale, 80);
   DROPDOWN(mXClockSourceSelector, "x clock", &mXClockSource, 50);
   UIBLOCK_NEWCOLUMN();
   FLOATSLIDER(mYSpreadSlider, "y spread", &mYSpread, 0, 1);
   FLOATSLIDER(mYBiasSlider, "y bias", &mYBias, 0, 1);
   FLOATSLIDER(mYStepsSlider, "y steps", &mYSteps, 0, 1);
   DROPDOWN(mYDividerSelector, "y divider", &mYDivider, 50);
   DROPDOWN(mYRangeSelector, "y range", &mYRange, 50);
   ENDUIBLOCK(mWidth, mHeight);

   mHeight += 22;

   AddEurorackClockLabels(mTClockSourceSelector, true, "internal");

   mTModelSelector->AddLabel("complementary", marbles::T_GENERATOR_MODEL_COMPLEMENTARY_BERNOULLI);
   mTModelSelector->AddLabel("clusters", marbles::T_GENERATOR_MODEL_CLUSTERS);
   mTModelSelector->AddLabel("drums", marbles::T_GENERATOR_MODEL_DRUMS);
   mTModelSelector->AddLabel("independent", marbles::T_GENERATOR_MODEL_INDEPENDENT_BERNOULLI);
   mTModelSelector->AddLabel("divider", marbles::T_GENERATOR_MODEL_DIVIDER);
   mTModelSelector->AddLabel("three states", marbles::T_GENERATOR_MODEL_THREE_STATES);
   mTModelSelector->AddLabel("markov", marbles::T_GENERATOR_MODEL_MARKOV);

   mTRangeSelector->AddLabel("x0.25", marbles::T_GENERATOR_RANGE_0_25X);
   mTRangeSelector->AddLabel("x1", marbles::T_GENERATOR_RANGE_1X);
   mTRangeSelector->AddLabel("x4", marbles::T_GENERATOR_RANGE_4X);

   for (DropdownList* dejaVu : { mTDejaVuSelector, mXDejaVuSelector })
   {
      dejaVu->AddLabel("off", 0);
      dejaVu->AddLabel("on", 1);
      dejaVu->AddLabel("locked", 2);
   }

   mXControlModeSelector->AddLabel("identical", marbles::CONTROL_MODE_IDENTICAL);
   mXControlModeSelector->AddLabel("bump", marbles::CONTROL_MODE_BUMP);
   mXControlModeSelector->AddLabel("tilt", marbles::CONTROL_MODE_TILT);

   for (DropdownList* range : { mXRangeSelector, mYRangeSelector })
   {
      range->AddLabel("+2V", marbles::VOLTAGE_RANGE_NARROW);
      range->AddLabel("+5V", marbles::VOLTAGE_RANGE_POSITIVE);
      range->AddLabel("+/-5V", marbles::VOLTAGE_RANGE_FULL);
   }

   mXScaleSelector->AddLabel("major", 0);
   mXScaleSelector->AddLabel("minor", 1);
   mXScaleSelector->AddLabel("pentatonic", 2);
   mXScaleSelector->AddLabel("pelog", 3);
   mXScaleSelector->AddLabel("bhairav", 4);
   mXScaleSelector->AddLabel("shri", 5);

   mXClockSourceSelector->AddLabel("t1/t2/t3", kXClock_T1T2T3);
   mXClockSourceSelector->AddLabel("t1", kXClock_T1);
   mXClockSourceSelector->AddLabel("t2", kXClock_T2);
   mXClockSourceSelector->AddLabel("t3", kXClock_T3);

   const char* kDividerLabels[] = { "1/64", "1/48", "1/32", "1/24", "1/16", "1/12", "1/8", "1/6", "1/4", "1/3", "1/2", "1" };
   for (int i = 0; i < 12; ++i)
      mYDividerSelector->AddLabel(kDividerLabels[i], i);

   for (int i = 0; i < kNumTOutputs; ++i)
   {
      mTCables[i] = new PatchCableSource(this, kConnectionType_Pulse);
      AddPatchCableSource(mTCables[i]);
   }
   for (auto& output : mXOutputs)
      output.Init(this, false);
   mYOutput.Init(this, false);
}

float RandomSampler::NormalizeVoltage(float volts, int range) const
{
   switch (range)
   {
      case marbles::VOLTAGE_RANGE_NARROW: return std::clamp(volts / 2.0f, 0.0f, 1.0f);
      case marbles::VOLTAGE_RANGE_POSITIVE: return std::clamp(volts / 5.0f, 0.0f, 1.0f);
      default: return std::clamp((volts + 5.0f) / 10.0f, 0.0f, 1.0f);
   }
}

int RandomSampler::VoltageToPitch(float volts, int range) const
{
   float base = range == marbles::VOLTAGE_RANGE_FULL ? 60 : 48;
   return std::clamp((int)std::round(base + volts * 12), 0, 127);
}

void RandomSampler::OnTransportAdvanced(float amount)
{
   PROFILER(RandomSampler);

   if (!mEnabled)
      return;

   ComputeSliders(0);

   int bufferSize = gBufferSize;
   if ((int)mClockBuffer.size() < bufferSize)
   {
      mClockBuffer.resize(bufferSize);
      for (auto& buffer : mSignalBuffers)
         buffer.resize(bufferSize);
   }

   int pulseGateLength = std::max(1, (int)(kPulseGateMs * gSampleRateMs));
   mEvents.Collect(gTime, bufferSize, mEventScratch);
   size_t eventIdx = 0;
   for (int i = 0; i < bufferSize; ++i)
   {
      while (eventIdx < mEventScratch.size() && mEventScratch[eventIdx].mSampleOffset <= i)
      {
         mPulseGateSamples = pulseGateLength;
         ++eventIdx;
      }
      mClockBuffer[i] = mPulseGateSamples > 0 ? 1.0f : 0.0f;
      if (mPulseGateSamples > 0)
         --mPulseGateSamples;
   }
   if (mTClockSource >= 0)
      FillTransportClock(mClockBuffer.data(), bufferSize, gTime, (NoteInterval)mTClockSource);

   const float* inputs[1] = { mClockBuffer.data() };
   float* outputs[kNumSignals];
   for (int i = 0; i < kNumSignals; ++i)
      outputs[i] = mSignalBuffers[i].data();
   mBlockProcessor.Process(inputs, outputs, bufferSize, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                           {
                              ProcessBlock(blockIn, blockOut, blockSize);
                           });

   for (int j = 0; j < kNumXOutputs; ++j)
   {
      for (int i = 0; i < bufferSize; ++i)
         mXOutputs[j].SetValue(i, NormalizeVoltage(mSignalBuffers[kSignal_X1 + j][i], mXRange));
   }
   for (int i = 0; i < bufferSize; ++i)
      mYOutput.SetValue(i, NormalizeVoltage(mSignalBuffers[kSignal_Y][i], mYRange));

   for (int i = 0; i < bufferSize; ++i)
   {
      double time = gTime + i * gInvSampleRateMs;
      for (int t = 0; t < kNumTOutputs; ++t)
      {
         bool high = mSignalBuffers[kSignal_T1 + t][i] > .5f;
         if (high == mTHigh[t])
            continue;
         mTHigh[t] = high;

         //x channels clocked by this t output
         bool clocked[kNumXOutputs];
         for (int x = 0; x < kNumXOutputs; ++x)
            clocked[x] = (mXClockSource == kXClock_T1T2T3) ? (x == t) : (mXClockSource - kXClock_T1 == t);

         if (high)
         {
            DispatchPulse(mTCables[t], time, 1, 0);

            PendingVoltages& pending = mPendingVoltages[t];
            if (pending.mCount > 0)
            {
               const std::array<float, kNumXOutputs>& voltages = pending.mVoltages[pending.mStart];
               pending.mStart = (pending.mStart + 1) % PendingVoltages::kSize;
               --pending.mCount;

               int velocity = std::clamp((int)(40 + 87 * NormalizeVoltage(mSignalBuffers[kSignal_Y][i], mYRange)), 1, 127);
               for (int x = 0; x < kNumXOutputs; ++x)
               {
                  if (!clocked[x])
                     continue;
                  if (mPlayingPitch[x] != -1)
                     PlayNoteOutput(NoteMessage(time, mPlayingPitch[x], 0));
                  mPlayingPitch[x] = VoltageToPitch(voltages[x], mXRange);
                  PlayNoteOutput(NoteMessage(time, mPlayingPitch[x], velocity));
               }
            }
         }
         else
         {
            for (int x = 0; x < kNumXOutputs; ++x)
            {
               if (clocked[x] && mPlayingPitch[x] != -1)
               {
                  PlayNoteOutput(NoteMessage(time, mPlayingPitch[x], 0));
                  mPlayingPitch[x] = -1;
               }
            }
         }
      }
   }
}

void RandomSampler::ProcessBlock(const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize == kBlockSize);

   stmlib::GateFlags clock[kBlockSize];
   for (int i = 0; i < kBlockSize; ++i)
      mPreviousClockFlags = clock[i] = ToGateFlags(mPreviousClockFlags, input[0][i]);

   //deadband near 12 o'clock for the deja vu parameter, as on the hardware
   float dejaVu = mDejaVu;
   if (dejaVu < 0.47f)
      dejaVu *= 1.06382978723f;
   else if (dejaVu > 0.53f)
      dejaVu = 0.5f + (dejaVu - 0.53f) * 1.06382978723f;
   else
      dejaVu = 0.5f;

   int dejaVuLength = mDejaVuLengthQuantizer->Lookup(kLoopLength, mLength);

   float rampBuffer[kBlockSize * 4];
   marbles::Ramps ramps;
   ramps.master = &rampBuffer[0];
   ramps.external = &rampBuffer[kBlockSize];
   ramps.slave[0] = &rampBuffer[kBlockSize * 2];
   ramps.slave[1] = &rampBuffer[kBlockSize * 3];

   mTGenerator->set_model((marbles::TGeneratorModel)std::clamp(mTModel, 0, (int)marbles::T_GENERATOR_MODEL_MARKOV));
   mTGenerator->set_range((marbles::TGeneratorRange)std::clamp(mTRange, 0, 2));
   mTGenerator->set_rate(mTRate);
   mTGenerator->set_bias(mTBias);
   mTGenerator->set_jitter(mTJitter);
   mTGenerator->set_deja_vu(mTDejaVu == 2 ? 0.5f : (mTDejaVu == 1 ? dejaVu : 0.0f));
   mTGenerator->set_length(dejaVuLength);
   mTGenerator->set_pulse_width_mean(mGateLength);
   mTGenerator->set_pulse_width_std(mGateLengthRandom);

   bool gates[kBlockSize * 2];
   bool reset = false;
   mTGenerator->Process(mTClockSource != kEurorackClock_None, &reset, clock, ramps, gates, kBlockSize);

   marbles::GroupSettings x;
   x.control_mode = (marbles::ControlMode)std::clamp(mXControlMode, 0, 2);
   x.voltage_range = (marbles::VoltageRange)std::clamp(mXRange, 0, 2);
   x.register_mode = false;
   x.register_value = 0;
   x.spread = mXSpread;
   x.bias = mXBias;
   x.steps = mXSteps;
   x.deja_vu = mXDejaVu == 2 ? 0.5f : (mXDejaVu == 1 ? dejaVu : 0.0f);
   x.length = dejaVuLength;
   x.ratio.p = 1;
   x.ratio.q = 1;
   x.scale_index = std::clamp(mXScale, 0, kNumScales - 1);

   marbles::GroupSettings y;
   y.control_mode = marbles::CONTROL_MODE_IDENTICAL;
   y.voltage_range = (marbles::VoltageRange)std::clamp(mYRange, 0, 2);
   y.register_mode = false;
   y.register_value = 0;
   y.spread = mYSpread;
   y.bias = mYBias;
   y.steps = mYSteps;
   y.deja_vu = 0;
   y.length = 1;
   y.ratio = kYDividerRatios[std::clamp(mYDivider, 0, 11)];
   y.scale_index = x.scale_index;

   marbles::ClockSource xClockSource = (marbles::ClockSource)(marbles::CLOCK_SOURCE_INTERNAL_T1_T2_T3 + std::clamp(mXClockSource, 0, 3));
   float voltages[kBlockSize * 4];
   bool xReset = false;
   mXYGenerator->Process(xClockSource, x, y, &xReset, clock, ramps, voltages, kBlockSize);

   bool rose[kNumTOutputs]{};
   for (int i = 0; i < kBlockSize; ++i)
   {
      float t[kNumTOutputs] = { gates[i * 2] ? 1.0f : 0.0f, ramps.master[i] < 0.5f ? 1.0f : 0.0f, gates[i * 2 + 1] ? 1.0f : 0.0f };
      for (int j = 0; j < kNumTOutputs; ++j)
      {
         output[kSignal_T1 + j][i] = t[j];
         bool high = t[j] > .5f;
         if (high && !mTHighInternal[j])
            rose[j] = true;
         mTHighInternal[j] = high;
      }
      output[kSignal_X1][i] = voltages[i * 4];
      output[kSignal_X2][i] = voltages[i * 4 + 1];
      output[kSignal_X3][i] = voltages[i * 4 + 2];
      output[kSignal_Y][i] = voltages[i * 4 + 3];
   }

   //remember the new x values for the note output, which plays them when the t edges come out of the resampler
   for (int j = 0; j < kNumTOutputs; ++j)
   {
      if (!rose[j])
         continue;
      PendingVoltages& pending = mPendingVoltages[j];
      if (pending.mCount == PendingVoltages::kSize)
      {
         pending.mStart = (pending.mStart + 1) % PendingVoltages::kSize;
         --pending.mCount;
      }
      int index = (pending.mStart + pending.mCount) % PendingVoltages::kSize;
      for (int x = 0; x < kNumXOutputs; ++x)
         pending.mVoltages[index][x] = voltages[(kBlockSize - 1) * 4 + x];
      ++pending.mCount;
   }
}

void RandomSampler::OnPulse(double time, float velocity, int flags)
{
   mEvents.Add(time, velocity, 1);
}

void RandomSampler::PostRepatch(PatchCableSource* cableSource, bool fromUserClick)
{
   for (auto& output : mXOutputs)
   {
      if (output.GetCableSource() == cableSource)
         output.UpdateControl();
   }
   if (mYOutput.GetCableSource() == cableSource)
      mYOutput.UpdateControl();
}

void RandomSampler::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mTClockSourceSelector->Draw();
   mTRateSlider->Draw();
   mTBiasSlider->Draw();
   mTJitterSlider->Draw();
   mTModelSelector->Draw();
   mTRangeSelector->Draw();
   mTDejaVuSelector->Draw();
   mGateLengthSlider->Draw();
   mGateLengthRandomSlider->Draw();
   mDejaVuSlider->Draw();
   mLengthSlider->Draw();
   mXSpreadSlider->Draw();
   mXBiasSlider->Draw();
   mXStepsSlider->Draw();
   mXDejaVuSelector->Draw();
   mXControlModeSelector->Draw();
   mXRangeSelector->Draw();
   mXScaleSelector->Draw();
   mXClockSourceSelector->Draw();
   mYSpreadSlider->Draw();
   mYBiasSlider->Draw();
   mYStepsSlider->Draw();
   mYDividerSelector->Draw();
   mYRangeSelector->Draw();

   GetPatchCableSource()->SetManualPosition(mWidth - 10, mHeight - 30);

   float spacing = mWidth / 8;
   const char* tLabels[] = { "t1", "t2", "t3" };
   const char* xLabels[] = { "x1", "x2", "x3" };
   ofPushStyle();
   ofFill();
   for (int i = 0; i < kNumTOutputs; ++i)
   {
      DrawEurorackOutputLabel(mTCables[i], tLabels[i], spacing * (i + 1), mHeight);
      if (mTHigh[i])
      {
         ofSetColor(0, 255, 100, gModuleDrawAlpha);
         ofCircle(spacing * (i + 1) - 11, mHeight - 6, 2);
      }
   }
   ofSetColor(255, 255, 255, gModuleDrawAlpha);
   for (int i = 0; i < kNumXOutputs; ++i)
      DrawEurorackOutputLabel(mXOutputs[i].GetCableSource(), xLabels[i], spacing * (i + 4), mHeight);
   DrawEurorackOutputLabel(mYOutput.GetCableSource(), "y", spacing * 7, mHeight);
   ofPopStyle();
}
