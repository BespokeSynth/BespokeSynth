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

    SlopeGenerator.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "SlopeGenerator.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "PatchCableSource.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include "tides/generator.h"

#include <algorithm>

namespace
{
   const float kSampleRate = 48000; //the dac refresh rate (divided by 4 in the low range)
   const int kBlockSize = 16;
   const float kPulseGateMs = 2;
   const uint8_t kEdgeBits = tides::CONTROL_CLOCK_RISING | tides::CONTROL_GATE_RISING | tides::CONTROL_GATE_FALLING;
}

SlopeGenerator::SlopeGenerator()
{
   mGenerator = MakeEurorackObject<tides::Generator>();
   mGenerator->Init();
   mGenerator->set_mode((tides::GeneratorMode)mMode);
   mGenerator->set_range((tides::GeneratorRange)mRange);
   mGenerator->set_sync(false);
   mBlockProcessor.Init(2, kNumOutputs, kSampleRate, kBlockSize);
   mEventScratch.reserve(256);
}

SlopeGenerator::~SlopeGenerator()
{
   TheTransport->RemoveAudioPoller(this);
}

void SlopeGenerator::Init()
{
   IDrawableModule::Init();
   TheTransport->AddAudioPoller(this);
}

void SlopeGenerator::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 110);
   DROPDOWN(mModeSelector, "mode", &mMode, 60);
   UIBLOCK_SHIFTRIGHT();
   DROPDOWN(mRangeSelector, "range", &mRange, 50);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mFrequencySlider, "frequency", &mFrequency, -60, 60);
   FLOATSLIDER(mShapeSlider, "shape", &mShape, -1, 1);
   FLOATSLIDER(mSlopeSlider, "slope", &mSlope, -1, 1);
   FLOATSLIDER(mSmoothnessSlider, "smoothness", &mSmoothness, -1, 1);
   FLOATSLIDER(mLevelSlider, "level", &mLevel, 0, 1);
   DROPDOWN(mClockSourceSelector, "clock", &mClockSource, 50);
   UIBLOCK_SHIFTRIGHT();
   CHECKBOX(mFreezeCheckbox, "freeze", &mFreeze);
   UIBLOCK_NEWLINE();
   CHECKBOX(mTrackNotesCheckbox, "track notes", &mTrackNotes);
   ENDUIBLOCK(mWidth, mHeight);

   mWidth = std::max(mWidth, 180.0f);
   mHeight += 22;

   mModeSelector->AddLabel("ad", tides::GENERATOR_MODE_AD);
   mModeSelector->AddLabel("looping", tides::GENERATOR_MODE_LOOPING);
   mModeSelector->AddLabel("ar", tides::GENERATOR_MODE_AR);

   mRangeSelector->AddLabel("high", tides::GENERATOR_RANGE_HIGH);
   mRangeSelector->AddLabel("medium", tides::GENERATOR_RANGE_MEDIUM);
   mRangeSelector->AddLabel("low", tides::GENERATOR_RANGE_LOW);

   AddEurorackClockLabels(mClockSourceSelector, true);

   mUnipolarOutput.Init(this, false);
   mBipolarOutput.Init(this, true);
   mEndOfAttackCable = new PatchCableSource(this, kConnectionType_Pulse);
   AddPatchCableSource(mEndOfAttackCable);
   mEndOfReleaseCable = new PatchCableSource(this, kConnectionType_Pulse);
   AddPatchCableSource(mEndOfReleaseCable);
}

void SlopeGenerator::OnTransportAdvanced(float amount)
{
   PROFILER(SlopeGenerator);

   if (!mEnabled)
      return;

   ComputeSliders(0);

   int bufferSize = gBufferSize;
   if ((int)mGateBuffer.size() < bufferSize)
   {
      mGateBuffer.resize(bufferSize);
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
      mGateBuffer[i] = (mNoteStack.HasNotes() || (pulseHigh && !pulsesAreClock)) ? 1.0f : 0.0f;
      mClockBuffer[i] = (pulseHigh && pulsesAreClock) ? 1.0f : 0.0f;
   }
   if (mClockSource >= 0)
      FillTransportClock(mClockBuffer.data(), bufferSize, gTime, (NoteInterval)mClockSource);

   const float* inputs[2] = { mGateBuffer.data(), mClockBuffer.data() };
   float* outputs[kNumOutputs];
   for (int i = 0; i < kNumOutputs; ++i)
      outputs[i] = mOutputBuffers[i].data();
   mBlockProcessor.Process(inputs, outputs, bufferSize, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                           {
                              ProcessBlock(blockIn, blockOut, blockSize);
                           });

   for (int i = 0; i < bufferSize; ++i)
   {
      mUnipolarOutput.SetValue(i, mOutputBuffers[kOutput_Unipolar][i]);
      mBipolarOutput.SetValue(i, mOutputBuffers[kOutput_Bipolar][i]);

      double time = gTime + i * gInvSampleRateMs;
      bool endOfAttack = mOutputBuffers[kOutput_EndOfAttack][i] > .5f;
      if (endOfAttack && !mEndOfAttackHigh)
         DispatchPulse(mEndOfAttackCable, time, 1, 0);
      mEndOfAttackHigh = endOfAttack;
      bool endOfRelease = mOutputBuffers[kOutput_EndOfRelease][i] > .5f;
      if (endOfRelease && !mEndOfReleaseHigh)
         DispatchPulse(mEndOfReleaseCable, time, 1, 0);
      mEndOfReleaseHigh = endOfRelease;
   }
}

