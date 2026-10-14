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

    RandomSampler.h
    Created: 12 Oct 2026

    random gate and voltage/note generator with controllable distributions
    and looping ("deja vu"), built on the open source "marbles" firmware DSP
    code by Emilie Gillet (MIT license, see libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include "IDrawableModule.h"
#include "IAudioPoller.h"
#include "INoteSource.h"
#include "IPulseReceiver.h"
#include "Slider.h"
#include "Checkbox.h"
#include "DropdownList.h"
#include "EurorackUtils.h"

#include <array>
#include <memory>
#include <vector>

namespace marbles
{
   class RandomGenerator;
   class RandomStream;
   class TGenerator;
   class XYGenerator;
}

namespace stmlib
{
   class HysteresisQuantizer2;
}

class RandomSampler : public IDrawableModule, public IAudioPoller, public INoteSource, public IPulseReceiver, public IPulseSource, public IFloatSliderListener, public IDropdownListener
{
public:
   RandomSampler();
   virtual ~RandomSampler();
   static IDrawableModule* Create() { return new RandomSampler(); }
   static bool AcceptsAudio() { return false; }
   static bool AcceptsNotes() { return false; }
   static bool AcceptsPulses() { return true; }

   void Init() override;
   void CreateUIControls() override;

   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //IAudioPoller
   void OnTransportAdvanced(float amount) override;

   //IPulseReceiver
   void OnPulse(double time, float velocity, int flags) override;

   void PostRepatch(PatchCableSource* cableSource, bool fromUserClick) override;

   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override {}

   bool IsEnabled() const override { return mEnabled; }

private:
   static constexpr int kNumTOutputs = 3;
   static constexpr int kNumXOutputs = 3;

   enum Signals
   {
      kSignal_T1,
      kSignal_T2,
      kSignal_T3,
      kSignal_X1,
      kSignal_X2,
      kSignal_X3,
      kSignal_Y,
      kNumSignals
   };

   enum XClockSource
   {
      kXClock_T1T2T3,
      kXClock_T1,
      kXClock_T2,
      kXClock_T3
   };

   //IDrawableModule
   void DrawModule() override;

   void ProcessBlock(const float* const* input, float* const* output, int blockSize);
   float NormalizeVoltage(float volts, int range) const;
   int VoltageToPitch(float volts, int range) const;

   std::unique_ptr<marbles::RandomGenerator> mRandomGenerator;
   std::unique_ptr<marbles::RandomStream> mRandomStream;
   std::unique_ptr<marbles::TGenerator> mTGenerator;
   std::unique_ptr<marbles::XYGenerator> mXYGenerator;
   std::unique_ptr<stmlib::HysteresisQuantizer2> mDejaVuLengthQuantizer;
   EurorackBlockProcessor mBlockProcessor;
   EurorackEventQueue mEvents;
   std::vector<EurorackEvent> mEventScratch;
   std::array<std::vector<float>, kNumSignals> mSignalBuffers;
   std::vector<float> mClockBuffer;
   int mPulseGateSamples{ 0 };
   uint8_t mPreviousClockFlags{ 0 };
   int mLoadedScale{ -1 };

   PatchCableSource* mTCables[kNumTOutputs]{};
   bool mTHigh[kNumTOutputs]{};
   bool mTHighInternal[kNumTOutputs]{};
   std::array<EurorackModulatorOutput, kNumXOutputs> mXOutputs;
   EurorackModulatorOutput mYOutput;
   //x voltages captured when each t gate rose, waiting for that edge to come out of the resampler
   struct PendingVoltages
   {
      static constexpr int kSize = 16;
      std::array<std::array<float, kNumXOutputs>, kSize> mVoltages{};
      int mStart{ 0 };
      int mCount{ 0 };
   };
   std::array<PendingVoltages, kNumTOutputs> mPendingVoltages;
   int mPlayingPitch[kNumXOutputs]{ -1, -1, -1 };

   //t section
   int mTClockSource{ kEurorackClock_None };
   float mTRate{ 0 };
   float mTBias{ .5f };
   float mTJitter{ 0 };
   int mTModel{ 0 };
   int mTRange{ 1 };
   int mTDejaVu{ 0 };
   float mGateLength{ .5f };
   float mGateLengthRandom{ 0 };
   //shared
   float mDejaVu{ .5f };
   float mLength{ .5f };
   //x section
   float mXSpread{ .5f };
   float mXBias{ .5f };
   float mXSteps{ .5f };
   int mXDejaVu{ 0 };
   int mXControlMode{ 0 };
   int mXRange{ 1 };
   int mXScale{ 0 };
   int mXClockSource{ kXClock_T1T2T3 };
   //y section
   float mYSpread{ .5f };
   float mYBias{ .5f };
   float mYSteps{ 0 };
   int mYDivider{ 11 };
   int mYRange{ 1 };

   FloatSlider* mTRateSlider{ nullptr };
   FloatSlider* mTBiasSlider{ nullptr };
   FloatSlider* mTJitterSlider{ nullptr };
   DropdownList* mTModelSelector{ nullptr };
   DropdownList* mTRangeSelector{ nullptr };
   DropdownList* mTDejaVuSelector{ nullptr };
   DropdownList* mTClockSourceSelector{ nullptr };
   FloatSlider* mGateLengthSlider{ nullptr };
   FloatSlider* mGateLengthRandomSlider{ nullptr };
   FloatSlider* mDejaVuSlider{ nullptr };
   FloatSlider* mLengthSlider{ nullptr };
   FloatSlider* mXSpreadSlider{ nullptr };
   FloatSlider* mXBiasSlider{ nullptr };
   FloatSlider* mXStepsSlider{ nullptr };
   DropdownList* mXDejaVuSelector{ nullptr };
   DropdownList* mXControlModeSelector{ nullptr };
   DropdownList* mXRangeSelector{ nullptr };
   DropdownList* mXScaleSelector{ nullptr };
   DropdownList* mXClockSourceSelector{ nullptr };
   FloatSlider* mYSpreadSlider{ nullptr };
   FloatSlider* mYBiasSlider{ nullptr };
   FloatSlider* mYStepsSlider{ nullptr };
   DropdownList* mYDividerSelector{ nullptr };
   DropdownList* mYRangeSelector{ nullptr };
};
