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

    ChiptuneOscillator.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "ChiptuneOscillator.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include "edges/timer_oscillator.h"
#include "edges/digital_oscillator.h"

#include <algorithm>

namespace
{
   const int kDigitalBlockSize = 16;
   const float kGateRampMs = 1;

   float PolyBlep(float t, float dt)
   {
      if (t < dt)
      {
         t /= dt;
         return t + t - t * t - 1.0f;
      }
      else if (t > 1.0f - dt)
      {
         t = (t - 1.0f) / dt;
         return t * t + t + t + 1.0f;
      }
      return 0.0f;
   }

   int16_t ToEdgesPitch(float pitch)
   {
      return (int16_t)std::clamp((int)(pitch * 128 + .5f), 0, 127 << 7);
   }
}

ChiptuneOscillator::ChiptuneOscillator()
{
   for (int i = 0; i < kNumSquareChannels; ++i)
   {
      mTimerOscillators[i] = std::make_unique<edges::TimerOscillator>();
      mTimerOscillators[i]->Init();
   }
   mDigitalOscillator = std::make_unique<edges::DigitalOscillator>();
   mDigitalOscillator->Init();
   mDigitalBlockProcessor.Init(0, 1, edges::DigitalOscillator::kSampleRate, kDigitalBlockSize);
   mEventScratch.reserve(256);

   mChannels[kNumSquareChannels].mShape = edges::OSC_NES_TRIANGLE;
}

ChiptuneOscillator::~ChiptuneOscillator()
{
}

void ChiptuneOscillator::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 120);
   DROPDOWN(mModeSelector, "mode", (int*)&mMode, 60);
   UIBLOCK_SHIFTRIGHT();
   CHECKBOX(mSyncCheckbox, "sync", &mSync);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mVolumeSlider, "vol", &mVolume, 0, 1);
   FLOATSLIDER(mPulseWidthSlider, "pwm", &mPulseWidth, 0, 1);
   FLOATSLIDER(mCrushSlider, "crush", &mCrush, 0, 1);
   for (int i = 0; i < kNumChannels; ++i)
   {
      UIBLOCK_SHIFTY(4);
      std::string index = ofToString(i + 1);
      DROPDOWN(mChannels[i].mShapeSelector, ("shape" + index).c_str(), &mChannels[i].mShape, 80);
      FLOATSLIDER(mChannels[i].mLevelSlider, ("level" + index).c_str(), &mChannels[i].mLevel, 0, 1);
      FLOATSLIDER(mChannels[i].mTransposeSlider, ("transpose" + index).c_str(), &mChannels[i].mTranspose, -24, 24);
   }
   ENDUIBLOCK(mWidth, mHeight);

   mModeSelector->AddLabel("poly", kMode_Poly);
   mModeSelector->AddLabel("unison", kMode_Unison);

   for (int i = 0; i < kNumSquareChannels; ++i)
   {
      mChannels[i].mShapeSelector->AddLabel("pulse 50%", edges::PULSE_WIDTH_50);
      mChannels[i].mShapeSelector->AddLabel("pulse 33%", edges::PULSE_WIDTH_66);
      mChannels[i].mShapeSelector->AddLabel("pulse 25%", edges::PULSE_WIDTH_75);
      mChannels[i].mShapeSelector->AddLabel("pulse 12%", edges::PULSE_WIDTH_87);
      mChannels[i].mShapeSelector->AddLabel("pulse 5%", edges::PULSE_WIDTH_95);
      mChannels[i].mShapeSelector->AddLabel("pulse pwm", edges::PULSE_WIDTH_CV_CONTROLLED);
   }
   DropdownList* digitalShapes = mChannels[kNumSquareChannels].mShapeSelector;
   digitalShapes->AddLabel("triangle", edges::OSC_TRIANGLE);
   digitalShapes->AddLabel("nes triangle", edges::OSC_NES_TRIANGLE);
   digitalShapes->AddLabel("pitched noise", edges::OSC_PITCHED_NOISE);
   digitalShapes->AddLabel("nes noise long", edges::OSC_NES_NOISE_LONG);
   digitalShapes->AddLabel("nes noise short", edges::OSC_NES_NOISE_SHORT);
   digitalShapes->AddLabel("sine", edges::OSC_SINE);
}

