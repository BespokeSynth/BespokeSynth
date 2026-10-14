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

    TriggerConverter.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "TriggerConverter.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "PatchCableSource.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include "peaks/processors.h"

#include <algorithm>

namespace
{
   const float kSampleRate = 48000;
   const int kBlockSize = 4;
   const float kPulseGateMs = 2;
}

TriggerConverter::TriggerConverter()
{
   for (int i = 0; i < kNumChannels; ++i)
   {
      mProcessors[i] = std::make_unique<peaks::Processors>();
      memset((void*)mProcessors[i].get(), 0, sizeof(peaks::Processors));
      mProcessors[i]->Init(i);
   }
   mChannels[1].mFunction = peaks::PROCESSOR_FUNCTION_LFO;
   mBlockProcessor.Init(kNumChannels, kNumChannels, kSampleRate, kBlockSize);
   mEventScratch.reserve(256);
}

TriggerConverter::~TriggerConverter()
{
   TheTransport->RemoveAudioPoller(this);
}

void TriggerConverter::Init()
{
   IDrawableModule::Init();
   TheTransport->AddAudioPoller(this);
}

void TriggerConverter::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 110);
   for (int i = 0; i < kNumChannels; ++i)
   {
      Channel& channel = mChannels[i];
      std::string index = ofToString(i + 1);
      DROPDOWN(channel.mFunctionSelector, ("function" + index).c_str(), &channel.mFunction, 90);
      for (int j = 0; j < kNumParameters; ++j)
      {
         FLOATSLIDER(channel.mParameterSliders[j], ("knob" + ofToString(j + 1) + "_" + index).c_str(), &channel.mParameters[j], 0, 1);
      }
      UIBLOCK_NEWCOLUMN();
   }
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mVolumeSlider, "audio vol", &mVolume, 0, 2);
   ENDUIBLOCK(mWidth, mHeight);

   mHeight += 22;

   for (auto& channel : mChannels)
   {
      DropdownList* list = channel.mFunctionSelector;
      list->AddLabel("envelope", peaks::PROCESSOR_FUNCTION_ENVELOPE);
      list->AddLabel("lfo", peaks::PROCESSOR_FUNCTION_LFO);
      list->AddLabel("tap lfo", peaks::PROCESSOR_FUNCTION_TAP_LFO);
      list->AddLabel("bass drum", peaks::PROCESSOR_FUNCTION_BASS_DRUM);
      list->AddLabel("snare drum", peaks::PROCESSOR_FUNCTION_SNARE_DRUM);
      list->AddLabel("high hat", peaks::PROCESSOR_FUNCTION_HIGH_HAT);
      list->AddLabel("fm drum", peaks::PROCESSOR_FUNCTION_FM_DRUM);
      list->AddLabel("pulse shaper", peaks::PROCESSOR_FUNCTION_PULSE_SHAPER);
      list->AddLabel("pulse randomizer", peaks::PROCESSOR_FUNCTION_PULSE_RANDOMIZER);
      list->AddLabel("bouncing ball", peaks::PROCESSOR_FUNCTION_BOUNCING_BALL);
      list->AddLabel("mini sequencer", peaks::PROCESSOR_FUNCTION_MINI_SEQUENCER);
      list->AddLabel("number station", peaks::PROCESSOR_FUNCTION_NUMBER_STATION);
      channel.mOutput.Init(this, false);
   }
}

bool TriggerConverter::IsUnipolar(int function) const
{
   return function == peaks::PROCESSOR_FUNCTION_ENVELOPE ||
          function == peaks::PROCESSOR_FUNCTION_PULSE_SHAPER ||
          function == peaks::PROCESSOR_FUNCTION_PULSE_RANDOMIZER ||
          function == peaks::PROCESSOR_FUNCTION_BOUNCING_BALL;
}

void TriggerConverter::OnTransportAdvanced(float amount)
{
   PROFILER(TriggerConverter);

   if (!mEnabled)
      return;

   ComputeSliders(0);

   int bufferSize = gBufferSize;
   for (auto& channel : mChannels)
   {
      if ((int)channel.mGateBuffer.size() < bufferSize)
      {
         channel.mGateBuffer.resize(bufferSize);
         channel.mOutputBuffer.resize(bufferSize);
      }
   }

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
            //notes on C trigger channel 1, notes on C# trigger channel 2
            int channelIdx = event.mPitch % 12;
            if (channelIdx < kNumChannels && event.mPitch >= 0 && event.mPitch < 128)
            {
               Channel& channel = mChannels[channelIdx];
               bool on = event.mValue > 0;
               if (on != channel.mNoteHeld[event.mPitch])
               {
                  channel.mNoteHeld[event.mPitch] = on;
                  channel.mNumNotesHeld += on ? 1 : -1;
               }
            }
         }
         else
         {
            for (auto& channel : mChannels)
               channel.mPulseGateSamples = pulseGateLength;
         }
         ++eventIdx;
      }

      for (auto& channel : mChannels)
      {
         bool pulseHigh = channel.mPulseGateSamples > 0;
         if (channel.mPulseGateSamples > 0)
            --channel.mPulseGateSamples;
         channel.mGateBuffer[i] = (channel.mNumNotesHeld > 0 || pulseHigh) ? 1.0f : 0.0f;
      }
   }

   const float* inputs[kNumChannels];
   float* outputs[kNumChannels];
   for (int i = 0; i < kNumChannels; ++i)
   {
      inputs[i] = mChannels[i].mGateBuffer.data();
      outputs[i] = mChannels[i].mOutputBuffer.data();
   }
   mBlockProcessor.Process(inputs, outputs, bufferSize, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                           {
                              ProcessBlock(blockIn, blockOut, blockSize);
                           });

   for (auto& channel : mChannels)
   {
      bool unipolar = IsUnipolar(channel.mFunction);
      for (int i = 0; i < bufferSize; ++i)
      {
         float value = channel.mOutputBuffer[i];
         channel.mOutput.SetValue(i, std::clamp(unipolar ? value : value * .5f + .5f, 0.0f, 1.0f));
      }
   }
}

