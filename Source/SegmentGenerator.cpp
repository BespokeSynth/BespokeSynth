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

    SegmentGenerator.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "SegmentGenerator.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "PatchCableSource.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include "stages/segment_generator.h"
#include "stmlib/dsp/hysteresis_quantizer.h"

#include <algorithm>

namespace
{
   const int kBlockSize = 8;
   const float kPulseGateMs = 2;
}

SegmentGenerator::SegmentGenerator()
{
   for (int i = 0; i < kNumChannels; ++i)
   {
      mQuantizers[i] = MakeEurorackObject<stmlib::HysteresisQuantizer2>();
      mGenerators[i] = MakeEurorackObject<stages::SegmentGenerator>();
      mGenerators[i]->Init(mQuantizers[i].get());
   }
   mChannels[0].mGate = true;
   mBlockProcessor.Init(kNumChannels, kNumChannels, stages::kSampleRate, kBlockSize);
   mEventScratch.reserve(256);
}

SegmentGenerator::~SegmentGenerator()
{
   TheTransport->RemoveAudioPoller(this);
}

void SegmentGenerator::Init()
{
   IDrawableModule::Init();
   TheTransport->AddAudioPoller(this);
}

void SegmentGenerator::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 60);
   for (int i = 0; i < kNumChannels; ++i)
   {
      Channel& channel = mChannels[i];
      std::string index = ofToString(i + 1);
      DROPDOWN(channel.mTypeSelector, ("type" + index).c_str(), &channel.mType, 45);
      CHECKBOX(channel.mGateCheckbox, ("gate" + index).c_str(), &channel.mGate);
      CHECKBOX(channel.mLoopCheckbox, ("loop" + index).c_str(), &channel.mLoop);
      FLOATSLIDER(channel.mPrimarySlider, ("slider" + index).c_str(), &channel.mPrimary, 0, 1);
      FLOATSLIDER(channel.mSecondarySlider, ("pot" + index).c_str(), &channel.mSecondary, 0, 1);
      UIBLOCK_NEWCOLUMN();
   }
   UIBLOCK_NEWLINE();
   ENDUIBLOCK(mWidth, mHeight);

   mAudioOutputSelector = new DropdownList(this, "audio out", 3, mHeight + 2, &mAudioOutput, 30);
   mHeight += 40;

   for (auto& channel : mChannels)
   {
      channel.mTypeSelector->AddLabel("ramp", stages::segment::TYPE_RAMP);
      channel.mTypeSelector->AddLabel("step", stages::segment::TYPE_STEP);
      channel.mTypeSelector->AddLabel("hold", stages::segment::TYPE_HOLD);
      channel.mTypeSelector->AddLabel("alt", stages::segment::TYPE_ALT);
      channel.mOutput.Init(this, false);
   }
   for (int i = 0; i < kNumChannels; ++i)
      mAudioOutputSelector->AddLabel(ofToString(i + 1), i);
}

void SegmentGenerator::ConfigureIfNeeded()
{
   uint32_t signature = 0;
   for (int i = 0; i < kNumChannels; ++i)
   {
      const Channel& channel = mChannels[i];
      uint32_t bits = (std::clamp(channel.mType, 0, 3)) | (channel.mLoop ? 4 : 0) | (channel.mGate ? 8 : 0);
      signature |= bits << (i * 4);
   }
   if (signature == mConfigurationSignature)
      return;

   mConfigurationSignature = signature;
   mNumBindings = 0;

   //group channels the way the hardware does: a channel with a gate input starts a group of segments,
   //which extends over the following channels that have no gate input
   int lastGatedChannel = -1;
   for (int i = 0; i < kNumChannels; ++i)
   {
      if (!mChannels[i].mGate)
      {
         if (lastGatedChannel >= 0)
         {
            mGenerators[i]->ConfigureSlave(i - lastGatedChannel);
         }
         else
         {
            stages::segment::Configuration configuration;
            configuration.type = (stages::segment::Type)std::clamp(mChannels[i].mType, 0, 3);
            configuration.loop = mChannels[i].mLoop;
            mGenerators[i]->ConfigureSingleSegment(false, configuration);
            mBindings[mNumBindings++] = { i, i, 0 };
         }
      }
      else
      {
         lastGatedChannel = i;
         stages::segment::Configuration configurations[kNumChannels];
         int numSegments = 0;
         do
         {
            configurations[numSegments].type = (stages::segment::Type)std::clamp(mChannels[i + numSegments].mType, 0, 3);
            configurations[numSegments].loop = mChannels[i + numSegments].mLoop;
            mBindings[mNumBindings++] = { i, i + numSegments, numSegments };
            ++numSegments;
         } while (i + numSegments < kNumChannels && !mChannels[i + numSegments].mGate);

         //the alt mode is only available for single segments
         if (numSegments != 1)
         {
            for (int j = 0; j < numSegments; ++j)
            {
               if (configurations[j].type == stages::segment::TYPE_ALT)
                  configurations[j].type = stages::segment::TYPE_RAMP;
            }
         }
         mGenerators[i]->Configure(true, configurations, numSegments);
      }
   }
}

