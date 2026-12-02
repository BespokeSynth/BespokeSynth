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

    ShapeSynth.h
    Created: 12 Oct 2026

    polyphonic macro oscillator with 48 synthesis models, from analog
    waveforms to physical models, formants, noise and wavetables, built on the
    open source "braids" firmware DSP code by Emilie Gillet (MIT license, see
    libs/eurorack/README.md)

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

namespace braids
{
   class MacroOscillator;
   class Envelope;
   class VcoJitterSource;
   class SignatureWaveshaper;
}

class ShapeSynthVoiceParams : public IVoiceParams
{
public:
   ShapeSynthVoiceParams();
   ~ShapeSynthVoiceParams();

   enum VCAMode
   {
      kVCA_Gate,
      kVCA_AD
   };

   int mShape{ 0 };
   float mTimbre{ .5f };
   float mColor{ .5f };
   VCAMode mVCAMode{ kVCA_Gate };
   float mGateRelease{ 50 };
   float mAttack{ 0 };
   float mDecay{ .5f };
   float mADToTimbre{ 0 };
   float mADToColor{ 0 };
   float mADToPitch{ 0 };
   int mBitDepth{ 6 };
   int mSampleRate{ 6 };
   float mSignature{ 0 };
   float mDrift{ 0 };

   std::unique_ptr<braids::SignatureWaveshaper> mWaveshaper;
};

class ShapeSynthVoice : public EurorackNoteVoice
{
public:
   ShapeSynthVoice(IDrawableModule* owner = nullptr);
   ~ShapeSynthVoice();

   //IMidiVoice
   void SetVoiceParams(IVoiceParams* params) override;

private:
   //EurorackNoteVoice
   void RenderBlock(float* output, int blockSize) override;
   void OnNoteOn(bool retrigger) override;
   void OnClear() override;

   ShapeSynthVoiceParams* mVoiceParams{ nullptr };
   std::unique_ptr<braids::MacroOscillator> mOscillator;
   std::unique_ptr<braids::Envelope> mEnvelope;
   std::unique_ptr<braids::VcoJitterSource> mJitterSource;
   bool mStrike{ false };
   float mGateLevel{ 0 };
   uint16_t mGainLowpass{ 0 };
};

class ShapeSynth : public IAudioSource, public INoteReceiver, public IDrawableModule, public IDropdownListener, public IFloatSliderListener
{
public:
   ShapeSynth();
   ~ShapeSynth();
   static IDrawableModule* Create() { return new ShapeSynth(); }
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
   ShapeSynthVoiceParams mVoiceParams;
   ChannelBuffer mWriteBuffer;
   float mVolume{ 1.0f };

   DropdownList* mShapeSelector{ nullptr };
   FloatSlider* mTimbreSlider{ nullptr };
   FloatSlider* mColorSlider{ nullptr };
   DropdownList* mBitDepthSelector{ nullptr };
   DropdownList* mSampleRateSelector{ nullptr };
   FloatSlider* mSignatureSlider{ nullptr };
   FloatSlider* mDriftSlider{ nullptr };
   FloatSlider* mVolumeSlider{ nullptr };
   DropdownList* mVCAModeSelector{ nullptr };
   FloatSlider* mGateReleaseSlider{ nullptr };
   FloatSlider* mAttackSlider{ nullptr };
   FloatSlider* mDecaySlider{ nullptr };
   FloatSlider* mADToTimbreSlider{ nullptr };
   FloatSlider* mADToColorSlider{ nullptr };
   FloatSlider* mADToPitchSlider{ nullptr };
};
