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
#include "PolyphonyMgr.h"
#include "IVoiceParams.h"
#include "ChannelBuffer.h"

#include <memory>
#include <vector>

namespace rings
{
   class Part;
   class StringSynthPart;
   class Strummer;
}

class ResonatorParams : public IVoiceParams
{
public:
   enum VoiceMode
   {
      kVoices_Poly = 0, //each note gets its own resonator, managed by PolyphonyMgr
      kVoices_1 = 1, //the rest of the values are the number of voices that share one resonator
      kVoices_2 = 2,
      kVoices_4 = 4
   };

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

   int mModel{ 0 };
   VoiceMode mVoiceMode{ kVoices_1 };
   int mStringSynthFx{ 0 };
   ExciterMode mExciterMode{ kExciter_Internal };
   float mStructure{ .25f };
   float mBrightness{ .5f };
   float mVelocityToBrightness{ 0.2f };
   float mRing{ .5f };
   float mReleaseDamping{ 0.0f };
   float mPosition{ .5f };
   OutputMode mOutputMode{ kOutput_Summed };

   //shared state for the voices, rather than controls
   const float* mInput[2]{}; //input audio for the current buffer
   int mInputFrames{ 0 };
   double mLastStrumTime{ -9999 };
};

//one instance of the "rings" DSP, with up to 4 voices that get struck in turn
class ResonatorEngine
{
public:
   ResonatorEngine();
   ~ResonatorEngine();

   void Reset(); //silence the resonator
   void NoteOn(float pitch, float strength);
   void NoteOff(float pitch); //release the voices that were struck with this pitch
   void ReleaseAll();
   void Strum(float strength); //strike the current pitch again
   void SetPitch(float pitch) { mPitch = pitch; }
   void SetModulation(float pitchBend, float modWheel, float pressure);
   void SetInputGate(bool open) { mInputGateOpen = open; }
   void ProcessBlock(ResonatorParams& params, int polyphony, const float* const* input, float* const* output, int blockSize);

private:
   static constexpr int kMaxVoices = 4;

   std::unique_ptr<rings::Part> mPart;
   std::unique_ptr<rings::StringSynthPart> mStringSynth;
   std::unique_ptr<rings::Strummer> mStrummer;
   std::vector<uint16_t> mReverbBuffer;
   int mPolyphony{ -1 };
   int mStringSynthPolyphony{ -1 };
   bool mStrumPending{ false };
   float mStrumStrength{ 1 };
   float mPitch{ 48 };
   bool mReleased{ false }; //whether the note that set mPitch has been released
   float mVoicePitch[kMaxVoices]{};
   bool mVoiceReleased[kMaxVoices]{};
   float mPitchBend{ 0 };
   float mModWheel{ 0 };
   float mPressure{ 0 };
   float mInputLevel{ 0 };
   bool mInputGateOpen{ true };
   float mInputGateLevel{ 0 };
};

//a note in "poly" mode
class ResonatorVoice : public EurorackNoteVoice
{
public:
   ResonatorVoice(IDrawableModule* owner = nullptr);

   //IMidiVoice
   bool Process(double time, ChannelBuffer* out, int oversampling) override;
   void SetVoiceParams(IVoiceParams* params) override;

private:
   //EurorackNoteVoice
   void RenderMultichannelBlock(const float* const* input, float* const* output, int blockSize) override;
   const float* GetInput(int channel, int& numFrames) override;
   void OnNoteOn(bool retrigger) override;
   void OnNoteOff() override;
   void OnClear() override;

   ResonatorParams* mVoiceParams{ nullptr };
   ResonatorEngine mEngine;
   bool mNeedsReset{ false };
};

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

   bool HasDebugDraw() const override { return true; }

   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;

   bool IsEnabled() const override { return mEnabled; }

private:
   //IDrawableModule
   void DrawModule() override;
   void DrawModuleUnclipped() override;

   bool IsPoly() const { return mParams.mVoiceMode == ResonatorParams::kVoices_Poly; }
   void ProcessShared(double time, const float* const* input, float* const* output, int bufferSize);
   void ProcessPoly(double time, const float* const* input, int bufferSize);
   void SilenceVoices();

   ResonatorParams mParams;

   //for the modes where the voices share one resonator
   ResonatorEngine mEngine;
   EurorackBlockProcessor mBlockProcessor;
   ModulationParameters mModulation;

   //for "poly" mode
   PolyphonyMgr mPolyMgr;
   NoteInputBuffer mNoteInputBuffer;
   ChannelBuffer mWriteBuffer;

   EurorackEventQueue mEvents;
   std::vector<EurorackEvent> mEventScratch;
   bool mWasPoly{ false };
   bool mSilenced{ false };
   float mVolume{ 1 };

   DropdownList* mModelSelector{ nullptr };
   DropdownList* mVoiceModeSelector{ nullptr };
   DropdownList* mStringSynthFxSelector{ nullptr };
   DropdownList* mExciterModeSelector{ nullptr };
   FloatSlider* mStructureSlider{ nullptr };
   FloatSlider* mBrightnessSlider{ nullptr };
   FloatSlider* mVelocityToBrightnessSlider{ nullptr };
   FloatSlider* mRingSlider{ nullptr };
   FloatSlider* mReleaseDampingSlider{ nullptr };
   FloatSlider* mPositionSlider{ nullptr };
   FloatSlider* mVolumeSlider{ nullptr };
   DropdownList* mOutputModeSelector{ nullptr };
};
