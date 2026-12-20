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

    MacroSynth.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "MacroSynth.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include <algorithm>

#include "plaits/dsp/voice.h"

namespace
{
   const int kSharedBufferSize = 16384;
   const char* kEngineNames[] = {
      "virt analog filt", "phase dist", "6op fm 1", "6op fm 2", "6op fm 3", "wave terrain", "string machine", "chiptune",
      "virtual analog", "waveshaping", "2op fm", "formant", "harmonic", "wavetable", "chords", "speech",
      "swarm", "noise", "particle", "string", "modal", "bass drum", "snare drum", "hi hat"
   };
   const int kNumEngines = sizeof(kEngineNames) / sizeof(kEngineNames[0]);
}

MacroSynthVoice::MacroSynthVoice(IDrawableModule* owner)
{
   mVoice = MakeEurorackObject<plaits::Voice>();
   mSharedBuffer = std::make_unique<char[]>(kSharedBufferSize);
   stmlib::BufferAllocator allocator(mSharedBuffer.get(), kSharedBufferSize);
   mVoice->Init(&allocator);
   InitBlockProcessor(plaits::kSampleRate, plaits::kBlockSize);
}

MacroSynthVoice::~MacroSynthVoice()
{
}

void MacroSynthVoice::SetVoiceParams(IVoiceParams* params)
{
   mVoiceParams = dynamic_cast<MacroSynthVoiceParams*>(params);
}

void MacroSynthVoice::RenderBlock(float* output, int blockSize)
{
   const MacroSynthVoiceParams& params = *mVoiceParams;

   if (mNeedsReset)
   {
      mNeedsReset = false;
      mVoice->Reset();
      mGateLevel = 0;
      mBlocksUntilTrigger = plaits::kTriggerDelay - 1;
   }

   float modOffsets[MacroSynthVoiceParams::kNumModTargets]{};
   modOffsets[params.mModWheelTarget] += mModWheel;
   modOffsets[params.mPressureTarget] += mPressure;

   plaits::Patch patch{};
   patch.note = mPitch;
   patch.harmonics = std::clamp(params.mHarmonics + modOffsets[MacroSynthVoiceParams::kModTarget_Harmonics], 0.0f, 1.0f);
   patch.timbre = std::clamp(params.mTimbre + modOffsets[MacroSynthVoiceParams::kModTarget_Timbre], 0.0f, 1.0f);
   patch.morph = std::clamp(params.mMorph + modOffsets[MacroSynthVoiceParams::kModTarget_Morph], 0.0f, 1.0f);
   patch.frequency_modulation_amount = params.mFrequencyModAmount;
   patch.timbre_modulation_amount = params.mTimbreModAmount;
   patch.morph_modulation_amount = params.mMorphModAmount;
   patch.engine = std::clamp(params.mEngine, 0, kNumEngines - 1);
   patch.decay = params.mDecay;
   patch.lpg_colour = params.mLPGColor;

   plaits::Modulations modulations{};

   //the trigger input needs to go low for a block to register a new note on a voice that is already gated
   bool trigger = mGate && !mRetrigger;
   mRetrigger = false;

   float gain = 1;
   switch (params.mEnvelopeMode)
   {
      case MacroSynthVoiceParams::kEnvelope_Ping:
         modulations.trigger_patched = true;
         modulations.trigger = trigger ? 1 : 0;
         gain = mVelocity;
         break;
      case MacroSynthVoiceParams::kEnvelope_LPG:
         modulations.trigger_patched = true;
         modulations.trigger = trigger ? 1 : 0;
         modulations.level_patched = true;
         modulations.level = mGate ? mVelocity : 0;
         break;
      case MacroSynthVoiceParams::kEnvelope_Gate:
      {
         float target = mGate ? mVelocity : 0;
         float timeMs = (mGate ? 1.0f : std::max(params.mGateRelease, 1.0f));
         float step = blockSize * 1000.0f / (plaits::kSampleRate * timeMs);
         if (mGateLevel < target)
            mGateLevel = std::min(target, mGateLevel + step);
         else
            mGateLevel = std::max(target, mGateLevel - step);
         gain = mGateLevel;
         if (!mGate && mGateLevel == 0)
            EndVoice();
         break;
      }
   }

   plaits::Voice::Frame frames[plaits::kMaxBlockSize];
   assert(blockSize <= (int)plaits::kMaxBlockSize);
   mVoice->Render(patch, modulations, frames, blockSize);

   //engines that envelope themselves can still be sounding the previous note until the delayed trigger reaches them
   if (mBlocksUntilTrigger > 0)
   {
      --mBlocksUntilTrigger;
      if (modulations.trigger_patched && mVoice->lpg_bypassed())
         gain = 0;
   }

   //in ping and lpg modes, end the voice once the low pass gate has closed. plaits delays triggers by a few blocks, so wait for the trigger to register before checking.
   //engines that envelope themselves bypass the low pass gate, and are ended by EurorackNoteVoice's silence detection instead
   const float kLPGClosedGain = 1e-4f;
   const int kTriggerSettleBlocks = plaits::kTriggerDelay + 2;
   if (mBlocksSinceNoteOn < kTriggerSettleBlocks)
      ++mBlocksSinceNoteOn;
   else if (params.mEnvelopeMode != MacroSynthVoiceParams::kEnvelope_Gate && !mGate && !mVoice->lpg_bypassed() && mVoice->lpg_gain() < kLPGClosedGain)
      EndVoice();

   //plaits adds one lsb of dc offset to its output, remove it so that silence is actually silent
   float auxMix = std::clamp(params.mAuxMix + modOffsets[MacroSynthVoiceParams::kModTarget_AuxMix], 0.0f, 1.0f);
   for (int i = 0; i < blockSize; ++i)
   {
      float main = -(frames[i].out - 1) / 32768.0f;
      float aux = -(frames[i].aux - 1) / 32768.0f;
      output[i] = (main * (1 - auxMix) + aux * auxMix) * gain;
   }
}

