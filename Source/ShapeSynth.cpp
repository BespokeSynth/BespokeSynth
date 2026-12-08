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

    ShapeSynth.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "ShapeSynth.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include <algorithm>

#include "braids/macro_oscillator.h"
#include "braids/envelope.h"
#include "braids/vco_jitter_source.h"
#include "braids/signature_waveshaper.h"

namespace
{
   const float kSampleRate = 96000;
   const int kBlockSize = 24;

   const char* kShapeNames[] = {
      "csaw", "morph", "saw square", "sine triangle", "buzz",
      "square sub", "saw sub", "square sync", "saw sync",
      "triple saw", "triple square", "triple triangle", "triple sine", "triple ring",
      "saw swarm", "saw comb", "toy",
      "digital lp", "digital peak", "digital bp", "digital hp",
      "vosim", "vowel", "vowel fof", "harmonics",
      "fm", "feedback fm", "chaotic fm",
      "plucked", "bowed", "blown", "fluted", "struck bell", "struck drum",
      "kick", "cymbal", "snare",
      "wavetables", "wave map", "wave line", "wave paraphonic",
      "filtered noise", "twin peaks noise", "clocked noise", "granular cloud", "particle noise",
      "digital mod", "question mark"
   };
   static_assert(sizeof(kShapeNames) / sizeof(kShapeNames[0]) == braids::MACRO_OSC_SHAPE_LAST, "shape names must match shapes");

   const uint16_t kBitReductionMasks[] = { 0xc000, 0xe000, 0xf000, 0xf800, 0xff00, 0xfff0, 0xffff };
   const char* kBitDepthNames[] = { "2 bit", "3 bit", "4 bit", "6 bit", "8 bit", "12 bit", "16 bit" };
   const int kDecimationFactors[] = { 24, 12, 6, 4, 3, 2, 1 };
   const char* kSampleRateNames[] = { "4k", "8k", "16k", "24k", "32k", "48k", "96k" };
}

ShapeSynthVoiceParams::ShapeSynthVoiceParams()
{
   mWaveshaper = MakeEurorackObject<braids::SignatureWaveshaper>();
   mWaveshaper->Init((uint32_t)gRandom());
}

ShapeSynthVoiceParams::~ShapeSynthVoiceParams()
{
}

ShapeSynthVoice::ShapeSynthVoice(IDrawableModule* owner)
{
   mOscillator = MakeEurorackObject<braids::MacroOscillator>();
   mOscillator->Init();
   mOscillator->set_shape(braids::MACRO_OSC_SHAPE_CSAW);
   mEnvelope = MakeEurorackObject<braids::Envelope>();
   mEnvelope->Init();
   mEnvelope->Trigger(braids::ENV_SEGMENT_DEAD);
   mJitterSource = MakeEurorackObject<braids::VcoJitterSource>();
   mJitterSource->Init();
   InitBlockProcessor(kSampleRate, kBlockSize);
}

ShapeSynthVoice::~ShapeSynthVoice()
{
}

void ShapeSynthVoice::SetVoiceParams(IVoiceParams* params)
{
   mVoiceParams = dynamic_cast<ShapeSynthVoiceParams*>(params);
}

void ShapeSynthVoice::OnNoteOn(bool retrigger)
{
   mStrike = true;
}

void ShapeSynthVoice::OnClear()
{
   mGateLevel = 0;
}

