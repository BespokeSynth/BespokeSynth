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

    MultiSlopeGenerator.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "MultiSlopeGenerator.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "PatchCableSource.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include "tides2/poly_slope_generator.h"
#include "tides2/ramp/ramp_extractor.h"
#include "tides2/io_buffer.h"
#include "stmlib/dsp/hysteresis_quantizer.h"
#include "stmlib/dsp/units.h"

#include <algorithm>

namespace
{
   const int kBlockSize = 8;
   const float kPulseGateMs = 2;

   const float kRoot[3] = {
      0.125f / tides2::kSampleRate,
      2.0f / tides2::kSampleRate,
      130.81f / tides2::kSampleRate
   };

   const tides2::Ratio kRatios[20] = {
      { 0.0625f, 16 }, { 0.125f, 8 }, { 0.1666666f, 6 }, { 0.25f, 4 }, { 0.3333333f, 3 }, { 0.5f, 2 }, { 0.6666666f, 3 }, { 0.75f, 4 }, { 0.8f, 5 }, { 1.0f, 1 }, { 1.0f, 1 }, { 1.25f, 4 }, { 1.3333333f, 3 }, { 1.5f, 2 }, { 2.0f, 1 }, { 3.0f, 1 }, { 4.0f, 1 }, { 6.0f, 1 }, { 8.0f, 1 }, { 16.0f, 1 }
   };

   //the shape knob of the hardware has detents at each of the wave shapes
   const float kShapeBreakpoints[] = { 0.0f, 0.26f, 0.34f, 0.42f, 0.5f, 0.58f, 0.66f, 0.74f, 1.0f, 1.0f };

   float InterpolateShape(float value)
   {
      return stmlib::Interpolate(kShapeBreakpoints, value, 8.0f);
   }
}

MultiSlopeGenerator::MultiSlopeGenerator()
{
   mGenerator = MakeEurorackObject<tides2::PolySlopeGenerator>();
   mGenerator->Init();
   mRampExtractor = MakeEurorackObject<tides2::RampExtractor>();
   mRampExtractor->Init(tides2::kSampleRate, 40.0f / tides2::kSampleRate);
   mRatioQuantizer = MakeEurorackObject<stmlib::HysteresisQuantizer2>();
   mRatioQuantizer->Init(20, 0.05f, false);
   mBlockProcessor.Init(2, kNumOutputs, tides2::kSampleRate, kBlockSize);
   mEventScratch.reserve(256);
}

MultiSlopeGenerator::~MultiSlopeGenerator()
{
   TheTransport->RemoveAudioPoller(this);
}

void MultiSlopeGenerator::Init()
{
   IDrawableModule::Init();
   TheTransport->AddAudioPoller(this);
}

void MultiSlopeGenerator::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 110);
   DROPDOWN(mRampModeSelector, "ramp mode", &mRampMode, 60);
   UIBLOCK_SHIFTRIGHT();
   DROPDOWN(mRangeSelector, "range", &mRange, 50);
   UIBLOCK_NEWLINE();
   DROPDOWN(mOutputModeSelector, "output mode", &mOutputMode, 80);
   FLOATSLIDER(mFrequencySlider, "frequency", &mFrequency, -48, 48);
   FLOATSLIDER(mShapeSlider, "shape", &mShape, 0, 1);
   FLOATSLIDER(mSlopeSlider, "slope", &mSlope, 0, 1);
   FLOATSLIDER(mSmoothnessSlider, "smoothness", &mSmoothness, 0, 1);
   FLOATSLIDER(mShiftSlider, "shift", &mShift, 0, 1);
   DROPDOWN(mClockSourceSelector, "clock", &mClockSource, 50);
   UIBLOCK_SHIFTRIGHT();
   CHECKBOX(mTrackNotesCheckbox, "track notes", &mTrackNotes);
   UIBLOCK_NEWLINE();
   DROPDOWN(mAudioOutputSelector, "audio out", &mAudioOutput, 50);
   ENDUIBLOCK(mWidth, mHeight);

   mWidth = std::max(mWidth, 180.0f);
   mHeight += 22;

   mRampModeSelector->AddLabel("ad", tides2::RAMP_MODE_AD);
   mRampModeSelector->AddLabel("looping", tides2::RAMP_MODE_LOOPING);
   mRampModeSelector->AddLabel("ar", tides2::RAMP_MODE_AR);

   mRangeSelector->AddLabel("low", 0);
   mRangeSelector->AddLabel("mid", 1);
   mRangeSelector->AddLabel("audio", 2);

   mOutputModeSelector->AddLabel("gates", tides2::OUTPUT_MODE_GATES);
   mOutputModeSelector->AddLabel("amplitude", tides2::OUTPUT_MODE_AMPLITUDE);
   mOutputModeSelector->AddLabel("slope/phase", tides2::OUTPUT_MODE_SLOPE_PHASE);
   mOutputModeSelector->AddLabel("frequency", tides2::OUTPUT_MODE_FREQUENCY);

   AddEurorackClockLabels(mClockSourceSelector, true);

   mAudioOutputSelector->AddLabel("1", 0);
   mAudioOutputSelector->AddLabel("2", 1);
   mAudioOutputSelector->AddLabel("3", 2);
   mAudioOutputSelector->AddLabel("4", 3);
   mAudioOutputSelector->AddLabel("1+2", 4);

   for (auto& output : mOutputs)
      output.Init(this, false);
}

