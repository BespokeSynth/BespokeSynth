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

    TriggerConverter.h
    Created: 12 Oct 2026

    two channels that turn triggers into envelopes, lfos, drum sounds,
    sequences and more, built on the open source "peaks" firmware DSP code by
    Emilie Gillet (MIT license, see libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include "IAudioSource.h"
#include "IDrawableModule.h"
#include "IAudioPoller.h"
#include "INoteReceiver.h"
#include "IPulseReceiver.h"
#include "Slider.h"
#include "DropdownList.h"
#include "EurorackUtils.h"

#include <array>
#include <memory>
#include <vector>

namespace peaks
{
   class Processors;
}

class TriggerConverter : public IAudioSource, public IDrawableModule, public IAudioPoller, public INoteReceiver, public IPulseReceiver, public IFloatSliderListener, public IDropdownListener
{
public:
   TriggerConverter();
   virtual ~TriggerConverter();
   static IDrawableModule* Create() { return new TriggerConverter(); }
   static bool AcceptsAudio() { return false; }
   static bool AcceptsNotes() { return true; }
   static bool AcceptsPulses() { return true; }

   void Init() override;
   void CreateUIControls() override;

   //IAudioSource
   void Process(double time) override;
   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //IAudioPoller
   void OnTransportAdvanced(float amount) override;

   //INoteReceiver
   void PlayNote(NoteMessage note) override;
   void SendCC(int control, int value, int voiceIdx = -1) override {}

   //IPulseReceiver
   void OnPulse(double time, float velocity, int flags) override;

   void PostRepatch(PatchCableSource* cableSource, bool fromUserClick) override;

   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override {}

   bool IsEnabled() const override { return mEnabled; }

private:
   static constexpr int kNumChannels = 2;
   static constexpr int kNumParameters = 4;

   struct Channel
   {
      int mFunction{ 0 };
      int mAppliedFunction{ -1 };
      float mParameters[kNumParameters]{ .5f, .5f, .5f, .5f };
      uint16_t mAppliedParameters[kNumParameters]{};
      DropdownList* mFunctionSelector{ nullptr };
      FloatSlider* mParameterSliders[kNumParameters]{};
      EurorackModulatorOutput mOutput;
      std::vector<float> mOutputBuffer;
      std::vector<float> mGateBuffer;
      bool mNoteHeld[128]{};
      int mNumNotesHeld{ 0 };
      int mPulseGateSamples{ 0 };
      uint8_t mPreviousGateFlags{ 0 };
   };

   //IDrawableModule
   void DrawModule() override;

   void ProcessBlock(const float* const* input, float* const* output, int blockSize);
   bool IsUnipolar(int function) const;

   std::array<Channel, kNumChannels> mChannels;
   std::unique_ptr<peaks::Processors> mProcessors[kNumChannels];
   EurorackBlockProcessor mBlockProcessor;
   EurorackEventQueue mEvents;
   std::vector<EurorackEvent> mEventScratch;
   float mVolume{ 1 };
   FloatSlider* mVolumeSlider{ nullptr };
};