void SegmentGenerator::OnTransportAdvanced(float amount)
{
   PROFILER(SegmentGenerator);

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
            //notes are routed to the gate of a channel by pitch class (C to F)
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
            //pulses go to the first channel with a gate input
            for (auto& channel : mChannels)
            {
               if (channel.mGate)
               {
                  channel.mPulseGateSamples = pulseGateLength;
                  break;
               }
            }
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
      for (int i = 0; i < bufferSize; ++i)
         channel.mOutput.SetValue(i, std::clamp(channel.mOutputBuffer[i], 0.0f, 1.0f));
   }
}

void SegmentGenerator::ProcessBlock(const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize == kBlockSize);

   ConfigureIfNeeded();

   for (int i = 0; i < mNumBindings; ++i)
   {
      const Binding& binding = mBindings[i];
      mGenerators[binding.mGenerator]->set_segment_parameters(binding.mDestination, mChannels[binding.mSource].mPrimary, mChannels[binding.mSource].mSecondary);
   }

   stmlib::GateFlags noGate[kBlockSize]{};
   stages::SegmentGenerator::Output out[kBlockSize];
   for (int ch = 0; ch < kNumChannels; ++ch)
   {
      Channel& channel = mChannels[ch];
      stmlib::GateFlags gateFlags[kBlockSize];
      for (int i = 0; i < kBlockSize; ++i)
         channel.mPreviousGateFlags = gateFlags[i] = ToGateFlags(channel.mPreviousGateFlags, input[ch][i]);

      //slaves read the output of the preceding generator in the shared output buffer, so channels must be processed in order
      channel.mActive = mGenerators[ch]->Process(channel.mGate ? gateFlags : noGate, out, kBlockSize);
      for (int i = 0; i < kBlockSize; ++i)
         output[ch][i] = out[i].value;
   }
}

void SegmentGenerator::Process(double time)
{
   IAudioReceiver* target = GetTarget();
   if (!mEnabled || target == nullptr || mChannels[0].mOutputBuffer.empty())
      return;

   SyncOutputBuffer(1);
   int bufferSize = target->GetBuffer()->BufferSize();
   const std::vector<float>& source = mChannels[std::clamp(mAudioOutput, 0, kNumChannels - 1)].mOutputBuffer;
   float* out = target->GetBuffer()->GetChannel(0);
   const float kDCBlockCoefficient = .999f;
   for (int i = 0; i < bufferSize; ++i)
   {
      //outputs are 0-8V on the hardware. scale so that 5V is full scale, and remove dc
      float sample = source[i] * 8.0f / 5.0f;
      mDCBlockState = mDCBlockState * kDCBlockCoefficient + sample * (1 - kDCBlockCoefficient);
      sample -= mDCBlockState;
      out[i] += sample;
      GetVizBuffer()->Write(sample, 0);
   }
}

void SegmentGenerator::PlayNote(NoteMessage note)
{
   mEvents.Add(note.time, note.velocity / 127.0f, 0, note.pitch, note.modulation);
}

void SegmentGenerator::OnPulse(double time, float velocity, int flags)
{
   mEvents.Add(time, velocity, 1);
}

void SegmentGenerator::PostRepatch(PatchCableSource* cableSource, bool fromUserClick)
{
   for (auto& channel : mChannels)
   {
      if (channel.mOutput.GetCableSource() == cableSource)
         channel.mOutput.UpdateControl();
   }
}

void SegmentGenerator::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mAudioOutputSelector->Draw();
   GetPatchCableSource()->SetManualPosition(110, mHeight - 30);

   for (int i = 0; i < kNumChannels; ++i)
   {
      Channel& channel = mChannels[i];
      channel.mTypeSelector->Draw();
      channel.mGateCheckbox->Draw();
      channel.mLoopCheckbox->Draw();
      channel.mPrimarySlider->Draw();
      channel.mSecondarySlider->Draw();

      float x, y, w, h;
      channel.mSecondarySlider->GetPosition(x, y, K(local));
      channel.mSecondarySlider->GetDimensions(w, h);
      float centerX = x + w / 2;
      float value = channel.mOutput.GetLastValue();
      ofPushStyle();
      ofFill();
      ofSetColor(channel.mActive ? ofColor(0, 255, 100) : ofColor(0, 200, 255), gModuleDrawAlpha * .7f);
      ofRect(x, y + h + 3, w * value, 4, 0);
      ofPopStyle();
      DrawEurorackOutputLabel(channel.mOutput.GetCableSource(), ofToString(i + 1).c_str(), centerX, mHeight);
   }
}
