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

    MacroSynth.h
    Created: 12 Oct 2026

    polyphonic macro oscillator with 24 synthesis models, an internal envelope
    and a lowpass gate, built on the open source "plaits" firmware DSP code by
    Emilie Gillet (MIT license, see libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include "IAudioSource.h"
#include "INoteReceiver.h"
#include "IDrawableModule.h"
#include "PolyphonyMgr.h"
#include "IVoiceParams.h"
#include "Slider.h"
#include "DropdownList.h"
#include "ChannelBuffer.h"
#include "EurorackUtils.h"

#include <memory>

namespace plaits
{
   class Voice;
}

class MacroSynthVoiceParams : public IVoiceParams
{
public:
   enum EnvelopeMode
   {
      kEnvelope_Ping,
      kEnvelope_LPG,
      kEnvelope_Gate
   };

   //parameters that the notes' modwheel and pressure can be added to
   enum ModTarget
   {
      kModTarget_None,
      kModTarget_Harmonics,
      kModTarget_Timbre,
      kModTarget_Morph,
      kModTarget_AuxMix,
      kNumModTargets
   };

   int mEngine{ 8 };
   float mHarmonics{ .25f };
   float mTimbre{ .5f };
   float mMorph{ .5f };
   float mDecay{ .5f };
   float mLPGColor{ .5f };
   float mFrequencyModAmount{ 0 };
   float mTimbreModAmount{ 0 };
   float mMorphModAmount{ 0 };
   float mAuxMix{ 0 };
   EnvelopeMode mEnvelopeMode{ kEnvelope_LPG };
   float mGateRelease{ 50 };
   ModTarget mModWheelTarget{ kModTarget_None };
   ModTarget mPressureTarget{ kModTarget_None };
};

class MacroSynthVoice : public EurorackNoteVoice
{
public:
   MacroSynthVoice(IDrawableModule* owner = nullptr);
   ~MacroSynthVoice();

   //IMidiVoice
   void SetVoiceParams(IVoiceParams* params) override;

private:
   //EurorackNoteVoice
   void RenderBlock(float* output, int blockSize) override;
   void OnNoteOn(bool retrigger) override
   {
      mRetrigger = retrigger;
      mBlocksSinceNoteOn = 0;
   }
   void OnClear() override { mNeedsReset = true; }

   MacroSynthVoiceParams* mVoiceParams{ nullptr };
   std::unique_ptr<plaits::Voice> mVoice;
   std::unique_ptr<char[]> mSharedBuffer;
   bool mNeedsReset{ false };
   bool mRetrigger{ false };
   int mBlocksUntilTrigger{ 0 };
   int mBlocksSinceNoteOn{ 0 };
   float mGateLevel{ 0 };
};

class MacroSynth : public IAudioSource, public INoteReceiver, public IDrawableModule, public IDropdownListener, public IFloatSliderListener
{
public:
   MacroSynth();
   ~MacroSynth();
   static IDrawableModule* Create() { return new MacroSynth(); }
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

   void DropdownUpdated(DropdownList* list, int oldVal, double time) override {}
   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}
   void CheckboxUpdated(Checkbox* checkbox, double time) override;

   bool HasDebugDraw() const override { return true; }

   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;

   bool IsEnabled() const override { return mEnabled; }

private:
   //IDrawableModule
   void DrawModule() override;
   void DrawModuleUnclipped() override;

   PolyphonyMgr mPolyMgr;
   NoteInputBuffer mNoteInputBuffer;
   MacroSynthVoiceParams mVoiceParams;
   ChannelBuffer mWriteBuffer;
   float mVolume{ 1.0f };

   DropdownList* mEngineSelector{ nullptr };
   FloatSlider* mHarmonicsSlider{ nullptr };
   FloatSlider* mTimbreSlider{ nullptr };
   FloatSlider* mMorphSlider{ nullptr };
   FloatSlider* mAuxMixSlider{ nullptr };
   FloatSlider* mVolumeSlider{ nullptr };
   DropdownList* mEnvelopeModeSelector{ nullptr };
   FloatSlider* mDecaySlider{ nullptr };
   FloatSlider* mLPGColorSlider{ nullptr };
   FloatSlider* mGateReleaseSlider{ nullptr };
   FloatSlider* mFrequencyModSlider{ nullptr };
   FloatSlider* mTimbreModSlider{ nullptr };
   FloatSlider* mMorphModSlider{ nullptr };
   DropdownList* mModWheelTargetSelector{ nullptr };
   DropdownList* mPressureTargetSelector{ nullptr };
};