void ShapeSynthVoice::RenderBlock(float* output, int blockSize)
{
   const ShapeSynthVoiceParams& params = *mVoiceParams;

   mEnvelope->Update(std::clamp((int)(params.mAttack * 127), 0, 127), std::clamp((int)(params.mDecay * 127), 0, 127));
   uint32_t adValue = mEnvelope->Render();

   mOscillator->set_shape((braids::MacroOscillatorShape)std::clamp(params.mShape, 0, (int)braids::MACRO_OSC_SHAPE_LAST - 1));

   //modwheel adds to timbre, pressure adds to color
   int32_t timbre = (int32_t)((params.mTimbre + mModWheel) * 32767) + (int32_t)(adValue * params.mADToTimbre * .5f);
   int32_t color = (int32_t)((params.mColor + mPressure) * 32767) + (int32_t)(adValue * params.mADToColor * .5f);
   mOscillator->set_parameters((int16_t)std::clamp(timbre, 0, 32767), (int16_t)std::clamp(color, 0, 32767));

   int32_t pitch = (int32_t)(mPitch * 128);
   pitch += mJitterSource->Render((int32_t)(params.mDrift * 4));
   pitch += (int32_t)(adValue * params.mADToPitch * 15) >> 7;
   mOscillator->set_pitch((int16_t)std::clamp(pitch, 0, 16383));

   if (mStrike)
   {
      mOscillator->Strike();
      mEnvelope->Trigger(braids::ENV_SEGMENT_ATTACK);
      mStrike = false;
   }

   uint8_t syncBuffer[kBlockSize]{};
   int16_t renderBuffer[kBlockSize];
   assert(blockSize == kBlockSize);
   mOscillator->Render(syncBuffer, renderBuffer, kBlockSize);

   int32_t gain;
   if (params.mVCAMode == ShapeSynthVoiceParams::kVCA_AD)
   {
      gain = (int32_t)(adValue * mVelocity);
      if (mEnvelope->segment() == braids::ENV_SEGMENT_DEAD)
         EndVoice();
   }
   else
   {
      float target = mGate ? mVelocity : 0;
      float timeMs = (mGate ? 1.0f : std::max(params.mGateRelease, 1.0f));
      float step = blockSize * 1000.0f / (kSampleRate * timeMs);
      if (mGateLevel < target)
         mGateLevel = std::min(target, mGateLevel + step);
      else
         mGateLevel = std::max(target, mGateLevel - step);
      gain = (int32_t)(mGateLevel * 65535);
      if (!mGate && mGateLevel == 0 && mGainLowpass == 0)
         EndVoice();
   }

   int decimationFactor = kDecimationFactors[std::clamp(params.mSampleRate, 0, 6)];
   uint16_t bitMask = kBitReductionMasks[std::clamp(params.mBitDepth, 0, 6)];
   float signatureAmount = params.mSignature * 4;
   uint16_t signature = (uint16_t)(signatureAmount * signatureAmount * 4095);
   int16_t heldSample = 0;
   for (int i = 0; i < kBlockSize; ++i)
   {
      if ((i % decimationFactor) == 0)
         heldSample = renderBuffer[i] & bitMask;
      int16_t sample = heldSample * mGainLowpass >> 16;
      mGainLowpass += (gain - mGainLowpass) >> 4;
      int16_t warped = params.mWaveshaper->Transform(sample);
      output[i] = stmlib::Mix(sample, warped, signature) / 32768.0f;
   }
}

ShapeSynth::ShapeSynth()
: mPolyMgr(this)
, mNoteInputBuffer(this)
, mWriteBuffer(gBufferSize)
{
   mPolyMgr.Init([](IDrawableModule* owner)
                 {
                    return std::unique_ptr<IMidiVoice>(new ShapeSynthVoice(owner));
                 },
                 &mVoiceParams);
}

ShapeSynth::~ShapeSynth()
{
}

