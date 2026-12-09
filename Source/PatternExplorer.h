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

    PatternExplorer.h
    Created: 12 Oct 2026

    three-part drum pattern generator that navigates a map of drum patterns
    (or generates euclidean patterns), built on the open source "grids"
    firmware code by Emilie Gillet (GPLv3, see libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include "IDrawableModule.h"
#include "INoteSource.h"
#include "IPulseReceiver.h"
#include "Transport.h"
#include "Slider.h"
#include "DropdownList.h"

#include <memory>

namespace grids
{
   class PatternGenerator;
}

class PatternExplorer : public IDrawableModule, public INoteSource, public ITimeListener, public IPulseReceiver, public IFloatSliderListener, public IIntSliderListener, public IDropdownListener
{
public:
   PatternExplorer();
   virtual ~PatternExplorer();
   static IDrawableModule* Create() { return new PatternExplorer(); }
   static bool AcceptsAudio() { return false; }
   static bool AcceptsNotes() { return false; }
   static bool AcceptsPulses() { return true; }

   void Init() override;
   void CreateUIControls() override;

   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //ITimeListener
   void OnTimeEvent(double time) override;

   //IPulseReceiver
   void OnPulse(double time, float velocity, int flags) override;

   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}
   void IntSliderUpdated(IntSlider* slider, int oldVal, double time) override {}
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override;

   void SaveLayout(ofxJSONElement& moduleInfo) override;
   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;

   bool IsEnabled() const override { return mEnabled; }

private:
   static constexpr int kNumParts = 3;

   //parts are indexed like the firmware (0 = bd, 1 = sd, 2 = hh), but displayed bottom to top, so the kick is on the bottom row
   static int PartToRow(int part) { return kNumParts - 1 - part; }
   static int RowToPart(int row) { return kNumParts - 1 - row; }

   enum Resolution
   {
      kResolution_16n,
      kResolution_32n
   };

   //IDrawableModule
   void DrawModule() override;

   void Step(double time, int step);
   void ApplySettings();

   std::unique_ptr<grids::PatternGenerator> mGenerator;
   TransportListenerInfo* mTransportListenerInfo{ nullptr };
   bool mHasExternalPulseSource{ false };
   int mStep{ 0 };
   int mEuclideanStep[kNumParts]{};
   double mLastTriggerTime[kNumParts]{ -9999, -9999, -9999 };

   int mMode{ 1 };
   Resolution mResolution{ kResolution_16n };
   float mX{ .5f };
   float mY{ .5f };
   float mChaos{ 0 };
   float mDensity[kNumParts]{ .5f, .5f, .5f };
   int mLength[kNumParts]{ 16, 16, 16 };
   int mPitch[kNumParts]{ 0, 1, 2 };
   int mAccentVelocity{ 127 };
   int mVelocity{ 90 };

   DropdownList* mModeSelector{ nullptr };
   DropdownList* mResolutionSelector{ nullptr };
   FloatSlider* mXSlider{ nullptr };
   FloatSlider* mYSlider{ nullptr };
   FloatSlider* mChaosSlider{ nullptr };
   FloatSlider* mDensitySliders[kNumParts]{};
   IntSlider* mLengthSliders[kNumParts]{};
   IntSlider* mPitchSliders[kNumParts]{};
   IntSlider* mAccentVelocitySlider{ nullptr };
   IntSlider* mVelocitySlider{ nullptr };

   std::array<AdditionalNoteCable*, kNumParts> mPartOutputCables{};
};
