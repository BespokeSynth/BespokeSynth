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

    BernoulliGate.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "BernoulliGate.h"
#include "SynthGlobals.h"
#include "PatchCableSource.h"
#include "UIControlMacros.h"

#include <algorithm>

BernoulliGate::BernoulliGate()
{
   mRandomState = (uint32_t)gRandom() | 1;
}

BernoulliGate::~BernoulliGate()
{
}

void BernoulliGate::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 100);
   FLOATSLIDER(mProbabilitySlider, "probability", &mProbability, 0, 1);
   CHECKBOX(mToggleModeCheckbox, "toggle", &mToggleMode);
   ENDUIBLOCK(mWidth, mHeight);

   mHeight += 18;
   mWidth = std::max(mWidth, 140.0f); //leave room for the title bar icon

   GetPatchCableSource()->SetEnabled(false);
   for (int i = 0; i < 2; ++i)
   {
      mOutputCables[i] = new PatchCableSource(this, kConnectionType_Pulse);
      AddPatchCableSource(mOutputCables[i]);
   }
}

uint32_t BernoulliGate::NextRandom()
{
   //the same lfsr as the hardware
   mRandomState = (mRandomState >> 1) ^ (-(mRandomState & 1u) & 0xD0000001u);
   return mRandomState;
}

void BernoulliGate::OnPulse(double time, float velocity, int flags)
{
   if (!mEnabled)
      return;

   //outcome is "b" with the given probability. in toggle mode, the probability is that of switching outputs.
   uint16_t random = NextRandom() & 0xffff;
   uint16_t threshold = (uint16_t)std::clamp((int)((1 - mProbability) * 65535), 0, 65535);
   bool outcome = random >= threshold && threshold != 65535;
   if (mToggleMode)
      outcome = outcome ^ mPreviousOutcome;
   mPreviousOutcome = outcome;

   int output = outcome ? 1 : 0;
   DispatchPulse(mOutputCables[output], time, velocity, flags);
   mLastPulseTime[output] = time;
}

void BernoulliGate::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mProbabilitySlider->Draw();
   mToggleModeCheckbox->Draw();

   const char* kLabels[2] = { "a", "b" };
   for (int i = 0; i < 2; ++i)
   {
      float x = mWidth * (i + 1) / 3;
      mOutputCables[i]->SetManualPosition(x, mHeight);
      mOutputCables[i]->SetManualSide(PatchCableSource::Side::kBottom);
      float flash = 1 - std::clamp((float)(gTime - mLastPulseTime[i]) / 100.0f, 0.0f, 1.0f);
      ofPushStyle();
      ofSetColor(255, 255, 255, gModuleDrawAlpha * (.4f + .6f * flash));
      DrawTextNormal(kLabels[i], x - 3, mHeight - 5);
      ofPopStyle();
   }
}
