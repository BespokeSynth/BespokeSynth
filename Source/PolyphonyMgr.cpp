/**
    bespoke synth, a software modular synthesizer
    Copyright (C) 2021 Ryan Challinor (contact: awwbees@gmail.com)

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
//
//  PolyphonyMgr.cpp
//  additiveSynth
//
//  Created by Ryan Challinor on 11/20/12.
//
//

#include "PolyphonyMgr.h"
#include "IMidiVoice.h"
#include "SynthGlobals.h"
#include "Profiler.h"

ChannelBuffer gMidiVoiceWorkChannelBuffer(kWorkBufferSize);

PolyphonyMgr::PolyphonyMgr(IDrawableModule* owner)
: mOwner(owner)
{
}

void PolyphonyMgr::Init(VoiceConstructor type, IVoiceParams* params)
{
   for (int i = 0; i < kNumVoices; ++i)
   {
      mVoices[i].mVoice = type(mOwner);
      mVoices[i].mVoice->SetVoiceParams(params);
   }
}

int PolyphonyMgr::Start(double time, int pitch, float amount, int voiceIdx, ModulationParameters modulation)
{
   assert(voiceIdx < kNumVoices);

   //the incoming voice index (e.g. an MPE channel) can be beyond our voice limit, so map it onto one of our voices
   const int noteVoiceIdx = voiceIdx;
   voiceIdx = -1;

   bool preserveVoice = false;
   if (noteVoiceIdx != -1) //we specified a voice
   {
      for (int i = 0; i < mVoiceLimit; ++i)
      {
         if (mVoices[i].mNoteVoiceIdx == noteVoiceIdx && mVoices[i].mPitch != -1) //there is a note playing from that voice
         {
            voiceIdx = i;
            preserveVoice = true;
            break;
         }
      }
   }

   if (voiceIdx == -1) //need a new voice
   {
      for (int i = 0; i < mVoiceLimit; ++i)
      {
         int check = (i + mLastVoice + 1) % mVoiceLimit; //try to keep incrementing through list to allow old voices to finish
         if (mVoices[check].mPitch == -1)
         {
            voiceIdx = check;
            break;
         }
      }
   }

   if (voiceIdx == -1) //all used
   {
      if (mAllowStealing)
      {
         double oldest = mVoices[0].mTime;
         int oldestIndex = 0;
         for (int i = 1; i < mVoiceLimit; ++i)
         {
            if (mVoices[i].mTime < oldest)
            {
               oldest = mVoices[i].mTime;
               oldestIndex = i;
            }
         }
         voiceIdx = oldestIndex;
      }
      else
      {
         return voiceIdx;
      }
   }

   assert(mVoices[voiceIdx].mVoice);
   IMidiVoice& voice = *mVoices[voiceIdx].mVoice;
   if (!voice.IsDone(time) && (!preserveVoice || modulation.pan != voice.GetPan()))
   {
      //ofLog() << "fading stolen voice " << voiceIdx << " at " << time;
      FadeOutVoice(time, voice);
   }
   if (!preserveVoice)
      voice.ClearVoice();
   voice.SetPitch(pitch);
   voice.SetModulators(modulation);
   voice.Start(time, amount);
   voice.SetPan(modulation.pan);
   mLastVoice = voiceIdx;

   mVoices[voiceIdx].mPitch = pitch;
   mVoices[voiceIdx].mTime = time;
   mVoices[voiceIdx].mNoteOn = true;
   mVoices[voiceIdx].mNoteVoiceIdx = noteVoiceIdx;

   return voiceIdx;
}

void PolyphonyMgr::FadeOutVoice(double time, IMidiVoice& voice)
{
   mFadeOutWorkBuffer.Clear();
   voice.Process(time, &mFadeOutWorkBuffer, mOversampling);
   for (int i = 0; i < kVoiceFadeSamples; ++i)
   {
      float fade = 1 - (float(i) / kVoiceFadeSamples);
      for (int ch = 0; ch < mFadeOutBuffer.NumActiveChannels(); ++ch)
         mFadeOutBuffer.GetChannel(ch)[(i + mFadeOutBufferPos) % kVoiceFadeSamples] += mFadeOutWorkBuffer.GetChannel(ch)[i] * fade;
   }
}

void PolyphonyMgr::Stop(double time, int pitch, int voiceIdx)
{
   if (voiceIdx != -1)
   {
      //map the incoming voice index onto the voice that it started
      const int noteVoiceIdx = voiceIdx;
      voiceIdx = -1;
      for (int i = 0; i < mVoiceLimit; ++i)
      {
         if (mVoices[i].mNoteVoiceIdx == noteVoiceIdx && mVoices[i].mPitch == pitch && mVoices[i].mNoteOn)
         {
            voiceIdx = i;
            break;
         }
      }
   }
   else
   {
      double oldest = std::numeric_limits<double>::max();
      for (int i = 0; i < mVoiceLimit; ++i)
      {
         if (mVoices[i].mPitch == pitch && mVoices[i].mNoteOn && mVoices[i].mTime < oldest)
         {
            oldest = mVoices[i].mTime;
            voiceIdx = i;
         }
      }
   }
   if (voiceIdx > -1 && mVoices[voiceIdx].mPitch == pitch && mVoices[voiceIdx].mNoteOn)
   {
      mVoices[voiceIdx].mVoice->Stop(time);
      mVoices[voiceIdx].mNoteOn = false;
   }
}

void PolyphonyMgr::KillAll()
{
   for (int i = 0; i < kNumVoices; ++i)
   {
      mVoices[i].mVoice->ClearVoice();
      mVoices[i].mNoteOn = false;
      mVoices[i].mNoteVoiceIdx = -1;
   }
}

void PolyphonyMgr::Process(double time, ChannelBuffer* out, int bufferSize)
{
   PROFILER(PolyphonyMgr);

   mFadeOutBuffer.SetNumActiveChannels(out->NumActiveChannels());
   mFadeOutWorkBuffer.SetNumActiveChannels(out->NumActiveChannels());

   //free any voices that are beyond the voice limit, which happens when the limit is lowered while they're playing
   for (int i = mVoiceLimit; i < kNumVoices; ++i)
   {
      if (mVoices[i].mPitch != -1)
      {
         if (!mVoices[i].mVoice->IsDone(time))
            FadeOutVoice(time, *mVoices[i].mVoice);
         mVoices[i].mVoice->ClearVoice();
         mVoices[i].mPitch = -1;
         mVoices[i].mNoteOn = false;
         mVoices[i].mActivity = 0;
         mVoices[i].mNoteVoiceIdx = -1;
      }
   }

   float debugRef = 0;
   for (int i = 0; i < mVoiceLimit; ++i)
   {
      if (mVoices[i].mPitch != -1)
      {
         mVoices[i].mVoice->Process(time, out, mOversampling);

         float testSample = out->GetChannel(0)[0];
         mVoices[i].mActivity = testSample - debugRef;

         if (!mVoices[i].mNoteOn && mVoices[i].mVoice->IsDone(time))
            mVoices[i].mPitch = -1;

         debugRef = testSample;
      }
   }

   for (int ch = 0; ch < out->NumActiveChannels(); ++ch)
   {
      for (int i = 0; i < bufferSize; ++i)
      {
         int fadeOutIdx = (i + mFadeOutBufferPos) % kVoiceFadeSamples;
         out->GetChannel(ch)[i] += mFadeOutBuffer.GetChannel(ch)[fadeOutIdx];
         mFadeOutBuffer.GetChannel(ch)[fadeOutIdx] = 0;
      }
   }

   mFadeOutBufferPos += bufferSize;
}

void PolyphonyMgr::DrawDebug(float x, float y)
{
   ofPushMatrix();
   ofPushStyle();
   ofTranslate(x, y);
   for (int i = 0; i < kNumVoices; ++i)
   {
      if (mVoices[i].mPitch == -1)
         ofSetColor(100, 100, 100);
      else if (mVoices[i].mNoteOn)
         ofSetColor(0, 255, 0);
      else
         ofSetColor(255, 0, 0);
      std::string outputLine = "voice " + ofToString(i);
      if (mVoices[i].mPitch == -1)
         outputLine += " unused";
      else
         outputLine += " used: " + ofToString(mVoices[i].mPitch) + (mVoices[i].mNoteOn ? " (note on)" : " (note off)");
      outputLine += "   " + ofToString(mVoices[i].mActivity, 3);
      DrawTextNormal(outputLine, 0, i * 18);
   }
   ofPopStyle();
   ofPopMatrix();
}