void SlopeGenerator::ProcessBlock(const float* const* input, float* const* output, int blockSize)
{
   tides::GeneratorMode mode = (tides::GeneratorMode)std::clamp(mMode, 0, 2);
   tides::GeneratorRange range = (tides::GeneratorRange)std::clamp(mRange, 0, 2);
   bool clocked = mClockSource != kEurorackClock_None;
   if (mGenerator->mode() != mode)
      mGenerator->set_mode(mode);
   if (mGenerator->range() != range)
      mGenerator->set_range(range);
   if (mGenerator->sync() != clocked)
      mGenerator->set_sync(clocked);

   float note = 60 + mFrequency;
   if (mTrackNotes)
      note += mCurrentNote - 60 + mNoteStack.GetPitchBend(0);

   uint8_t pendingEdges = 0;
   for (int i = 0; i < blockSize; ++i)
   {
      uint8_t control = 0;
      if (input[0][i] > .5f)
         control |= tides::CONTROL_GATE;
      if (input[1][i] > .5f)
         control |= tides::CONTROL_CLOCK;
      if (mFreeze)
         control |= tides::CONTROL_FREEZE;
      if ((control & tides::CONTROL_CLOCK) && !(mPreviousControl & tides::CONTROL_CLOCK))
         control |= tides::CONTROL_CLOCK_RISING;
      if ((control & tides::CONTROL_GATE) && !(mPreviousControl & tides::CONTROL_GATE))
         control |= tides::CONTROL_GATE_RISING;
      if (!(control & tides::CONTROL_GATE) && (mPreviousControl & tides::CONTROL_GATE))
         control |= tides::CONTROL_GATE_FALLING;
      mPreviousControl = control;
      pendingEdges |= control & kEdgeBits;

      //in the low range, the generator runs at a quarter of the rate
      if (++mClockDividerCounter >= (int)mGenerator->clock_divider())
      {
         mClockDividerCounter = 0;
         const tides::GeneratorSample& sample = mGenerator->Process(control | pendingEdges);
         pendingEdges = 0;
         mHeldUnipolar = sample.unipolar;
         mHeldBipolar = sample.bipolar;
         mHeldFlags = sample.flags;
      }

      if (mGenerator->writable_block())
      {
         mGenerator->set_pitch((int16_t)std::clamp((int)(note * 128), -32768, 32767));
         mGenerator->set_shape((int16_t)std::clamp((int)(mShape * 32767), -32767, 32767));
         mGenerator->set_slope((int16_t)std::clamp((int)(mSlope * 32767), -32767, 32767));
         mGenerator->set_smoothness((int16_t)std::clamp((int)(mSmoothness * 32767), -32767, 32767));
         mGenerator->Process();
      }

      output[kOutput_Unipolar][i] = mHeldUnipolar / 65535.0f * mLevel;
      output[kOutput_Bipolar][i] = -mHeldBipolar / 32768.0f * mLevel;
      output[kOutput_EndOfAttack][i] = (mHeldFlags & tides::FLAG_END_OF_ATTACK) ? 1 : 0;
      output[kOutput_EndOfRelease][i] = (mHeldFlags & tides::FLAG_END_OF_RELEASE) ? 1 : 0;
   }
}

void SlopeGenerator::Process(double time)
{
   IAudioReceiver* target = GetTarget();
   if (!mEnabled || target == nullptr || mOutputBuffers[0].empty())
      return;

   SyncOutputBuffer(1);
   int bufferSize = target->GetBuffer()->BufferSize();
   float* out = target->GetBuffer()->GetChannel(0);
   for (int i = 0; i < bufferSize; ++i)
   {
      float sample = mOutputBuffers[kOutput_Bipolar][i];
      out[i] += sample;
      GetVizBuffer()->Write(sample, 0);
   }
}

void SlopeGenerator::PlayNote(NoteMessage note)
{
   mEvents.Add(note.time, note.velocity / 127.0f, 0, note.pitch, note.modulation);
}

void SlopeGenerator::OnPulse(double time, float velocity, int flags)
{
   mEvents.Add(time, velocity, 1);
}

void SlopeGenerator::PostRepatch(PatchCableSource* cableSource, bool fromUserClick)
{
   if (cableSource == mUnipolarOutput.GetCableSource())
      mUnipolarOutput.UpdateControl();
   if (cableSource == mBipolarOutput.GetCableSource())
      mBipolarOutput.UpdateControl();
}

void SlopeGenerator::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mModeSelector->Draw();
   mRangeSelector->Draw();
   mFrequencySlider->Draw();
   mShapeSlider->Draw();
   mSlopeSlider->Draw();
   mSmoothnessSlider->Draw();
   mLevelSlider->Draw();
   mClockSourceSelector->Draw();
   mFreezeCheckbox->Draw();
   mTrackNotesCheckbox->Draw();

   GetPatchCableSource()->SetManualPosition(mWidth - 10, mHeight - 30);

   float spacing = mWidth / 5;
   DrawEurorackOutputLabel(mUnipolarOutput.GetCableSource(), "uni", spacing, mHeight);
   DrawEurorackOutputLabel(mBipolarOutput.GetCableSource(), "bi", spacing * 2, mHeight);
   DrawEurorackOutputLabel(mEndOfAttackCable, "eoa", spacing * 3, mHeight);
   DrawEurorackOutputLabel(mEndOfReleaseCable, "eor", spacing * 4, mHeight);

   ofPushStyle();
   ofFill();
   ofSetColor(0, 200, 255, gModuleDrawAlpha * .6f);
   float value = mUnipolarOutput.GetLastValue();
   ofRect(spacing - 8, mHeight - 4 - 12 * value, 4, 12 * value, 0);
   if (mEndOfAttackHigh)
      ofCircle(spacing * 3 - 9, mHeight - 6, 2);
   if (mEndOfReleaseHigh)
      ofCircle(spacing * 4 - 9, mHeight - 6, 2);
   ofPopStyle();
}