float MultiSlopeGenerator::NormalizeOutput(float volts) const
{
   if (mRampMode == tides2::RAMP_MODE_LOOPING)
      return std::clamp((volts + 5.0f) / 10.0f, 0.0f, 1.0f);
   return std::clamp(volts / 8.0f, 0.0f, 1.0f);
}

void MultiSlopeGenerator::OnTransportAdvanced(float amount)
{
   PROFILER(MultiSlopeGenerator);

   if (!mEnabled)
      return;

   ComputeSliders(0);

   int bufferSize = gBufferSize;
   if ((int)mTriggerBuffer.size() < bufferSize)
   {
      mTriggerBuffer.resize(bufferSize);
      mClockBuffer.resize(bufferSize);
      for (auto& buffer : mOutputBuffers)
         buffer.resize(bufferSize);
   }

   bool pulsesAreClock = mClockSource == kEurorackClock_Pulses;
   int pulseGateLength = std::max(1, (int)(kPulseGateMs * gSampleRateMs));
   mEvents.Collect(gTime, bufferSize, mEventScratch);
   size_t eventIdx = 0;
   for (int i = 0; i < bufferSize; ++i)
   {
      while (eventIdx < mEventScratch.size() && mEventScratch[eventIdx].mSampleOffset <= i)
      {
         const EurorackEvent& event = mEventScratch[eventIdx];
         if (event.mType == 0)
         {
            if (event.mValue > 0)
            {
               mNoteStack.NoteOn(event.mPitch, event.mValue, event.mModulation);
               mCurrentNote = event.mPitch;
            }
            else
            {
               mNoteStack.NoteOff(event.mPitch);
            }
         }
         else
         {
            mPulseGateSamples = pulseGateLength;
         }
         ++eventIdx;
      }

      bool pulseHigh = mPulseGateSamples > 0;
      if (mPulseGateSamples > 0)
         --mPulseGateSamples;
      mTriggerBuffer[i] = (mNoteStack.HasNotes() || (pulseHigh && !pulsesAreClock)) ? 1.0f : 0.0f;
      mClockBuffer[i] = (pulseHigh && pulsesAreClock) ? 1.0f : 0.0f;
   }
   if (mClockSource >= 0)
      FillTransportClock(mClockBuffer.data(), bufferSize, gTime, (NoteInterval)mClockSource);

   const float* inputs[2] = { mTriggerBuffer.data(), mClockBuffer.data() };
   float* outputs[kNumOutputs];
   for (int ch = 0; ch < kNumOutputs; ++ch)
      outputs[ch] = mOutputBuffers[ch].data();
   mBlockProcessor.Process(inputs, outputs, bufferSize, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                           {
                              ProcessBlock(blockIn, blockOut, blockSize);
                           });

   for (int ch = 0; ch < kNumOutputs; ++ch)
   {
      for (int i = 0; i < bufferSize; ++i)
         mOutputs[ch].SetValue(i, NormalizeOutput(mOutputBuffers[ch][i]));
   }
}

