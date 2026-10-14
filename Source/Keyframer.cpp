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

    Keyframer.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "Keyframer.h"
#include "SynthGlobals.h"
#include "ModularSynth.h"
#include "PatchCableSource.h"
#include "Profiler.h"
#include "UIControlMacros.h"
#include "FileStream.h"

#include "frames/keyframer.h"
#include "frames/poly_lfo.h"
#include "frames/resources.h"

#include <algorithm>

namespace
{
   const float kPolyLFOSampleRate = 32000; //the dac refresh rate of the hardware
   const int kPolyLFOBlockSize = 8;
   const uint16_t kKeyframeTolerance = 1024;
   const float kTimelineHeight = 50;
}

Keyframer::Keyframer()
{
   mKeyframer = std::make_unique<frames::Keyframer>();
   memset((void*)mKeyframer.get(), 0, sizeof(frames::Keyframer));
   mKeyframer->Init();
   for (int i = 0; i < kNumChannels; ++i)
   {
      mKeyframer->mutable_settings(i)->easing_curve = frames::EASING_CURVE_LINEAR;
      mKeyframer->mutable_settings(i)->response = 0;
   }
   mKeyframer->Clear();
   mPolyLFO = std::make_unique<frames::PolyLfo>();
   mPolyLFO->Init();
   mPolyLFOProcessor.Init(0, kNumChannels, kPolyLFOSampleRate, kPolyLFOBlockSize);
   mEventScratch.reserve(256);
}

Keyframer::~Keyframer()
{
   TheTransport->RemoveAudioPoller(this);
}

void Keyframer::Init()
{
   IDrawableModule::Init();
   TheTransport->AddAudioPoller(this);
}

void Keyframer::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 250);
   FLOATSLIDER(mFrameSlider, "frame", &mFrame, 0, 1);
   DROPDOWN(mModeSelector, "mode", &mMode, 80);
   UIBLOCK_SHIFTRIGHT();
   BUTTON(mAddButton, "add");
   UIBLOCK_SHIFTRIGHT();
   BUTTON(mRemoveButton, "remove");
   UIBLOCK_SHIFTRIGHT();
   BUTTON(mClearButton, "clear");
   UIBLOCK_NEWLINE();
   UIBLOCK_SHIFTY(kTimelineHeight + 4);
   UIBLOCK_PUSHSLIDERWIDTH(120);
   for (int i = 0; i < kNumChannels; ++i)
   {
      Channel& channel = mChannels[i];
      std::string index = ofToString(i + 1);
      FLOATSLIDER(channel.mValueSlider, ("ch" + index).c_str(), &channel.mValue, 0, 1);
      UIBLOCK_SHIFTRIGHT();
      DROPDOWN(channel.mEasingSelector, ("easing" + index).c_str(), &channel.mEasing, 60);
      UIBLOCK_SHIFTRIGHT();
      UIBLOCK_PUSHSLIDERWIDTH(60);
      FLOATSLIDER(channel.mResponseSlider, ("response" + index).c_str(), &channel.mResponse, 0, 1);
      UIBLOCK_POPSLIDERWIDTH();
      UIBLOCK_NEWLINE();
   }
   ENDUIBLOCK(mWidth, mHeight);

   mHeight += 22;

   mModeSelector->AddLabel("keyframer", kMode_Keyframer);
   mModeSelector->AddLabel("sequencer", kMode_Sequencer);
   mModeSelector->AddLabel("poly lfo", kMode_PolyLFO);

   for (auto& channel : mChannels)
   {
      channel.mEasingSelector->AddLabel("step", frames::EASING_CURVE_STEP);
      channel.mEasingSelector->AddLabel("linear", frames::EASING_CURVE_LINEAR);
      channel.mEasingSelector->AddLabel("in quartic", frames::EASING_CURVE_IN_QUARTIC);
      channel.mEasingSelector->AddLabel("out quartic", frames::EASING_CURVE_OUT_QUARTIC);
      channel.mEasingSelector->AddLabel("sine", frames::EASING_CURVE_SINE);
      channel.mEasingSelector->AddLabel("bounce", frames::EASING_CURVE_BOUNCE);
      channel.mOutput.Init(this, false);
   }

   mTriggerCable = new PatchCableSource(this, kConnectionType_Pulse);
   AddPatchCableSource(mTriggerCable);
}

