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

    CrossModulator.h
    Created: 12 Oct 2026

    cross-modulation/ring modulation/vocoder between a carrier and a modulator,
    built on the open source "warps" firmware DSP code by Emilie Gillet (MIT
    license, see libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include "IAudioProcessor.h"
#include "IDrawableModule.h"
#include "INoteReceiver.h"
#include "VocoderCarrierInput.h"
#include "Slider.h"
#include "Checkbox.h"
#include "DropdownList.h"
#include "EurorackUtils.h"

#include <memory>
#include <vector>

namespace warps
{
   class Modulator;
}

class CrossModulator : public IAudioProcessor, public IDrawableModule, public INoteReceiver, public VocoderBase, public IFloatSliderListener, public IDropdownListener
{
public:
   CrossModulator();
   virtual ~CrossModulator();
   static IDrawableModule* Create() { return new CrossModulator(); }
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

   //VocoderBase
   void SetCarrierBuffer(float* buffer, int bufferSize) override;

   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override {}

   bool IsEnabled() const override { return mEnabled; }

private:
   //IDrawableModule
   void DrawModule() override;

   void ProcessBlock(const float* const* input, float* const* output, int blockSize);
   void UpdateCarrierLabels();

   enum class CarrierType
   {
      External,
      Sine,
      Triangle,
      Saw
   };

   std::unique_ptr<warps::Modulator> mModulator;
   EurorackBlockProcessor mBlockProcessor;
   std::vector<float> mCarrierBuffer;
   bool mCarrierBufferSet{ false };
   bool mShowingVocoderCarrierLabels{ false };

   float mAlgorithm{ 0 };
   float mTimbre{ .5f };
   float mCarrierLevel{ .5f };
   float mModulatorLevel{ .5f };
   int mCarrierType{ 0 };
   float mCarrierNote{ 48 };
   bool mFrequencyShifter{ false };
   float mVolume{ 1 };

   FloatSlider* mAlgorithmSlider{ nullptr };
   FloatSlider* mTimbreSlider{ nullptr };
   FloatSlider* mCarrierLevelSlider{ nullptr };
   FloatSlider* mModulatorLevelSlider{ nullptr };
   DropdownList* mCarrierTypeSelector{ nullptr };
   FloatSlider* mCarrierNoteSlider{ nullptr };
   Checkbox* mFrequencyShifterCheckbox{ nullptr };
   FloatSlider* mVolumeSlider{ nullptr };
};
