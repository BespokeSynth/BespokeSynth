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
//  VinylTempoControl.h
//  Bespoke
//
//  Created by Ryan Challinor on 12/18/14.
//
//

#pragma once

#include "IDrawableModule.h"
#include "IAudioProcessor.h"
#include "IModulator.h"
#include "DropdownList.h"
// clang-format off
extern "C"
{
#include "xwax/timecoder.h"
}
// clang-format on

enum class VinylSignalMode
{
   Timecode, //require a decoded timecode position (real control vinyl)
   Carrier //only require the quadrature carrier tone, for speed/direction without position data
};

class VinylProcessor
{
public:
   VinylProcessor(int sampleRate);
   ~VinylProcessor();

   void Process(float* left, float* right, int numSamples);
   void SetSignalMode(VinylSignalMode mode) { mSignalMode = mode; }

   float GetPitch() { return mPitch; }
   bool GetStopped() { return mHasSignal == false; }

private:
   static constexpr double kSignalTimeoutSeconds{ .25 };

   int mSampleRate;

   float mPitch{ 0 };
   VinylSignalMode mSignalMode{ VinylSignalMode::Timecode };
   double mSecondsSincePrimaryCrossing{ 1 };
   double mSecondsSinceSecondaryCrossing{ 1 };
   bool mHasSignal{ false };

   timecoder mTimecoder{}; //zeroed, since timecoder_init() doesn't initialize every field (e.g. crossing_ticker)
};

class VinylTempoControl : public IDrawableModule, public IAudioProcessor, public IModulator, public IDropdownListener
{
public:
   VinylTempoControl();
   ~VinylTempoControl();
   static IDrawableModule* Create() { return new VinylTempoControl(); }
   static bool AcceptsAudio() { return true; }
   static bool AcceptsNotes() { return false; }
   static bool AcceptsPulses() { return false; }
   bool ShouldSuppressAutomaticOutputCable() override { return true; }

   void SetEnabled(bool enabled) override { mEnabled = enabled; }
   void CreateUIControls() override;

   void Process(double time) override;

   void PostRepatch(PatchCableSource* cableSource, bool fromUserClick) override;

   //IModulator
   float Value(int samplesIn = 0) override;
   bool Active() const override { return mEnabled; }
   bool CanAdjustRange() const override { return false; }

   void CheckboxUpdated(Checkbox* checkbox, double time) override;
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override {}

   void SaveLayout(ofxJSONElement& moduleInfo) override;
   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;
   void SaveState(FileStreamOut& out) override;
   void LoadState(FileStreamIn& in, int rev) override;
   static constexpr int kModuleSaveStateRev = 1;
   int GetModuleSaveStateRev() const override { return kModuleSaveStateRev; }

   bool IsEnabled() const override { return mEnabled; }

private:
   bool CanStartVinylControl();

   //IDrawableModule
   void DrawModule() override;
   void GetModuleDimensions(float& width, float& height) override
   {
      width = 120;
      height = 52;
   }

   bool mUseVinylControl{ false };
   Checkbox* mUseVinylControlCheckbox{ nullptr };
   VinylSignalMode mSignalMode{ VinylSignalMode::Timecode };
   DropdownList* mSignalModeDropdown{ nullptr };
   float mReferencePitch{ 1 };
   int mNumInputChannels{ 0 };
   float mInputPeak{ 0 };
   VinylProcessor mVinylProcessor;
   //float* mModulationBuffer;
   float mSpeed{ 1 };
};
