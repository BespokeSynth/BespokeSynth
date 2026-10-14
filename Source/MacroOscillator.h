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

    MacroOscillator.h
    Created: 12 Oct 2026

    polyphonic macro oscillator with two variants: "p", with 24 synthesis
    models built on the open source "plaits" firmware DSP code, and "b", with
    48 synthesis models built on the open source "braids" firmware DSP code.
    both by Emilie Gillet (MIT license, see libs/eurorack/README.md)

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

namespace braids
{
   class MacroOscillator;
   class Envelope;
   class VcoJitterSource;
   class SignatureWaveshaper;
}

//parameters for the "p" variant
class MacroOscillatorVoiceParamsP : public IVoiceParams
{
public:
   enum EnvelopeMode
   {
      kEnvelope_Ping,
      kEnvelope_LPG,
      kEnvelope_Gate
   };

   int mEngine{ 8 };
   float mHarmonics{ .5f };
   float mTimbre{ .5f };
   float mMorph{ .5f };
   float mTune{ 0 };
   float mDecay{ .5f };
   float mLPGColour{ .5f };
   float mFrequencyModAmount{ 0 };
   float mTimbreModAmount{ 0 };
   float mMorphModAmount{ 0 };
   float mAuxMix{ 0 };
   EnvelopeMode mEnvelopeMode{ kEnvelope_LPG };
   float mGateRelease{ 50 };
};

class MacroOscillatorVoiceP : public EurorackNoteVoice
{
public:
   MacroOscillatorVoiceP(IDrawableModule* owner = nullptr);
   ~MacroOscillatorVoiceP();

   //IMidiVoice
   void SetVoiceParams(IVoiceParams* params) override;

private:
   //EurorackNoteVoice
   void RenderBlock(float* output, int blockSize) override;
   void OnNoteOn(bool retrigger) override { mRetrigger = retrigger; }
   void OnClear() override { mGateLevel = 0; }

   MacroOscillatorVoiceParamsP* mVoiceParams{ nullptr };
   std::unique_ptr<plaits::Voice> mVoice;
   std::unique_ptr<char[]> mSharedBuffer;
   bool mRetrigger{ false };
   float mGateLevel{ 0 };
};

//parameters for the "b" variant
class MacroOscillatorVoiceParamsB : public IVoiceParams
{
public:
   MacroOscillatorVoiceParamsB();
   ~MacroOscillatorVoiceParamsB();

   enum VCAMode
   {
      kVCA_Gate,
      kVCA_AD
   };

   int mShape{ 0 };
   float mTimbre{ .5f };
   float mColor{ .5f };
   float mTune{ 0 };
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

class MacroOscillatorVoiceB : public EurorackNoteVoice
{
public:
   MacroOscillatorVoiceB(IDrawableModule* owner = nullptr);
   ~MacroOscillatorVoiceB();

   //IMidiVoice
   void SetVoiceParams(IVoiceParams* params) override;

private:
   //EurorackNoteVoice
   void RenderBlock(float* output, int blockSize) override;
   void OnNoteOn(bool retrigger) override;
   void OnClear() override;

   MacroOscillatorVoiceParamsB* mVoiceParams{ nullptr };
   std::unique_ptr<braids::MacroOscillator> mOscillator;
   std::unique_ptr<braids::Envelope> mEnvelope;
   std::unique_ptr<braids::VcoJitterSource> mJitterSource;
   bool mStrike{ false };
   float mGateLevel{ 0 };
   uint16_t mGainLowpass{ 0 };
};

class MacroOscillator : public IAudioSource, public INoteReceiver, public IDrawableModule, public IDropdownListener, public IFloatSliderListener
{
public:
   MacroOscillator();
   ~MacroOscillator();
   static IDrawableModule* Create() { return new MacroOscillator(); }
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

   void DropdownUpdated(DropdownList* list, int oldVal, double time) override;
   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}
   void CheckboxUpdated(Checkbox* checkbox, double time) override;

   bool HasDebugDraw() const override { return true; }

   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;

   bool IsEnabled() const override { return mEnabled; }

private:
   enum Variant
   {
      kVariant_B,
      kVariant_P
   };

   //IDrawableModule
   void DrawModule() override;
   void DrawModuleUnclipped() override;

   void UpdateLayout();
   PolyphonyMgr& GetActivePolyMgr() { return mVariant == kVariant_P ? mPolyMgrP : mPolyMgrB; }

   PolyphonyMgr mPolyMgrP;
   PolyphonyMgr mPolyMgrB;
   NoteInputBuffer mNoteInputBuffer;
   MacroOscillatorVoiceParamsP mVoiceParamsP;
   MacroOscillatorVoiceParamsB mVoiceParamsB;
   ChannelBuffer mWriteBuffer;
   Variant mVariant{ kVariant_P };
   Variant mProcessedVariant{ kVariant_P };

   //shared between the variants
   float mVolume{ .8f };
   float mTune{ 0 };
   float mTimbre{ .5f };
   float mDecay{ .5f };
   float mGateRelease{ 50 };

   DropdownList* mVariantSelector{ nullptr };
   FloatSlider* mVolumeSlider{ nullptr };
   FloatSlider* mTuneSlider{ nullptr };
   FloatSlider* mTimbreSlider{ nullptr };
   FloatSlider* mDecaySlider{ nullptr };
   FloatSlider* mGateReleaseSlider{ nullptr };

   //"p" variant
   DropdownList* mEngineSelector{ nullptr };
   FloatSlider* mHarmonicsSlider{ nullptr };
   FloatSlider* mMorphSlider{ nullptr };
   FloatSlider* mAuxMixSlider{ nullptr };
   DropdownList* mEnvelopeModeSelector{ nullptr };
   FloatSlider* mLPGColourSlider{ nullptr };
   FloatSlider* mFrequencyModSlider{ nullptr };
   FloatSlider* mTimbreModSlider{ nullptr };
   FloatSlider* mMorphModSlider{ nullptr };
   std::vector<IUIControl*> mControlsP;
   ofVec2f mTimbrePositionP, mDecayPositionP, mGateReleasePositionP;
   float mHeightP{ 0 };

   //"b" variant
   DropdownList* mShapeSelector{ nullptr };
   FloatSlider* mColorSlider{ nullptr };
   DropdownList* mBitDepthSelector{ nullptr };
   DropdownList* mSampleRateSelector{ nullptr };
   FloatSlider* mSignatureSlider{ nullptr };
   FloatSlider* mDriftSlider{ nullptr };
   DropdownList* mVCAModeSelector{ nullptr };
   FloatSlider* mAttackSlider{ nullptr };
   FloatSlider* mADToTimbreSlider{ nullptr };
   FloatSlider* mADToColorSlider{ nullptr };
   FloatSlider* mADToPitchSlider{ nullptr };
   std::vector<IUIControl*> mControlsB;
   ofVec2f mTimbrePositionB, mDecayPositionB, mGateReleasePositionB;
   float mHeightB{ 0 };
};