MacroSynth::MacroSynth()
: mPolyMgr(this)
, mNoteInputBuffer(this)
, mWriteBuffer(gBufferSize)
{
   mPolyMgr.Init([](IDrawableModule* owner)
                 {
                    return std::unique_ptr<IMidiVoice>(new MacroSynthVoice(owner));
                 },
                 &mVoiceParams);
}

MacroSynth::~MacroSynth()
{
}

void MacroSynth::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 140);
   DROPDOWN(mEngineSelector, "model", &mVoiceParams.mEngine, 100);
   FLOATSLIDER(mHarmonicsSlider, "harmonics", &mVoiceParams.mHarmonics, 0, 1);
   FLOATSLIDER(mTimbreSlider, "timbre", &mVoiceParams.mTimbre, 0, 1);
   FLOATSLIDER(mMorphSlider, "morph", &mVoiceParams.mMorph, 0, 1);
   FLOATSLIDER(mAuxMixSlider, "aux mix", &mVoiceParams.mAuxMix, 0, 1);
   FLOATSLIDER(mVolumeSlider, "vol", &mVolume, 0, 2);
   DROPDOWN(mModWheelTargetSelector, "modwheel", (int*)&mVoiceParams.mModWheelTarget, 70);
   mModWheelTargetSelector->DrawLabel(true);
   UIBLOCK_NEWCOLUMN();
   DROPDOWN(mEnvelopeModeSelector, "env", (int*)&mVoiceParams.mEnvelopeMode, 90);
   FLOATSLIDER(mDecaySlider, "decay", &mVoiceParams.mDecay, 0, 1);
   FLOATSLIDER(mLPGColorSlider, "lpg color", &mVoiceParams.mLPGColor, 0, 1);
   UIBLOCK_SHIFTUP(); //release takes the place of lpg color in "gate" mode
   FLOATSLIDER(mGateReleaseSlider, "release", &mVoiceParams.mGateRelease, 1, 2000);
   FLOATSLIDER(mFrequencyModSlider, "env>freq", &mVoiceParams.mFrequencyModAmount, -1, 1);
   FLOATSLIDER(mTimbreModSlider, "env>timbre", &mVoiceParams.mTimbreModAmount, -1, 1);
   FLOATSLIDER(mMorphModSlider, "env>morph", &mVoiceParams.mMorphModAmount, -1, 1);
   DROPDOWN(mPressureTargetSelector, "pressure", (int*)&mVoiceParams.mPressureTarget, 70);
   mPressureTargetSelector->DrawLabel(true);
   ENDUIBLOCK(mWidth, mHeight);

   mFrequencyModSlider->AddDetent(0);
   mTimbreModSlider->AddDetent(0);
   mMorphModSlider->AddDetent(0);

   for (int i = 8; i < kNumEngines; ++i)
      mEngineSelector->AddLabel(kEngineNames[i], i);
   //put the 8 new engines after the original engines
   for (int i = 0; i < 8; ++i)
      mEngineSelector->AddLabel(kEngineNames[i], i);
   mEnvelopeModeSelector->AddLabel("ping", MacroSynthVoiceParams::kEnvelope_Ping);
   mEnvelopeModeSelector->AddLabel("lowpass gate", MacroSynthVoiceParams::kEnvelope_LPG);
   mEnvelopeModeSelector->AddLabel("gate", MacroSynthVoiceParams::kEnvelope_Gate);

   for (auto* selector : { mModWheelTargetSelector, mPressureTargetSelector })
   {
      selector->AddLabel("none", MacroSynthVoiceParams::kModTarget_None);
      selector->AddLabel("harmonics", MacroSynthVoiceParams::kModTarget_Harmonics);
      selector->AddLabel("timbre", MacroSynthVoiceParams::kModTarget_Timbre);
      selector->AddLabel("morph", MacroSynthVoiceParams::kModTarget_Morph);
      selector->AddLabel("aux mix", MacroSynthVoiceParams::kModTarget_AuxMix);
   }

   mGateReleaseSlider->SetMode(FloatSlider::kSquare);
}

