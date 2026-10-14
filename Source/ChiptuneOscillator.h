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

    ChiptuneOscillator.h
    Created: 12 Oct 2026

    four-channel chiptune oscillator (three timer-generated pulse waves and a
    digital triangle/noise/sine channel), built on the open source "edges"
    firmware code by Emilie Gillet (GPLv3, see libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include "IAudioSource.h"
#include "INoteReceiver.h"
#include "IDrawableModule.h"
#include "Slider.h"
#include "Checkbox.h"
#include "DropdownList.h"
#include "EurorackUtils.h"

#include <array>
#include <memory>

namespace edges
{
   class TimerOscillator;
   class DigitalOscillator;
}

class ChiptuneOscillator : public IAudioSource, public INoteReceiver, public IDrawableModule, public IFloatSliderListener, public IDropdownListener
{
public:
   ChiptuneOscillator();
   ~ChiptuneOscillator();
   static IDrawableModule* Create() { return new ChiptuneOscillator(); }
   static bool AcceptsAudio() { return false; }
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
   void CheckboxUpdated(Checkbox* checkbox, double time) override;

   bool IsEnabled() const override { return mEnabled; }

private:
   static constexpr int kNumChannels = 4;
   static constexpr int kNumSquareChannels = 3;

   enum Mode
   {
      kMode_Poly,
      kMode_Unison
   };

   struct Channel
   {
      int mPitch{ -1 }; //-1 when not playing a note
      float mVelocity{ 0 };
      ModulationParameters mModulation;
      double mNoteOnTime{ 0 };
      float mLevel{ 1 };
      float mTranspose{ 0 };
      int mShape{ 0 }; //pulse width for channels 1-3, oscillator shape for channel 4
      float mGain{ 0 }; //smoothed gate level
      double mPhase{ 0 };
      float mFrequency{ 0 };
      float mDutyCycle{ .5f };
      FloatSlider* mLevelSlider{ nullptr };
      FloatSlider* mTransposeSlider{ nullptr };
      DropdownList* mShapeSelector{ nullptr };
   };

   //IDrawableModule
   void DrawModule() override;

   void ApplyNoteEvent(const EurorackEvent& event);
   void UpdatePitches(int samplesIn);
   void RenderSquares(float* output, int numFrames);
   void RenderDigital(float* output, int numFrames);
   float GetChannelPitch(const Channel& channel, int samplesIn) const;

   std::array<Channel, kNumChannels> mChannels;
   std::unique_ptr<edges::TimerOscillator> mTimerOscillators[kNumSquareChannels];
   std::unique_ptr<edges::DigitalOscillator> mDigitalOscillator;
   EurorackBlockProcessor mDigitalBlockProcessor;
   EurorackEventQueue mNoteEvents;
   std::vector<EurorackEvent> mEventScratch;
   EurorackNoteStack mUnisonNotes;
   int mNextChannel{ 0 };

   Mode mMode{ kMode_Poly };
   bool mSync{ false };
   float mPulseWidth{ .5f };
   float mCrush{ 0 };
   float mVolume{ .5f };

   DropdownList* mModeSelector{ nullptr };
   Checkbox* mSyncCheckbox{ nullptr };
   FloatSlider* mPulseWidthSlider{ nullptr };
   FloatSlider* mCrushSlider{ nullptr };
   FloatSlider* mVolumeSlider{ nullptr };
};
