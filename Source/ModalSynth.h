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

    ModalSynth.h
    Created: 12 Oct 2026

    monophonic modal synthesis voice (bow/blow/strike exciters into a modal or
    string resonator), built on the open source "elements" firmware DSP code by
    Emilie Gillet (MIT license, see libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include "IAudioProcessor.h"
#include "IDrawableModule.h"
#include "INoteReceiver.h"
#include "Slider.h"
#include "Checkbox.h"
#include "DropdownList.h"
#include "EurorackUtils.h"

#include <memory>
#include <vector>

namespace elements
{
   class Part;
}

class ModalSynth : public IAudioProcessor, public IDrawableModule, public INoteReceiver, public IFloatSliderListener, public IDropdownListener
{
public:
   ModalSynth();
   virtual ~ModalSynth();
   static IDrawableModule* Create() { return new ModalSynth(); }
   static bool AcceptsAudio() { return true; }
   static bool AcceptsNotes() { return true; }
   static bool AcceptsPulses() { return false; }

   void CreateUIControls() override;

   //IAudioSource
   void Process(double time) override;
   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //INoteReceiver
   void PlayNote(NoteMessage note) override;
   void SendCC(int control, int value, int voiceIdx = -1) override {}

   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override {}

   bool IsEnabled() const override { return mEnabled; }

private:
   enum InputRouting
   {
      kInput_Strike,
      kInput_Blow,
      kInput_Both
   };

   //parameters that the notes' modwheel and pressure can be added to
   enum ModTarget
   {
      kModTarget_None,
      kModTarget_Geometry,
      kModTarget_Brightness,
      kModTarget_Position,
      kModTarget_BowTimbre,
      kModTarget_BlowTimbre,
      kModTarget_Flow,
      kNumModTargets
   };

   //IDrawableModule
   void DrawModule() override;

   void ProcessBlock(const float* const* input, float* const* output, int blockSize);

   std::unique_ptr<elements::Part> mPart;
   std::vector<uint16_t> mReverbBuffer;
   EurorackBlockProcessor mBlockProcessor;
   EurorackEventQueue mNoteEvents;
   std::vector<EurorackEvent> mEventScratch;
   EurorackNoteStack mNoteStack;
   bool mRetrigger{ false };
   float mPitchBend{ 0 };
   float mModWheel{ 0 };
   float mPressure{ 0 };
   float mStrikeInputLevel{ 0 };
   float mBlowInputLevel{ 0 };

   int mModel{ 0 };
   float mContour{ .5f };
   float mBowLevel{ .5f };
   float mBlowLevel{ .15f };
   float mStrikeLevel{ .8f };
   float mFlow{ .5f };
   float mMallet{ .5f };
   float mBowTimbre{ .5f };
   float mBlowTimbre{ .5f };
   float mStrikeTimbre{ .5f };
   float mGeometry{ .25f };
   float mBrightness{ .5f };
   float mDamping{ .5f };
   float mPosition{ .3f };
   float mSpace{ .3f };
   float mVolume{ 1 };
   bool mLegato{ false };
   InputRouting mInputRouting{ kInput_Strike };
   ModTarget mModWheelTarget{ kModTarget_None };
   ModTarget mPressureTarget{ kModTarget_None };

   DropdownList* mModelSelector{ nullptr };
   FloatSlider* mContourSlider{ nullptr };
   FloatSlider* mBowLevelSlider{ nullptr };
   FloatSlider* mBlowLevelSlider{ nullptr };
   FloatSlider* mStrikeLevelSlider{ nullptr };
   FloatSlider* mFlowSlider{ nullptr };
   FloatSlider* mMalletSlider{ nullptr };
   FloatSlider* mBowTimbreSlider{ nullptr };
   FloatSlider* mBlowTimbreSlider{ nullptr };
   FloatSlider* mStrikeTimbreSlider{ nullptr };
   FloatSlider* mGeometrySlider{ nullptr };
   FloatSlider* mBrightnessSlider{ nullptr };
   FloatSlider* mDampingSlider{ nullptr };
   FloatSlider* mPositionSlider{ nullptr };
   FloatSlider* mSpaceSlider{ nullptr };
   FloatSlider* mVolumeSlider{ nullptr };
   Checkbox* mLegatoCheckbox{ nullptr };
   DropdownList* mInputRoutingSelector{ nullptr };
   DropdownList* mModWheelTargetSelector{ nullptr };
   DropdownList* mPressureTargetSelector{ nullptr };
};
