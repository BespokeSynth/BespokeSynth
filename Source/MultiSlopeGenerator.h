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

    MultiSlopeGenerator.h
    Created: 12 Oct 2026

    four-output function generator (envelope/lfo/oscillator with polyphonic
    slope outputs), built on the open source "tides" (2018) firmware DSP code
    by Emilie Gillet (MIT license, see libs/eurorack/README.md)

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

namespace tides2
{
   class PolySlopeGenerator;
   class RampExtractor;
}

namespace stmlib
{
   class HysteresisQuantizer2;
}

class MultiSlopeGenerator : public IAudioSource, public IDrawableModule, public IAudioPoller, public INoteReceiver, public IPulseReceiver, public IFloatSliderListener, public IDropdownListener
{
public:
   MultiSlopeGenerator();
   virtual ~MultiSlopeGenerator();
   static IDrawableModule* Create() { return new MultiSlopeGenerator(); }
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
   static constexpr int kNumOutputs = 4;

   //IDrawableModule
   void DrawModule() override;

   void ProcessBlock(const float* const* input, float* const* output, int blockSize);
   float NormalizeOutput(float volts) const;

   std::unique_ptr<tides2::PolySlopeGenerator> mGenerator;
   std::unique_ptr<tides2::RampExtractor> mRampExtractor;
   std::unique_ptr<stmlib::HysteresisQuantizer2> mRatioQuantizer;
   EurorackBlockProcessor mBlockProcessor;
   EurorackEventQueue mEvents;
   std::vector<EurorackEvent> mEventScratch;
   EurorackNoteStack mNoteStack;
   std::array<EurorackModulatorOutput, kNumOutputs> mOutputs;
   std::array<std::vector<float>, kNumOutputs> mOutputBuffers;
   std::vector<float> mTriggerBuffer;
   std::vector<float> mClockBuffer;
   int mPulseGateSamples{ 0 };
   int mPreviousOutputMode{ -1 };
   bool mMustResetRampExtractor{ true };
   uint8_t mPreviousTriggerFlags{ 0 };
   uint8_t mPreviousClockFlags{ 0 };
   float mCurrentNote{ 60 };

   int mRampMode{ 1 };
   int mOutputMode{ 2 };
   int mRange{ 1 };
   float mFrequency{ 0 };
   float mShape{ .5f };
   float mSlope{ .5f };
   float mSmoothness{ .5f };
   float mShift{ .5f };
   int mClockSource{ kEurorackClock_None };
   bool mTrackNotes{ false };
   int mAudioOutput{ 0 };

   DropdownList* mRampModeSelector{ nullptr };
   DropdownList* mOutputModeSelector{ nullptr };
   DropdownList* mRangeSelector{ nullptr };
   FloatSlider* mFrequencySlider{ nullptr };
   FloatSlider* mShapeSlider{ nullptr };
   FloatSlider* mSlopeSlider{ nullptr };
   FloatSlider* mSmoothnessSlider{ nullptr };
   FloatSlider* mShiftSlider{ nullptr };
   DropdownList* mClockSourceSelector{ nullptr };
   Checkbox* mTrackNotesCheckbox{ nullptr };
   DropdownList* mAudioOutputSelector{ nullptr };
};
