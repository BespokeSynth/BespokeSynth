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

    GrainDelay.h
    Created: 12 Oct 2026

    granular processor that also acts as a delay or as a wavetable synth, with
    tape and digital recording quality modes, built on the open source "beads"
    firmware DSP code by Emilie Gillet (MIT license, see
    libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include "IAudioProcessor.h"
#include "IDrawableModule.h"
#include "IPulseReceiver.h"
#include "Slider.h"
#include "Checkbox.h"
#include "DropdownList.h"
#include "EurorackUtils.h"

#include <memory>
#include <vector>

namespace beads
{
   class Processor;
   class Synth;
}

class GrainDelay : public IAudioProcessor, public IDrawableModule, public IPulseReceiver, public IFloatSliderListener, public IDropdownListener
{
public:
   GrainDelay();
   virtual ~GrainDelay();
   static IDrawableModule* Create() { return new GrainDelay(); }
   static bool AcceptsAudio() { return true; }
   static bool AcceptsNotes() { return false; }
   static bool AcceptsPulses() { return true; }

   void CreateUIControls() override;

   //IAudioSource
   void Process(double time) override;
   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //IPulseReceiver
   void OnPulse(double time, float velocity, int flags) override;

   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override {}

   bool IsEnabled() const override { return mEnabled; }

private:
   //IDrawableModule
   void DrawModule() override;

   void Configure();
   void ProcessBlock(const float* const* input, float* const* output, int blockSize);

   std::unique_ptr<beads::Processor> mProcessor;
   std::unique_ptr<beads::Synth> mSynth;
   std::vector<uint8_t> mDelayBuffer;
   std::vector<uint16_t> mReverbBuffer;
   EurorackBlockProcessor mBlockProcessor;
   int mConfiguredMedia{ -1 };
   bool mConfiguredMono{ false };
   bool mConfiguredSynthMode{ false };
   bool mSeedPending{ false };
   int mSeedGateSamples{ 0 };
   uint8_t mPreviousSeedFlags{ 0 };
   double mLastTriggerTime{ -9999 };

   int mMedia{ 3 };
   float mTime{ .5f };
   float mSize{ .5f };
   float mShape{ .5f };
   float mPitch{ 0 };
   float mDensity{ -0.3f };
   bool mFreeze{ false };
   bool mMono{ false };
   bool mExternalSeed{ false };
   bool mSynthMode{ false };
   float mTimeRandom{ 0 };
   float mSizeRandom{ 0 };
   float mShapeRandom{ 0 };
   float mPitchRandom{ 0 };
   float mFeedback{ 0 };
   float mDryWet{ .5f };
   float mReverb{ .2f };

   DropdownList* mMediaSelector{ nullptr };
   FloatSlider* mTimeSlider{ nullptr };
   FloatSlider* mSizeSlider{ nullptr };
   FloatSlider* mShapeSlider{ nullptr };
   FloatSlider* mPitchSlider{ nullptr };
   FloatSlider* mDensitySlider{ nullptr };
   Checkbox* mFreezeCheckbox{ nullptr };
   Checkbox* mMonoCheckbox{ nullptr };
   Checkbox* mExternalSeedCheckbox{ nullptr };
   Checkbox* mSynthModeCheckbox{ nullptr };
   FloatSlider* mTimeRandomSlider{ nullptr };
   FloatSlider* mSizeRandomSlider{ nullptr };
   FloatSlider* mShapeRandomSlider{ nullptr };
   FloatSlider* mPitchRandomSlider{ nullptr };
   FloatSlider* mFeedbackSlider{ nullptr };
   FloatSlider* mDryWetSlider{ nullptr };
   FloatSlider* mReverbSlider{ nullptr };
};