void ChiptuneOscillator::Process(double time)
{
   PROFILER(ChiptuneOscillator);

   IAudioReceiver* target = GetTarget();

   if (!mEnabled || target == nullptr)
      return;

   ComputeSliders(0);
   SyncOutputBuffer(1);

   int bufferSize = target->GetBuffer()->BufferSize();
   float* output = gWorkBuffer;
   float* digitalOutput = gWorkBuffer + bufferSize;
   std::fill(output, output + bufferSize, 0.0f);

   mNoteEvents.Collect(time, bufferSize, mEventScratch);
   size_t eventIdx = 0;
   int pos = 0;
   while (pos < bufferSize)
   {
      while (eventIdx < mEventScratch.size() && mEventScratch[eventIdx].mSampleOffset <= pos)
      {
         ApplyNoteEvent(mEventScratch[eventIdx]);
         ++eventIdx;
      }

      int segmentEnd = eventIdx < mEventScratch.size() ? mEventScratch[eventIdx].mSampleOffset : bufferSize;
      UpdatePitches(pos);
      RenderSquares(output + pos, segmentEnd - pos);
      RenderDigital(digitalOutput + pos, segmentEnd - pos);
      pos = segmentEnd;
   }

   Add(output, digitalOutput, bufferSize);
   Mult(output, mVolume, bufferSize);
   GetVizBuffer()->WriteChunk(output, bufferSize, 0);
   Add(target->GetBuffer()->GetChannel(0), output, bufferSize);
}

void ChiptuneOscillator::ApplyNoteEvent(const EurorackEvent& event)
{
   if (mMode == kMode_Unison)
   {
      if (event.mValue > 0)
         mUnisonNotes.NoteOn(event.mPitch, event.mValue, event.mModulation);
      else
         mUnisonNotes.NoteOff(event.mPitch);

      for (auto& channel : mChannels)
      {
         channel.mPitch = mUnisonNotes.HasNotes() ? mUnisonNotes.GetPitch() : -1;
         channel.mVelocity = mUnisonNotes.GetVelocity();
         channel.mModulation = event.mModulation;
      }
      return;
   }

   if (event.mValue > 0)
   {
      //find a free channel, starting after the last one we used. otherwise, steal the oldest.
      int channelIdx = -1;
      for (int i = 0; i < kNumChannels; ++i)
      {
         int check = (mNextChannel + i) % kNumChannels;
         if (mChannels[check].mPitch == -1)
         {
            channelIdx = check;
            break;
         }
      }
      if (channelIdx == -1)
      {
         channelIdx = 0;
         for (int i = 1; i < kNumChannels; ++i)
         {
            if (mChannels[i].mNoteOnTime < mChannels[channelIdx].mNoteOnTime)
               channelIdx = i;
         }
      }

      Channel& channel = mChannels[channelIdx];
      channel.mPitch = event.mPitch;
      channel.mVelocity = event.mValue;
      channel.mModulation = event.mModulation;
      channel.mNoteOnTime = gTime + event.mSampleOffset * gInvSampleRateMs;
      mNextChannel = (channelIdx + 1) % kNumChannels;
   }
   else
   {
      for (auto& channel : mChannels)
      {
         if (channel.mPitch == event.mPitch)
            channel.mPitch = -1;
      }
   }
}

float ChiptuneOscillator::GetChannelPitch(const Channel& channel, int samplesIn) const
{
   float pitchBend = channel.mModulation.pitchBend ? channel.mModulation.pitchBend->GetValue(samplesIn) : 0;
   return std::max(channel.mPitch, 0) + channel.mTranspose + pitchBend;
}

void ChiptuneOscillator::UpdatePitches(int samplesIn)
{
   uint8_t pwm = (uint8_t)std::clamp((int)(mPulseWidth * 255), 0, 255);
   for (int i = 0; i < kNumSquareChannels; ++i)
   {
      Channel& channel = mChannels[i];
      if (channel.mPitch == -1)
         continue;
      edges::TimerOscillator& oscillator = *mTimerOscillators[i];
      oscillator.set_cv_pw(pwm);
      oscillator.UpdatePitch(ToEdgesPitch(GetChannelPitch(channel, samplesIn)), (edges::PulseWidth)std::clamp(channel.mShape, 0, (int)edges::PULSE_WIDTH_LAST - 1));
      channel.mFrequency = oscillator.frequency();
      channel.mDutyCycle = oscillator.duty_cycle();
   }

   Channel& digitalChannel = mChannels[kNumSquareChannels];
   if (digitalChannel.mPitch != -1)
      mDigitalOscillator->UpdatePitch(ToEdgesPitch(GetChannelPitch(digitalChannel, samplesIn)), (edges::OscillatorShape)std::clamp(digitalChannel.mShape, 0, (int)edges::OSC_LAST - 1));
   mDigitalOscillator->set_cv_pw((uint8_t)std::clamp((int)(mCrush * 255), 0, 255));
}

