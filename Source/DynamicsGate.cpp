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

    DynamicsGate.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "DynamicsGate.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include "streams/processor.h"
#include "streams/gain.h"

#include <algorithm>
#include <cmath>

namespace
{
   const float kControlRate = 31089; //rate of the adc interrupt that runs the processors on the hardware
   const int kControlBlockSize = 8;
   const float kVoltsToCode = 32768.0f / 8.0f; //the adc covers +/-8V
   const float kAudioScale = 5 * kVoltsToCode; //treat full scale audio as 5V
   const float kPulseGateMs = 10;
   const float kFilterMinFrequency = 15;
   const float kFilterOctaves = 10.4f;
   const float kFilterDamping = 1.4f;

   int16_t ToCode(float value)
   {
      return (int16_t)std::clamp((int)value, -32768, 32767);
   }

   float GateLevel(float velocity)
   {
      return (3 + velocity * 5) * kVoltsToCode;
   }
}

DynamicsGate::DynamicsGate()
: IAudioProcessor(gBufferSize)
{
   mProcessor = MakeEurorackObject<streams::Processor>();
   mProcessor->Init(0);
   mBlockProcessor.Init(2, 2, kControlRate, kControlBlockSize);
   mEventScratch.reserve(256);
}

DynamicsGate::~DynamicsGate()
{
}

void DynamicsGate::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 120);
   DROPDOWN(mFunctionSelector, "function", &mFunction, 80);
   UIBLOCK_SHIFTRIGHT();
   CHECKBOX(mAlternateCheckbox, "alt", &mAlternate);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mShapeSlider, "shape", &mShape, 0, 1);
   FLOATSLIDER(mModulationSlider, "mod", &mModulation, 0, 1);
   DROPDOWN(mExciteSourceSelector, "excite", (int*)&mExciteSource, 80);
   CHECKBOX(mFilterEnabledCheckbox, "filter", &mFilterEnabled);
   FLOATSLIDER(mVolumeSlider, "vol", &mVolume, 0, 2);
   ENDUIBLOCK(mWidth, mHeight);

   mWidth += 20;

   mFunctionSelector->AddLabel("envelope", streams::PROCESSOR_FUNCTION_ENVELOPE);
   mFunctionSelector->AddLabel("vactrol", streams::PROCESSOR_FUNCTION_VACTROL);
   mFunctionSelector->AddLabel("follower", streams::PROCESSOR_FUNCTION_FOLLOWER);
   mFunctionSelector->AddLabel("compressor", streams::PROCESSOR_FUNCTION_COMPRESSOR);
   mFunctionSelector->AddLabel("filter cv", streams::PROCESSOR_FUNCTION_FILTER_CONTROLLER);
   mFunctionSelector->AddLabel("lorenz", streams::PROCESSOR_FUNCTION_LORENZ_GENERATOR);

   mExciteSourceSelector->AddLabel("audio", kExcite_Audio);
   mExciteSourceSelector->AddLabel("notes/pulses", kExcite_Gate);
}

