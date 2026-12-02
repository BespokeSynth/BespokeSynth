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

    Texturizer.h
    Created: 12 Oct 2026

    granular texture processor with granular, time stretch, looping delay and
    spectral modes, built on the open source "clouds" firmware DSP code by
    Emilie Gillet (MIT license, see libs/eurorack/README.md)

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

class Texturizer : public IAudioProcessor, public IDrawableModule, public IPulseReceiver, public IFloatSliderListener, public IDropdownListener
{
public:
   Texturizer();
   virtual ~Texturizer();
   static IDrawableModule* Create() { return new Texturizer(); }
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

   void ProcessBlock(const float* const* input, float* const* output, int blockSize);

   std::unique_ptr<clouds::GranularProcessor> mProcessor;
   std::vector<uint8_t> mLargeBuffer;
   std::vector<uint8_t> mSmallBuffer;
   EurorackBlockProcessor mBlockProcessor;
   bool mTriggerPending{ false };
   double mLastTriggerTime{ -9999 };

   int mMode{ 0 };
   int mBufferQuality{ 0 };
   float mPosition{ .5f };
   float mSize{ .5f };
   float mPitch{ 0 };
   float mDensity{ -0.3f };
   float mTexture{ .5f };
   bool mFreeze{ false };
   float mDryWet{ .5f };
   float mSpread{ .5f };
   float mFeedback{ 0 };
   float mReverb{ .2f };

   DropdownList* mModeSelector{ nullptr };
   FloatSlider* mPositionSlider{ nullptr };
   FloatSlider* mSizeSlider{ nullptr };
   FloatSlider* mPitchSlider{ nullptr };
   FloatSlider* mDensitySlider{ nullptr };
   FloatSlider* mTextureSlider{ nullptr };
   Checkbox* mFreezeCheckbox{ nullptr };
   DropdownList* mBufferQualitySelector{ nullptr };
   FloatSlider* mDryWetSlider{ nullptr };
   FloatSlider* mSpreadSlider{ nullptr };
   FloatSlider* mFeedbackSlider{ nullptr };
   FloatSlider* mReverbSlider{ nullptr };
};