uint16_t Keyframer::GetTimestamp() const
{
   return (uint16_t)std::clamp((int)(mFrame * 65535), 0, 65535);
}

int Keyframer::FindKeyframeAtPlayhead() const
{
   return mKeyframer->FindNearestKeyframe(GetTimestamp(), kKeyframeTolerance);
}

float Keyframer::ApplyResponse(float level, float response) const
{
   //blend between linear and exponential response, as the hardware does for its vcas
   int sample = std::clamp((int)(level * 65535), 0, 65535);
   int exponential = frames::lut_exponential[sample >> 8];
   int balance = frames::lut_response_balance[std::clamp((int)(response * 255), 0, 255)];
   sample = sample + ((exponential - sample) * balance >> 15);
   return std::clamp(sample / 65535.0f, 0.0f, 1.0f);
}

void Keyframer::OnTransportAdvanced(float amount)
{
   PROFILER(Keyframer);

   if (!mEnabled)
      return;

   int bufferSize = gBufferSize;
   for (auto& channel : mChannels)
   {
      if ((int)channel.mOutputBuffer.size() < bufferSize)
         channel.mOutputBuffer.resize(bufferSize);
   }

   mEvents.Collect(gTime, bufferSize, mEventScratch);
   size_t eventIdx = 0;

   if (mMode == kMode_PolyLFO)
   {
      ComputeSliders(0);
      mPolyLFO->set_shape((uint16_t)std::clamp((int)(mChannels[0].mValue * 65535), 0, 65535));
      mPolyLFO->set_shape_spread((uint16_t)std::clamp((int)(mChannels[1].mValue * 65535), 0, 65535));
      mPolyLFO->set_spread((uint16_t)std::clamp((int)(mChannels[2].mValue * 65535), 0, 65535));
      mPolyLFO->set_coupling((uint16_t)std::clamp((int)(mChannels[3].mValue * 65535), 0, 65535));

      float* outputs[kNumChannels];
      for (int ch = 0; ch < kNumChannels; ++ch)
         outputs[ch] = mChannels[ch].mOutputBuffer.data();
      mPolyLFOProcessor.Process(nullptr, outputs, bufferSize, [this](const float* const*, float* const* blockOut, int blockSize)
                                {
                                   RenderPolyLFOBlock(blockOut, blockSize);
                                });
      for (auto& channel : mChannels)
      {
         for (int i = 0; i < bufferSize; ++i)
            channel.mOutput.SetValue(i, std::clamp(channel.mOutputBuffer[i] * .5f + .5f, 0.0f, 1.0f));
      }
      return;
   }

   for (int ch = 0; ch < kNumChannels; ++ch)
      mKeyframer->mutable_settings(ch)->easing_curve = (frames::EasingCurve)std::clamp(mChannels[ch].mEasing, 0, (int)frames::EASING_CURVE_BOUNCE);

   for (int i = 0; i < bufferSize; ++i)
   {
      ComputeSliders(i);

      while (eventIdx < mEventScratch.size() && mEventScratch[eventIdx].mSampleOffset <= i)
      {
         //in sequencer mode, pulses step through the keyframes
         ++mSequencerStep;
         ++eventIdx;
      }

      uint16_t timestamp = GetTimestamp();
      int numKeyframes = mKeyframer->num_keyframes();
      if (mMode == kMode_Sequencer && numKeyframes > 0)
      {
         if (mSequencerStep >= numKeyframes)
            mSequencerStep = 0;
         timestamp = mKeyframer->keyframe(mSequencerStep).timestamp;
      }

      for (int ch = 0; ch < kNumChannels; ++ch)
         mKeyframer->set_immediate(ch, (uint16_t)std::clamp((int)(mChannels[ch].mValue * 65535), 0, 65535));
      mKeyframer->Evaluate(timestamp);

      for (int ch = 0; ch < kNumChannels; ++ch)
         mChannels[ch].mOutput.SetValue(i, ApplyResponse(mKeyframer->level(ch) / 65535.0f, mChannels[ch].mResponse));

      //fire a trigger when passing a keyframe, as the hardware does
      int position = mKeyframer->position();
      if (position != mPreviousPosition)
      {
         mPreviousPosition = position;
         if (mCanFireTrigger)
         {
            DispatchPulse(mTriggerCable, gTime + i * gInvSampleRateMs, 1, 0);
            mCanFireTrigger = false;
         }
      }
      int nearestKeyframe = mKeyframer->nearest_keyframe();
      if (nearestKeyframe != mPreviousNearestKeyframe)
      {
         mPreviousNearestKeyframe = nearestKeyframe;
         mCanFireTrigger = true;
      }
   }
}

