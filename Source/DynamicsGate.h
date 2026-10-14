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

    DynamicsGate.h
    Created: 12 Oct 2026

    vca + lowpass gate controlled by envelope, vactrol, follower, compressor,
    filter and lorenz functions, built on the open source "streams" firmware
    DSP code by Emilie Gillet (MIT license, see libs/eurorack/README.md). the
    analog vca and filter of the hardware are modeled here.

  ==============================================================================
*/

#pragma once

#include "IAudioProcessor.h"
#include "IDrawableModule.h"
#include "INoteReceiver.h"
#include "IPulseReceiver.h"
#include "Slider.h"
#include "Checkbox.h"
#include "DropdownList.h"
#include "EurorackUtils.h"

#include <memory>
#include <vector>

namespace streams
{
   class Processor;
}

class DynamicsGate : public IAudioProcessor, public IDrawableModule, public INoteReceiver, public IPulseReceiver, public IFloatSliderListener, public IDropdownListener
{
public:
   DynamicsGate();
   virtual ~DynamicsGate();
   static IDrawableModule* Create() { return new DynamicsGate(); }
   static bool AcceptsAudio() { return true; }
   static bool AcceptsNotes() { return true; }
   static bool AcceptsPulses() { return true; }

   void CreateUIControls() override;

   //IAudioSource
   void Process(double time) override;
   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //INoteReceiver
   void PlayNote(NoteMessage note) override;
   void SendCC(int control, int value, int voiceIdx = -1) override {}

   //IPulseReceiver
   void OnPulse(double time, float velocity, int flags) override;

   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override {}

   bool IsEnabled() const override { return mEnabled; }

private:
   enum ExciteSource
   {
      kExcite_Audio,
      kExcite_Gate
   };

   //IDrawableModule
   void DrawModule() override;

   void ProcessBlock(const float* const* input, float* const* output, int blockSize);

   std::unique_ptr<streams::Processor> mProcessor;
   EurorackBlockProcessor mBlockProcessor;
   EurorackEventQueue mEvents;
   std::vector<EurorackEvent> mEventScratch;
   EurorackNoteStack mNoteStack;
   int mPulseGateSamples{ 0 };
   float mPulseVelocity{ 0 };
   float mFilterState[2][2]{};
   float mDisplayGain{ 0 };
   float mDisplayFrequency{ 0 };

   int mFunction{ 0 };
   bool mAlternate{ false };
   float mShape{ .5f };
   float mModulation{ .5f };
   ExciteSource mExciteSource{ kExcite_Gate };
   bool mFilterEnabled{ true };
   float mVolume{ 1 };

   DropdownList* mFunctionSelector{ nullptr };
   Checkbox* mAlternateCheckbox{ nullptr };
   FloatSlider* mShapeSlider{ nullptr };
   FloatSlider* mModulationSlider{ nullptr };
   DropdownList* mExciteSourceSelector{ nullptr };
   Checkbox* mFilterEnabledCheckbox{ nullptr };
   FloatSlider* mVolumeSlider{ nullptr };
};