void DynamicsGate::Process(double time)
{
   PROFILER(DynamicsGate);

   IAudioReceiver* target = GetTarget();

   if (target == nullptr)
      return;

   SyncBuffers();
   int bufferSize = GetBuffer()->BufferSize();
   int numChannels = std::min(GetBuffer()->NumActiveChannels(), 2);
   ChannelBuffer* out = target->GetBuffer();

   if (!mEnabled)
   {
      for (int ch = 0; ch < numChannels; ++ch)
      {
         Add(out->GetChannel(ch), GetBuffer()->GetChannel(ch), bufferSize);
         GetVizBuffer()->WriteChunk(GetBuffer()->GetChannel(ch), bufferSize, ch);
      }
      GetBuffer()->Reset();
      return;
   }

   ComputeSliders(0);

   //build the "audio" and "excite" control inputs at the host rate
   float* audioDetect = gWorkBuffer;
   float* excite = gWorkBuffer + bufferSize;
   float* gain = gWorkBuffer + bufferSize * 2;
   float* frequency = gWorkBuffer + bufferSize * 3;

   BufferCopy(audioDetect, GetBuffer()->GetChannel(0), bufferSize);
   if (numChannels > 1)
   {
      Add(audioDetect, GetBuffer()->GetChannel(1), bufferSize);
      Mult(audioDetect, .5f, bufferSize);
   }

   mEvents.Collect(time, bufferSize, mEventScratch);
   size_t eventIdx = 0;
   int pulseGateLength = (int)(kPulseGateMs * gSampleRateMs);
   for (int i = 0; i < bufferSize; ++i)
   {
      while (eventIdx < mEventScratch.size() && mEventScratch[eventIdx].mSampleOffset <= i)
      {
         const EurorackEvent& event = mEventScratch[eventIdx];
         if (event.mType == 0) //note
         {
            if (event.mValue > 0)
               mNoteStack.NoteOn(event.mPitch, event.mValue, event.mModulation);
            else
               mNoteStack.NoteOff(event.mPitch);
         }
         else //pulse
         {
            mPulseGateSamples = pulseGateLength;
            mPulseVelocity = event.mValue;
         }
         ++eventIdx;
      }

      if (mExciteSource == kExcite_Audio)
      {
         excite[i] = audioDetect[i] * kAudioScale;
      }
      else
      {
         float level = 0;
         if (mNoteStack.HasNotes())
            level = GateLevel(mNoteStack.GetVelocity());
         if (mPulseGateSamples > 0)
         {
            level = std::max(level, GateLevel(mPulseVelocity));
            --mPulseGateSamples;
         }
         excite[i] = level;
      }
   }

   //run the control processor at its native rate
   const float* controlIn[2] = { audioDetect, excite };
   float* controlOut[2] = { gain, frequency };
   mBlockProcessor.Process(controlIn, controlOut, bufferSize, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                           {
                              ProcessBlock(blockIn, blockOut, blockSize);
                           });

   //the filter controller only drives the filter, and leaves the vca at zero. hold the vca open instead, so that the
   //function isn't silent.
   bool filterOnly = mFunction == streams::PROCESSOR_FUNCTION_FILTER_CONTROLLER;
   if (filterOnly)
      std::fill(gain, gain + bufferSize, (float)streams::kUnityGain);

   //model the analog vca and lowpass filter
   for (int i = 0; i < bufferSize; ++i)
   {
      float vcaGain = std::max(gain[i], 0.0f) / streams::kUnityGain * mVolume;
      float g = 0, a1 = 1, a2 = 0, a3 = 0;
      if (mFilterEnabled)
      {
         float cutoff = kFilterMinFrequency * powf(2, std::clamp(frequency[i], 0.0f, 65535.0f) / 65535.0f * kFilterOctaves);
         g = tanf(M_PI * std::min(cutoff / gSampleRate, .49f));
         a1 = 1 / (1 + g * (g + kFilterDamping));
         a2 = g * a1;
         a3 = g * a2;
      }
      for (int ch = 0; ch < numChannels; ++ch)
      {
         float sample = GetBuffer()->GetChannel(ch)[i] * vcaGain;
         if (mFilterEnabled)
         {
            float* state = mFilterState[ch];
            float v3 = sample - state[1];
            float v1 = a1 * state[0] + a2 * v3;
            float v2 = state[1] + a2 * state[0] + a3 * v3;
            state[0] = 2 * v1 - state[0];
            state[1] = 2 * v2 - state[1];
            sample = v2;
         }
         out->GetChannel(ch)[i] += sample;
         GetVizBuffer()->Write(sample, ch);
      }
   }

   mDisplayGain = gain[bufferSize - 1] / 65535.0f;
   mDisplayFrequency = frequency[bufferSize - 1] / 65535.0f;

   GetBuffer()->Reset();
}

void DynamicsGate::ProcessBlock(const float* const* input, float* const* output, int blockSize)
{
   streams::ProcessorFunction function = (streams::ProcessorFunction)std::clamp(mFunction, 0, (int)streams::PROCESSOR_FUNCTION_LAST - 1);
   if (mProcessor->function() != function)
      mProcessor->set_function(function);
   if (mProcessor->alternate() != mAlternate)
      mProcessor->set_alternate(mAlternate);
   mProcessor->set_parameter(0, (uint16_t)std::clamp((int)(mShape * 65535), 0, 65535));
   mProcessor->set_parameter(1, (uint16_t)std::clamp((int)(mModulation * 65535), 0, 65535));
   mProcessor->Configure();

   for (int i = 0; i < blockSize; ++i)
   {
      uint16_t gain = 0;
      uint16_t frequency = 65535;
      mProcessor->Process(ToCode(input[0][i] * kAudioScale), ToCode(input[1][i]), &gain, &frequency);
      output[0][i] = gain;
      output[1][i] = frequency;
   }
}

void DynamicsGate::PlayNote(NoteMessage note)
{
   mEvents.Add(note.time, note.velocity / 127.0f, 0, note.pitch, note.modulation);
}

void DynamicsGate::OnPulse(double time, float velocity, int flags)
{
   mEvents.Add(time, velocity, 1);
}

void DynamicsGate::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mFunctionSelector->Draw();
   mAlternateCheckbox->Draw();
   mShapeSlider->Draw();
   mModulationSlider->Draw();
   mExciteSourceSelector->Draw();
   mFilterEnabledCheckbox->Draw();
   mVolumeSlider->Draw();

   //gain and frequency meters
   ofPushStyle();
   ofFill();
   float meterX = mWidth - 16;
   float meterY = 22;
   float meterH = mHeight - 26;
   ofSetColor(80, 80, 80, gModuleDrawAlpha);
   ofRect(meterX, meterY, 5, meterH, 0);
   ofRect(meterX + 7, meterY, 5, meterH, 0);
   ofSetColor(255, 200, 0, gModuleDrawAlpha);
   float gain = std::clamp(mDisplayGain, 0.0f, 1.0f);
   ofRect(meterX, meterY + meterH * (1 - gain), 5, meterH * gain, 0);
   ofSetColor(0, 200, 255, gModuleDrawAlpha);
   float frequency = std::clamp(mDisplayFrequency, 0.0f, 1.0f);
   ofRect(meterX + 7, meterY + meterH * (1 - frequency), 5, meterH * frequency, 0);
   ofPopStyle();
}