void Keyframer::RenderPolyLFOBlock(float* const* output, int blockSize)
{
   int32_t frequency = std::clamp((int)(mFrame * 65535), 0, 65535);
   for (int i = 0; i < blockSize; ++i)
   {
      mPolyLFO->Render(frequency);
      for (int ch = 0; ch < kNumChannels; ++ch)
         output[ch][i] = mPolyLFO->value(ch) / 32768.0f;
   }
}

void Keyframer::FloatSliderUpdated(FloatSlider* slider, float oldVal, double time)
{
   if (mMode == kMode_PolyLFO)
      return;

   //moving a channel slider while the playhead is on a keyframe edits that keyframe
   for (int ch = 0; ch < kNumChannels; ++ch)
   {
      if (slider == mChannels[ch].mValueSlider)
      {
         int keyframe = FindKeyframeAtPlayhead();
         if (keyframe >= 0)
            mKeyframer->mutable_keyframe(keyframe)->values[ch] = (uint16_t)std::clamp((int)(mChannels[ch].mValue * 65535), 0, 65535);
      }
   }
}

void Keyframer::ButtonClicked(ClickButton* button, double time)
{
   if (button == mAddButton)
   {
      uint16_t values[kNumChannels];
      for (int ch = 0; ch < kNumChannels; ++ch)
         values[ch] = (uint16_t)std::clamp((int)(mChannels[ch].mValue * 65535), 0, 65535);
      mKeyframer->AddKeyframe(GetTimestamp(), values);
   }
   if (button == mRemoveButton)
   {
      int keyframe = FindKeyframeAtPlayhead();
      if (keyframe >= 0)
         mKeyframer->RemoveKeyframe(mKeyframer->keyframe(keyframe).timestamp);
   }
   if (button == mClearButton)
   {
      mKeyframer->Clear();
   }
}

void Keyframer::OnPulse(double time, float velocity, int flags)
{
   mEvents.Add(time, velocity, 1);
}

void Keyframer::PostRepatch(PatchCableSource* cableSource, bool fromUserClick)
{
   for (auto& channel : mChannels)
   {
      if (channel.mOutput.GetCableSource() == cableSource)
         channel.mOutput.UpdateControl();
   }
}

void Keyframer::SaveState(FileStreamOut& out)
{
   out << GetModuleSaveStateRev();

   IDrawableModule::SaveState(out);

   int numKeyframes = mKeyframer->num_keyframes();
   out << numKeyframes;
   for (int i = 0; i < numKeyframes; ++i)
   {
      const frames::Keyframe& keyframe = mKeyframer->keyframe(i);
      out << (int)keyframe.timestamp;
      for (int ch = 0; ch < kNumChannels; ++ch)
         out << (int)keyframe.values[ch];
   }
}