void TriggerConverter::ProcessBlock(const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize == kBlockSize);

   peaks::GateFlags gateFlags[kNumChannels][kBlockSize];
   for (int ch = 0; ch < kNumChannels; ++ch)
   {
      Channel& channel = mChannels[ch];
      for (int i = 0; i < kBlockSize; ++i)
         channel.mPreviousGateFlags = gateFlags[ch][i] = ToGateFlags(channel.mPreviousGateFlags, input[ch][i]);
   }
   //as on the hardware, channel 1 also sees channel 2's gate, which is used to reset the sequencer
   for (int i = 0; i < kBlockSize; ++i)
      gateFlags[0][i] |= gateFlags[1][i] << 4;

   for (int ch = 0; ch < kNumChannels; ++ch)
   {
      Channel& channel = mChannels[ch];
      peaks::Processors& processors = *mProcessors[ch];

      int function = std::clamp(channel.mFunction, 0, (int)peaks::PROCESSOR_FUNCTION_LAST - 1);
      bool functionChanged = function != channel.mAppliedFunction;
      if (functionChanged)
      {
         processors.set_function((peaks::ProcessorFunction)function);
         channel.mAppliedFunction = function;
      }

      uint16_t parameters[kNumParameters];
      for (int j = 0; j < kNumParameters; ++j)
         parameters[j] = (uint16_t)std::clamp((int)(channel.mParameters[j] * 65535), 0, 65535);
      //on the hardware, the hi-hat is reached by turning the tone and snappy knobs of the snare all the way up
      if (function == peaks::PROCESSOR_FUNCTION_HIGH_HAT)
         parameters[1] = parameters[2] = 65535;

      if (functionChanged || !std::equal(parameters, parameters + kNumParameters, channel.mAppliedParameters))
      {
         std::copy(parameters, parameters + kNumParameters, channel.mAppliedParameters);
         processors.CopyParameters(parameters, kNumParameters);
         processors.set_control_mode(peaks::CONTROL_MODE_FULL);
      }

      int16_t out[kBlockSize];
      processors.Process(gateFlags[ch], out, kBlockSize);
      for (int i = 0; i < kBlockSize; ++i)
         output[ch][i] = out[i] / 32768.0f;
   }
}

void TriggerConverter::Process(double time)
{
   IAudioReceiver* target = GetTarget();
   if (!mEnabled || target == nullptr || mChannels[0].mOutputBuffer.empty())
      return;

   SyncOutputBuffer(kNumChannels);
   int bufferSize = target->GetBuffer()->BufferSize();
   for (int ch = 0; ch < kNumChannels; ++ch)
   {
      float* out = target->GetBuffer()->GetChannel(ch);
      for (int i = 0; i < bufferSize; ++i)
      {
         float sample = mChannels[ch].mOutputBuffer[i] * mVolume;
         out[i] += sample;
         GetVizBuffer()->Write(sample, ch);
      }
   }
}

void TriggerConverter::PlayNote(NoteMessage note)
{
   mEvents.Add(note.time, note.velocity / 127.0f, 0, note.pitch, note.modulation);
}

void TriggerConverter::OnPulse(double time, float velocity, int flags)
{
   mEvents.Add(time, velocity, 1);
}

void TriggerConverter::PostRepatch(PatchCableSource* cableSource, bool fromUserClick)
{
   for (auto& channel : mChannels)
   {
      if (channel.mOutput.GetCableSource() == cableSource)
         channel.mOutput.UpdateControl();
   }
}

void TriggerConverter::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mVolumeSlider->Draw();
   GetPatchCableSource()->SetManualPosition(mWidth - 10, mHeight - 30);

   for (int i = 0; i < kNumChannels; ++i)
   {
      Channel& channel = mChannels[i];
      channel.mFunctionSelector->Draw();
      for (auto* slider : channel.mParameterSliders)
         slider->Draw();

      float x, y, w, h;
      channel.mFunctionSelector->GetPosition(x, y, K(local));
      float centerX = x + 55;
      DrawEurorackOutputLabel(channel.mOutput.GetCableSource(), ("out" + ofToString(i + 1)).c_str(), centerX, mHeight);

      float value = channel.mOutput.GetLastValue();
      ofPushStyle();
      ofFill();
      ofSetColor(0, 200, 255, gModuleDrawAlpha * .7f);
      ofRect(centerX - 30, mHeight - 4 - 12 * value, 4, 12 * value, 0);
      ofPopStyle();
   }
}