void ShapeSynth::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 140);
   DROPDOWN(mShapeSelector, "shape", &mVoiceParams.mShape, 110);
   FLOATSLIDER(mTimbreSlider, "timbre", &mVoiceParams.mTimbre, 0, 1);
   FLOATSLIDER(mColorSlider, "color", &mVoiceParams.mColor, 0, 1);
   DROPDOWN(mBitDepthSelector, "bits", &mVoiceParams.mBitDepth, 50);
   UIBLOCK_SHIFTRIGHT();
   DROPDOWN(mSampleRateSelector, "rate", &mVoiceParams.mSampleRate, 40);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mSignatureSlider, "signature", &mVoiceParams.mSignature, 0, 1);
   FLOATSLIDER(mDriftSlider, "drift", &mVoiceParams.mDrift, 0, 1);
   FLOATSLIDER(mVolumeSlider, "vol", &mVolume, 0, 2);
   UIBLOCK_NEWCOLUMN();
   DROPDOWN(mVCAModeSelector, "vca", (int*)&mVoiceParams.mVCAMode, 50);
   UIBLOCK_SHIFTRIGHT();
   UIBLOCK_PUSHSLIDERWIDTH(87);
   FLOATSLIDER(mGateReleaseSlider, "release", &mVoiceParams.mGateRelease, 1, 2000);
   UIBLOCK_POPSLIDERWIDTH();
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mAttackSlider, "attack", &mVoiceParams.mAttack, 0, 1);
   FLOATSLIDER(mDecaySlider, "decay", &mVoiceParams.mDecay, 0, 1);
   FLOATSLIDER(mADToTimbreSlider, "ad>timbre", &mVoiceParams.mADToTimbre, 0, 1);
   FLOATSLIDER(mADToColorSlider, "ad>color", &mVoiceParams.mADToColor, 0, 1);
   FLOATSLIDER(mADToPitchSlider, "ad>pitch", &mVoiceParams.mADToPitch, 0, 1);
   ENDUIBLOCK(mWidth, mHeight);

   for (int i = 0; i < braids::MACRO_OSC_SHAPE_LAST; ++i)
      mShapeSelector->AddLabel(kShapeNames[i], i);
   for (int i = 0; i < 7; ++i)
   {
      mBitDepthSelector->AddLabel(kBitDepthNames[i], i);
      mSampleRateSelector->AddLabel(kSampleRateNames[i], i);
   }
   mVCAModeSelector->AddLabel("gate", ShapeSynthVoiceParams::kVCA_Gate);
   mVCAModeSelector->AddLabel("ad", ShapeSynthVoiceParams::kVCA_AD);

   mGateReleaseSlider->SetMode(FloatSlider::kSquare);
}

void ShapeSynth::Process(double time)
{
   PROFILER(ShapeSynth);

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

void ShapeSynth::PlayNote(NoteMessage note)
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

void ShapeSynth::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mGateReleaseSlider->SetShowing(mVoiceParams.mVCAMode == ShapeSynthVoiceParams::kVCA_Gate);

   mShapeSelector->Draw();
   mTimbreSlider->Draw();
   mColorSlider->Draw();
   mBitDepthSelector->Draw();
   mSampleRateSelector->Draw();
   mSignatureSlider->Draw();
   mDriftSlider->Draw();
   mVolumeSlider->Draw();
   mVCAModeSelector->Draw();
   mGateReleaseSlider->Draw();
   mAttackSlider->Draw();
   mDecaySlider->Draw();
   mADToTimbreSlider->Draw();
   mADToColorSlider->Draw();
   mADToPitchSlider->Draw();
}

void ShapeSynth::DrawModuleUnclipped()
{
   if (mDrawDebug)
      mPolyMgr.DrawDebug(mWidth + 3, 0);
}

void ShapeSynth::CheckboxUpdated(Checkbox* checkbox, double time)
{
   if (checkbox == mEnabledCheckbox)
      mPolyMgr.KillAll();
}

void ShapeSynth::LoadLayout(const ofxJSONElement& moduleInfo)
{
   mModuleSaveData.LoadString("target", moduleInfo);
   mModuleSaveData.LoadInt("voicelimit", moduleInfo, 4, -1, kNumVoices);
   mModuleSaveData.LoadBool("mono", moduleInfo, false);

   SetUpFromSaveData();
}

void ShapeSynth::SetUpFromSaveData()
{
   SetTarget(TheSynth->FindModule(mModuleSaveData.GetString("target")));

   int voiceLimit = mModuleSaveData.GetInt("voicelimit");
   if (voiceLimit <= 0)
      voiceLimit = kNumVoices;
   mPolyMgr.SetVoiceLimit(voiceLimit);

   bool mono = mModuleSaveData.GetBool("mono");
   mWriteBuffer.SetNumActiveChannels(mono ? 1 : 2);
}
