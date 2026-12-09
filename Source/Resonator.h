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

    Resonator.h
    Created: 12 Oct 2026

    modal/sympathetic string resonator, which can be excited internally (by
    notes) or by audio, built on the open source "rings" firmware DSP code by
    Emilie Gillet (MIT license, see libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include "IAudioProcessor.h"
#include "IDrawableModule.h"
#include "INoteReceiver.h"
#include "IPulseReceiver.h"
#include "Slider.h"
#include "Checkbox.h"
#include "DropdownList.h"
#include "EurorackUtils.h"

#include <memory>
#include <vector>

namespace rings
{
   class Part;
   class StringSynthPart;
   class Strummer;
}

class Resonator : public IAudioProcessor, public IDrawableModule, public INoteReceiver, public IPulseReceiver, public IFloatSliderListener, public IDropdownListener
{
public:
   Resonator();
   virtual ~Resonator();
   static IDrawableModule* Create() { return new Resonator(); }
   static bool AcceptsAudio() { return true; }
   static bool AcceptsNotes() { return true; }
   static bool AcceptsPulses() { return true; }

   void CreateUIControls() override;

   //IAudioSource
   void Process(double time) override;
   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //INoteReceiver
   void PlayNote(NoteMessage note) override;
   void SendCC(int control, int value, int voiceIdx = -1) override {}

   //IPulseReceiver
   void OnPulse(double time, float velocity, int flags) override;

   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override {}

   bool IsEnabled() const override { return mEnabled; }

private:
   enum ExciterMode
   {
      kExciter_Internal,
      kExciter_Audio,
      kExciter_AudioOnsets
   };

   enum OutputMode
   {
      kOutput_Summed, //the two outputs summed, like the hardware with only its "odd" output patched
      kOutput_OddEven //"odd" output on the left, "even" output on the right
   };

   //IDrawableModule
   void DrawModule() override;

   void ProcessBlock(const float* const* input, float* const* output, int blockSize);

   std::unique_ptr<rings::Part> mPart;
   std::unique_ptr<rings::StringSynthPart> mStringSynth;
   std::unique_ptr<rings::Strummer> mStrummer;
   std::vector<uint16_t> mReverbBuffer;
   EurorackBlockProcessor mBlockProcessor;
   EurorackEventQueue mEvents;
   std::vector<EurorackEvent> mEventScratch;
   bool mStrumPending{ false };
   float mStrumStrength{ 1 };
   int mPitch{ 48 };
   float mPitchBend{ 0 };
   float mModWheel{ 0 };
   float mPressure{ 0 };
   ModulationParameters mModulation;
   float mInputLevel{ 0 };
   double mLastStrumTime{ -9999 };

   int mModel{ 0 };
   int mPolyphony{ 1 };
   int mStringSynthPolyphony{ -1 };
   int mStringSynthFx{ 0 };
   ExciterMode mExciterMode{ kExciter_Internal };
   float mStructure{ .25f };
   float mBrightness{ .5f };
   float mVelocityToBrightness{ 0.2f };
   float mDamping{ .5f };
   float mPosition{ .5f };
   float mVolume{ 1 };
   OutputMode mOutputMode{ kOutput_Summed };

   DropdownList* mModelSelector{ nullptr };
   DropdownList* mPolyphonySelector{ nullptr };
   DropdownList* mStringSynthFxSelector{ nullptr };
   DropdownList* mExciterModeSelector{ nullptr };
   FloatSlider* mStructureSlider{ nullptr };
   FloatSlider* mBrightnessSlider{ nullptr };
   FloatSlider* mVelocityToBrightnessSlider{ nullptr };
   FloatSlider* mDampingSlider{ nullptr };
   FloatSlider* mPositionSlider{ nullptr };
   FloatSlider* mVolumeSlider{ nullptr };
   DropdownList* mOutputModeSelector{ nullptr };
};