void ChiptuneOscillator::RenderSquares(float* output, int numFrames)
{
   float gainStep = 1000.0f / (kGateRampMs * gSampleRate);
   for (int i = 0; i < numFrames; ++i)
   {
      bool syncReset = false;
      for (int ch = 0; ch < kNumSquareChannels; ++ch)
      {
         Channel& channel = mChannels[ch];
         float targetGain = channel.mPitch != -1 ? channel.mVelocity * channel.mLevel : 0;
         if (channel.mGain < targetGain)
            channel.mGain = std::min(targetGain, channel.mGain + gainStep);
         else if (channel.mGain > targetGain)
            channel.mGain = std::max(targetGain, channel.mGain - gainStep);
         if (channel.mGain == 0 && channel.mPitch == -1)
            continue;

         float dt = std::min(channel.mFrequency / gSampleRate, .5f);
         float duty = std::clamp(channel.mDutyCycle, dt, 1 - dt);
         if (ch == 1 && syncReset)
            channel.mPhase = 0;
         channel.mPhase += dt;
         if (channel.mPhase >= 1)
         {
            channel.mPhase -= 1;
            if (ch == 0 && mSync)
               syncReset = true;
         }

         float phase = (float)channel.mPhase;
         float sample = phase < duty ? 1.0f : -1.0f;
         sample += PolyBlep(phase, dt);
         float fallingPhase = phase - duty;
         if (fallingPhase < 0)
            fallingPhase += 1;
         sample -= PolyBlep(fallingPhase, dt);
         sample -= 2 * duty - 1; //remove dc offset
         output[i] += sample * .5f * channel.mGain;
      }
   }
}

void ChiptuneOscillator::RenderDigital(float* output, int numFrames)
{
   float* outputs[1] = { output };
   mDigitalBlockProcessor.Process(nullptr, outputs, numFrames, [this](const float* const*, float* const* blockOut, int blockSize)
                                  {
                                     Channel& channel = mChannels[kNumSquareChannels];
                                     float targetGain = channel.mPitch != -1 ? channel.mVelocity * channel.mLevel : 0;
                                     float gainStep = blockSize * 1000.0f / (kGateRampMs * edges::DigitalOscillator::kSampleRate);
                                     float startGain = channel.mGain;
                                     if (channel.mGain < targetGain)
                                        channel.mGain = std::min(targetGain, channel.mGain + gainStep);
                                     else if (channel.mGain > targetGain)
                                        channel.mGain = std::max(targetGain, channel.mGain - gainStep);

                                     uint16_t samples[kDigitalBlockSize];
                                     mDigitalOscillator->Render(samples, blockSize);
                                     for (int i = 0; i < blockSize; ++i)
                                     {
                                        float gain = ofLerp(startGain, channel.mGain, (float)i / blockSize);
                                        blockOut[0][i] = (samples[i] - 2048) / 2048.0f * .5f * gain;
                                     }
                                  });
}

void ChiptuneOscillator::PlayNote(NoteMessage note)
{
   if (!mEnabled)
      return;

   mNoteEvents.Add(note.time, note.velocity / 127.0f, 0, note.pitch, note.modulation);
}

void ChiptuneOscillator::CheckboxUpdated(Checkbox* checkbox, double time)
{
   if (checkbox == mEnabledCheckbox)
   {
      for (auto& channel : mChannels)
         channel.mPitch = -1;
      mUnisonNotes.Clear();
   }
}

void ChiptuneOscillator::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mModeSelector->Draw();
   mSyncCheckbox->Draw();
   mVolumeSlider->Draw();
   mPulseWidthSlider->Draw();
   mCrushSlider->Draw();
   for (auto& channel : mChannels)
   {
      channel.mShapeSelector->Draw();
      channel.mLevelSlider->Draw();
      channel.mTransposeSlider->Draw();

      if (channel.mGain > 0)
      {
         float x, y, w, h;
         channel.mShapeSelector->GetPosition(x, y, K(local));
         channel.mShapeSelector->GetDimensions(w, h);
         ofPushStyle();
         ofFill();
         ofSetColor(0, 255, 100, 255 * std::min(channel.mGain, 1.0f));
         ofCircle(mWidth - 10, y + h / 2, 3);
         ofPopStyle();
      }
   }
}