void MacroSynth::Process(double time)
{
   PROFILER(MacroSynth);

   IAudioReceiver* target = GetTarget();

   if (!mEnabled || target == nullptr)
      return;

   mNoteInputBuffer.Process(time);

   ComputeSliders(0);

   int bufferSize = target->GetBuffer()->BufferSize();
   assert(bufferSize == gBufferSize);

   mWriteBuffer.Clear();
   mPolyMgr.Process(time, &mWriteBuffer, bufferSize);

   SyncOutputBuffer(mWriteBuffer.NumActiveChannels());
   for (int ch = 0; ch < mWriteBuffer.NumActiveChannels(); ++ch)
   {
      Mult(mWriteBuffer.GetChannel(ch), mVolume, bufferSize);
      GetVizBuffer()->WriteChunk(mWriteBuffer.GetChannel(ch), mWriteBuffer.BufferSize(), ch);
      Add(target->GetBuffer()->GetChannel(ch), mWriteBuffer.GetChannel(ch), gBufferSize);
   }
}

void MacroSynth::PlayNote(NoteMessage note)
{
   if (!mEnabled)
      return;

   if (!NoteInputBuffer::IsTimeWithinFrame(note.time) && GetTarget())
   {
      mNoteInputBuffer.QueueNote(note);
      return;
   }

   if (note.velocity > 0)
      mPolyMgr.Start(note.time, note.pitch, note.velocity / 127.0f, note.voiceIdx, note.modulation);
   else
      mPolyMgr.Stop(note.time, note.pitch, note.voiceIdx);
}

void MacroSynth::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   bool gateMode = mVoiceParams.mEnvelopeMode == MacroSynthVoiceParams::kEnvelope_Gate;
   mLPGColorSlider->SetShowing(!gateMode);
   mGateReleaseSlider->SetShowing(gateMode);

   mEngineSelector->Draw();
   mHarmonicsSlider->Draw();
   mTimbreSlider->Draw();
   mMorphSlider->Draw();
   mAuxMixSlider->Draw();
   mVolumeSlider->Draw();
   mEnvelopeModeSelector->Draw();
   mDecaySlider->Draw();
   mLPGColorSlider->Draw();
   mGateReleaseSlider->Draw();
   mFrequencyModSlider->Draw();
   mTimbreModSlider->Draw();
   mMorphModSlider->Draw();
   mModWheelTargetSelector->Draw();
   mPressureTargetSelector->Draw();
}

void MacroSynth::DrawModuleUnclipped()
{
   if (mDrawDebug)
      mPolyMgr.DrawDebug(mWidth + 3, 0);
}

void MacroSynth::CheckboxUpdated(Checkbox* checkbox, double time)
{
   if (checkbox == mEnabledCheckbox)
      mPolyMgr.KillAll();
}

void MacroSynth::LoadLayout(const ofxJSONElement& moduleInfo)
{
   mModuleSaveData.LoadString("target", moduleInfo);
   mModuleSaveData.LoadInt("voicelimit", moduleInfo, 4, -1, kNumVoices);
   mModuleSaveData.LoadBool("mono", moduleInfo, false);

   SetUpFromSaveData();
}

void MacroSynth::SetUpFromSaveData()
{
   SetTarget(TheSynth->FindModule(mModuleSaveData.GetString("target")));

   int voiceLimit = mModuleSaveData.GetInt("voicelimit");
   if (voiceLimit <= 0)
      voiceLimit = kNumVoices;
   mPolyMgr.SetVoiceLimit(voiceLimit);

   bool mono = mModuleSaveData.GetBool("mono");
   mWriteBuffer.SetNumActiveChannels(mono ? 1 : 2);
}