void Keyframer::LoadState(FileStreamIn& in, int rev)
{
   IDrawableModule::LoadState(in, rev);

   LoadStateValidate(rev <= GetModuleSaveStateRev());

   mKeyframer->Clear();
   int numKeyframes;
   in >> numKeyframes;
   for (int i = 0; i < numKeyframes; ++i)
   {
      int timestamp;
      in >> timestamp;
      uint16_t values[kNumChannels];
      for (int ch = 0; ch < kNumChannels; ++ch)
      {
         int value;
         in >> value;
         values[ch] = (uint16_t)value;
      }
      mKeyframer->AddKeyframe((uint16_t)timestamp, values);
   }
}

void Keyframer::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mFrameSlider->Draw();
   mModeSelector->Draw();
   mAddButton->Draw();
   mRemoveButton->Draw();
   mClearButton->Draw();
   for (auto& channel : mChannels)
   {
      channel.mValueSlider->Draw();
      channel.mEasingSelector->Draw();
      channel.mResponseSlider->Draw();
   }

   float x, y, w, h;
   mModeSelector->GetPosition(x, y, K(local));
   mModeSelector->GetDimensions(w, h);
   float timelineX = 3;
   float timelineY = y + h + 2;
   float timelineW = mWidth - 6;

   ofPushStyle();
   ofNoFill();
   ofSetColor(100, 100, 100, gModuleDrawAlpha);
   ofRect(timelineX, timelineY, timelineW, kTimelineHeight, 0);

   const ofColor kChannelColors[kNumChannels] = { ofColor(255, 80, 80), ofColor(255, 220, 0), ofColor(0, 220, 120), ofColor(80, 140, 255) };
   int numKeyframes = mKeyframer->num_keyframes();
   if (mMode != kMode_PolyLFO && numKeyframes > 0)
   {
      for (int ch = 0; ch < kNumChannels; ++ch)
      {
         ofSetColor(kChannelColors[ch], gModuleDrawAlpha * .8f);
         ofBeginShape();
         for (int k = 0; k < numKeyframes; ++k)
         {
            const frames::Keyframe& keyframe = mKeyframer->keyframe(k);
            if (k == 0)
               ofVertex(timelineX, timelineY + kTimelineHeight * (1 - keyframe.values[ch] / 65535.0f));
            ofVertex(timelineX + timelineW * keyframe.timestamp / 65535.0f, timelineY + kTimelineHeight * (1 - keyframe.values[ch] / 65535.0f));
            if (k == numKeyframes - 1)
               ofVertex(timelineX + timelineW, timelineY + kTimelineHeight * (1 - keyframe.values[ch] / 65535.0f));
         }
         ofEndShape(false);
      }
      ofSetColor(255, 255, 255, gModuleDrawAlpha * .5f);
      for (int k = 0; k < numKeyframes; ++k)
      {
         float keyframeX = timelineX + timelineW * mKeyframer->keyframe(k).timestamp / 65535.0f;
         ofLine(keyframeX, timelineY, keyframeX, timelineY + kTimelineHeight);
      }
   }

   float playheadX = timelineX + timelineW * mFrame;
   ofSetColor(255, 255, 255, gModuleDrawAlpha);
   ofSetLineWidth(2);
   ofLine(playheadX, timelineY, playheadX, timelineY + kTimelineHeight);
   ofPopStyle();

   float spacing = mWidth / 6;
   for (int ch = 0; ch < kNumChannels; ++ch)
      DrawEurorackOutputLabel(mChannels[ch].mOutput.GetCableSource(), ("ch" + ofToString(ch + 1)).c_str(), spacing * (ch + 1), mHeight);
   DrawEurorackOutputLabel(mTriggerCable, "trig", spacing * 5, mHeight);
}
