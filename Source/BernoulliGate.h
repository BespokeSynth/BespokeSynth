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

    BernoulliGate.h
    Created: 12 Oct 2026

    routes each incoming pulse to one of two outputs, with a weighted coin
    toss. the routing logic follows the open source "branches" firmware by
    Emilie Gillet (GPLv3, see libs/eurorack/README.md).

  ==============================================================================
*/

#pragma once

#include "IDrawableModule.h"
#include "IPulseReceiver.h"
#include "Slider.h"
#include "Checkbox.h"

class BernoulliGate : public IDrawableModule, public IPulseSource, public IPulseReceiver, public IFloatSliderListener
{
public:
   BernoulliGate();
   virtual ~BernoulliGate();
   static IDrawableModule* Create() { return new BernoulliGate(); }
   static bool AcceptsAudio() { return false; }
   static bool AcceptsNotes() { return false; }
   static bool AcceptsPulses() { return true; }

   void CreateUIControls() override;

   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //IPulseReceiver
   void OnPulse(double time, float velocity, int flags) override;

   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}

   bool IsEnabled() const override { return mEnabled; }

private:
   //IDrawableModule
   void DrawModule() override;

   uint32_t NextRandom();

   float mProbability{ .5f };
   FloatSlider* mProbabilitySlider{ nullptr };
   bool mToggleMode{ false };
   Checkbox* mToggleModeCheckbox{ nullptr };
   PatchCableSource* mOutputCables[2]{};
   bool mPreviousOutcome{ false };
   double mLastPulseTime[2]{ -9999, -9999 };
   uint32_t mRandomState{ 1 };
};
