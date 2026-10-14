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

    SlopeGenerator.h
    Created: 12 Oct 2026

    function generator (envelope/lfo/oscillator), built on the open source
    "tides" (2013) firmware DSP code by Emilie Gillet (MIT license, see
    libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include "IAudioSource.h"
#include "IDrawableModule.h"
#include "IAudioPoller.h"
#include "INoteReceiver.h"
#include "IPulseReceiver.h"
#include "Slider.h"
#include "Checkbox.h"
#include "DropdownList.h"
#include "EurorackUtils.h"

#include <array>
#include <memory>
#include <vector>

namespace tides
{
   class Generator;
}

class SlopeGenerator : public IAudioSource, public IDrawableModule, public IAudioPoller, public INoteReceiver, public IPulseReceiver, public IPulseSource, public IFloatSliderListener, public IDropdownListener
{
public:
   SlopeGenerator();
   virtual ~SlopeGenerator();
   static IDrawableModule* Create() { return new SlopeGenerator(); }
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
   enum Outputs
   {
      kOutput_Unipolar,
      kOutput_Bipolar,
      kOutput_EndOfAttack,
      kOutput_EndOfRelease,
      kNumOutputs
   };

   //IDrawableModule
   void DrawModule() override;

   void ProcessBlock(const float* const* input, float* const* output, int blockSize);

   std::unique_ptr<tides::Generator> mGenerator;
   EurorackBlockProcessor mBlockProcessor;
   EurorackEventQueue mEvents;
   std::vector<EurorackEvent> mEventScratch;
   EurorackNoteStack mNoteStack;
   EurorackModulatorOutput mUnipolarOutput;
   EurorackModulatorOutput mBipolarOutput;
   PatchCableSource* mEndOfAttackCable{ nullptr };
   PatchCableSource* mEndOfReleaseCable{ nullptr };
   std::array<std::vector<float>, kNumOutputs> mOutputBuffers;
   std::vector<float> mGateBuffer;
   std::vector<float> mClockBuffer;
   bool mEndOfAttackHigh{ false };
   bool mEndOfReleaseHigh{ false };
   int mPulseGateSamples{ 0 };
   uint8_t mPreviousControl{ 0 };
   int mClockDividerCounter{ 0 };
   uint16_t mHeldUnipolar{ 0 };
   int16_t mHeldBipolar{ 0 };
   uint8_t mHeldFlags{ 0 };
   float mCurrentNote{ 60 };

   int mMode{ 1 };
   int mRange{ 1 };
   float mFrequency{ 0 };
   float mShape{ 0 };
   float mSlope{ 0 };
   float mSmoothness{ 0 };
   float mLevel{ 1 };
   bool mFreeze{ false };
   int mClockSource{ kEurorackClock_None };
   bool mTrackNotes{ false };

   DropdownList* mModeSelector{ nullptr };
   DropdownList* mRangeSelector{ nullptr };
   FloatSlider* mFrequencySlider{ nullptr };
   FloatSlider* mShapeSlider{ nullptr };
   FloatSlider* mSlopeSlider{ nullptr };
   FloatSlider* mSmoothnessSlider{ nullptr };
   FloatSlider* mLevelSlider{ nullptr };
   Checkbox* mFreezeCheckbox{ nullptr };
   DropdownList* mClockSourceSelector{ nullptr };
   Checkbox* mTrackNotesCheckbox{ nullptr };
};
