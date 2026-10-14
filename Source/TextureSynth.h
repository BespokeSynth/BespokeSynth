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

    TextureSynth.h
    Created: 12 Oct 2026

    granular texture processor with two variants: "b", with delay and
    wavetable synth modes, built on the open source "beads" firmware DSP code,
    and "c", with stretch, looping delay and spectral modes, built on the open
    source "clouds" firmware DSP code. both by Emilie Gillet (MIT license, see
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

namespace clouds
{
   class GranularProcessor;
}

namespace beads
{
   class Processor;
   class Synth;
}

class TextureSynth : public IAudioProcessor, public IDrawableModule, public IPulseReceiver, public IFloatSliderListener, public IDropdownListener
{
public:
   TextureSynth();
   virtual ~TextureSynth();
   static IDrawableModule* Create() { return new TextureSynth(); }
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
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override;

   bool IsEnabled() const override { return mEnabled; }

private:
   enum Variant
   {
      kVariant_C,
      kVariant_B
   };

   //IDrawableModule
   void DrawModule() override;

   void UpdateLayout();
   void ConfigureB();
   void ProcessBlockC(const float* const* input, float* const* output, int blockSize);
   void ProcessBlockB(const float* const* input, float* const* output, int blockSize);

   Variant mVariant{ kVariant_B };
   Variant mProcessedVariant{ kVariant_B };
   double mLastTriggerTime{ -9999 };

   //shared between the variants
   float mSize{ .5f };
   float mPitch{ 0 };
   float mDensity{ .7f };
   bool mFreeze{ false };
   float mFeedback{ 0 };
   float mDryWet{ .5f };
   float mReverb{ .2f };
   float mInputGain{ 1 };
   DropdownList* mVariantSelector{ nullptr };
   FloatSlider* mSizeSlider{ nullptr };
   FloatSlider* mPitchSlider{ nullptr };
   FloatSlider* mDensitySlider{ nullptr };
   Checkbox* mFreezeCheckbox{ nullptr };
   FloatSlider* mFeedbackSlider{ nullptr };
   FloatSlider* mDryWetSlider{ nullptr };
   FloatSlider* mReverbSlider{ nullptr };
   FloatSlider* mInputGainSlider{ nullptr };

   struct SharedPositions
   {
      ofVec2f mSize, mPitch, mDensity, mFreeze, mFeedback, mDryWet, mReverb;
   };

   //"c" variant
   std::unique_ptr<clouds::GranularProcessor> mProcessorC;
   std::vector<uint8_t> mLargeBufferC;
   std::vector<uint8_t> mSmallBufferC;
   EurorackBlockProcessor mBlockProcessorC;
   bool mTriggerPendingC{ false };
   int mModeC{ 0 };
   int mBufferQualityC{ 0 };
   float mPositionC{ .5f };
   float mTextureC{ .5f };
   float mSpreadC{ .5f };
   DropdownList* mModeSelectorC{ nullptr };
   DropdownList* mBufferQualitySelectorC{ nullptr };
   FloatSlider* mPositionSliderC{ nullptr };
   FloatSlider* mTextureSliderC{ nullptr };
   FloatSlider* mSpreadSliderC{ nullptr };
   std::vector<IUIControl*> mControlsC;
   SharedPositions mPositionsC;
   float mHeightC{ 0 };

   //"b" variant
   std::unique_ptr<beads::Processor> mProcessorB;
   std::unique_ptr<beads::Synth> mSynthB;
   std::vector<uint8_t> mDelayBufferB;
   std::vector<uint16_t> mReverbBufferB;
   EurorackBlockProcessor mBlockProcessorB;
   int mConfiguredMediaB{ -1 };
   bool mConfiguredMonoB{ false };
   bool mConfiguredSynthModeB{ false };
   bool mSeedPendingB{ false };
   int mSeedGateSamplesB{ 0 };
   uint8_t mPreviousSeedFlagsB{ 0 };
   int mMediaB{ 3 };
   bool mMonoB{ false };
   bool mSynthModeB{ false };
   bool mExternalSeedB{ false };
   float mTimeB{ .5f };
   float mShapeB{ .5f };
   float mTimeRandomB{ 0 };
   float mSizeRandomB{ 0 };
   float mShapeRandomB{ 0 };
   float mPitchRandomB{ 0 };
   DropdownList* mMediaSelectorB{ nullptr };
   Checkbox* mMonoCheckboxB{ nullptr };
   Checkbox* mSynthModeCheckboxB{ nullptr };
   Checkbox* mExternalSeedCheckboxB{ nullptr };
   FloatSlider* mTimeSliderB{ nullptr };
   FloatSlider* mShapeSliderB{ nullptr };
   FloatSlider* mTimeRandomSliderB{ nullptr };
   FloatSlider* mSizeRandomSliderB{ nullptr };
   FloatSlider* mShapeRandomSliderB{ nullptr };
   FloatSlider* mPitchRandomSliderB{ nullptr };
   std::vector<IUIControl*> mControlsB;
   SharedPositions mPositionsB;
   float mHeightB{ 0 };
};