void MultiSlopeGenerator::ProcessBlock(const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize == kBlockSize);

   tides2::RampMode rampMode = (tides2::RampMode)std::clamp(mRampMode, 0, (int)tides2::RAMP_MODE_LAST - 1);
   tides2::OutputMode outputMode = (tides2::OutputMode)std::clamp(mOutputMode, 0, (int)tides2::OUTPUT_MODE_LAST - 1);
   int rangeIndex = std::clamp(mRange, 0, 2);
   tides2::Range range = rangeIndex < 2 ? tides2::RANGE_CONTROL : tides2::RANGE_AUDIO;
   bool halfSpeed = outputMode >= tides2::OUTPUT_MODE_SLOPE_PHASE;
   bool clocked = mClockSource != kEurorackClock_None;

   float transposition = mFrequency;
   if (mTrackNotes)
      transposition += mCurrentNote - 60 + mNoteStack.GetPitchBend(0);
   transposition = std::clamp(transposition, -128.0f, 127.0f);

   stmlib::GateFlags trigger[kBlockSize];
   stmlib::GateFlags clock[kBlockSize];
   stmlib::GateFlags noGate[kBlockSize]{};
   for (int i = 0; i < kBlockSize; ++i)
   {
      mPreviousTriggerFlags = trigger[i] = ToGateFlags(mPreviousTriggerFlags, input[0][i]);
      mPreviousClockFlags = clock[i] = ToGateFlags(mPreviousClockFlags, input[1][i]);
   }

   int size = kBlockSize;
   if (halfSpeed)
   {
      //working at half the sample rate, so merge pairs of input samples
      size >>= 1;
      for (int i = 0; i < size; ++i)
      {
         trigger[i] = (trigger[2 * i] | trigger[2 * i + 1]) & ~stmlib::GATE_FLAG_HIGH;
         trigger[i] |= trigger[2 * i + 1] & stmlib::GATE_FLAG_HIGH;
         clock[i] = (clock[2 * i] | clock[2 * i + 1]) & ~stmlib::GATE_FLAG_HIGH;
         clock[i] |= clock[2 * i + 1] & stmlib::GATE_FLAG_HIGH;
      }
   }

   float ramp[kBlockSize];
   float frequency;
   if (clocked)
   {
      if (mMustResetRampExtractor)
         mRampExtractor->Reset();
      tides2::Ratio r = mRatioQuantizer->Lookup(kRatios, 0.5f + transposition * 0.0105f);
      frequency = mRampExtractor->Process(range == tides2::RANGE_AUDIO, range == tides2::RANGE_AUDIO && rampMode == tides2::RAMP_MODE_AR, r, clock, ramp, size);
      mMustResetRampExtractor = false;
   }
   else
   {
      frequency = kRoot[rangeIndex] * stmlib::SemitonesToRatio(transposition);
      if (halfSpeed)
         frequency *= 2.0f;
      mMustResetRampExtractor = true;
   }

   if (outputMode != mPreviousOutputMode)
   {
      mGenerator->Reset();
      mPreviousOutputMode = outputMode;
   }

   tides2::PolySlopeGenerator::OutputSample out[kBlockSize];
   mGenerator->Render(rampMode, outputMode, range, frequency, mSlope, InterpolateShape(mShape), mSmoothness, mShift,
                      clocked ? noGate : trigger,
                      clocked ? ramp : nullptr,
                      out, size);

   for (int i = 0; i < kBlockSize; ++i)
   {
      int sourceIndex = halfSpeed ? i / 2 : i;
      for (int ch = 0; ch < kNumOutputs; ++ch)
         output[ch][i] = out[sourceIndex].channel[ch];
   }
}

void MultiSlopeGenerator::Process(double time)
{
   IAudioReceiver* target = GetTarget();
   if (!mEnabled || target == nullptr || mOutputBuffers[0].empty())
      return;

   int bufferSize = target->GetBuffer()->BufferSize();
   bool stereo = mAudioOutput == 4;
   SyncOutputBuffer(stereo ? 2 : 1);
   for (int ch = 0; ch < (stereo ? 2 : 1); ++ch)
   {
      const std::vector<float>& source = mOutputBuffers[stereo ? ch : std::clamp(mAudioOutput, 0, kNumOutputs - 1)];
      float* out = target->GetBuffer()->GetChannel(ch);
      for (int i = 0; i < bufferSize; ++i)
      {
         float sample = source[i] / 5.0f;
         out[i] += sample;
         GetVizBuffer()->Write(sample, ch);
      }
   }
}

void MultiSlopeGenerator::PlayNote(NoteMessage note)
{
   mEvents.Add(note.time, note.velocity / 127.0f, 0, note.pitch, note.modulation);
}

void MultiSlopeGenerator::OnPulse(double time, float velocity, int flags)
{
   mEvents.Add(time, velocity, 1);
}

void MultiSlopeGenerator::PostRepatch(PatchCableSource* cableSource, bool fromUserClick)
{
   for (auto& output : mOutputs)
   {
      if (output.GetCableSource() == cableSource)
         output.UpdateControl();
   }
}

void MultiSlopeGenerator::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mRampModeSelector->Draw();
   mRangeSelector->Draw();
   mOutputModeSelector->Draw();
   mFrequencySlider->Draw();
   mShapeSlider->Draw();
   mSlopeSlider->Draw();
   mSmoothnessSlider->Draw();
   mShiftSlider->Draw();
   mClockSourceSelector->Draw();
   mTrackNotesCheckbox->Draw();
   mAudioOutputSelector->Draw();

   GetPatchCableSource()->SetManualPosition(mWidth - 10, mHeight - 30);

   ofPushStyle();
   ofFill();
   float spacing = mWidth / (kNumOutputs + 1);
   for (int i = 0; i < kNumOutputs; ++i)
   {
      float x = spacing * (i + 1);
      ofSetColor(0, 200, 255, gModuleDrawAlpha * .6f);
      float value = mOutputs[i].GetLastValue();
      ofRect(x - 8, mHeight - 4 - 12 * value, 4, 12 * value, 0);
      ofSetColor(255, 255, 255, gModuleDrawAlpha);
      DrawEurorackOutputLabel(mOutputs[i].GetCableSource(), ofToString(i + 1).c_str(), x, mHeight);
   }
   ofPopStyle();
}
