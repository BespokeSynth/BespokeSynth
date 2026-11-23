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
#include "braids/macro_oscillator.h"
#include "braids/envelope.h"
#include "braids/vco_jitter_source.h"
#include "braids/signature_waveshaper.h"

namespace
{
   const float kSampleRateB = 96000;
   const int kBlockSizeB = 24;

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

   const int kSharedBufferSize = 16384;
   const char* kEngineNames[] = {
      "virt analog filt", "phase dist", "6op fm 1", "6op fm 2", "6op fm 3", "wave terrain", "string machine", "chiptune",
      "virtual analog", "waveshaping", "2op fm", "formant", "harmonic", "wavetable", "chords", "speech",
      "swarm", "noise", "particle", "string", "modal", "bass drum", "snare drum", "hi hat"
   };
   const int kNumEngines = sizeof(kEngineNames) / sizeof(kEngineNames[0]);

   const float kRowHeight = 17;
}

MacroSynthVoiceP::MacroSynthVoiceP(IDrawableModule* owner)
{
   mVoice = std::make_unique<plaits::Voice>();
   mSharedBuffer = std::make_unique<char[]>(kSharedBufferSize);
   stmlib::BufferAllocator allocator(mSharedBuffer.get(), kSharedBufferSize);
   mVoice->Init(&allocator);
   InitBlockProcessor(plaits::kSampleRate, plaits::kBlockSize);
}

MacroSynthVoiceP::~MacroSynthVoiceP()
{
}

void MacroSynthVoiceP::SetVoiceParams(IVoiceParams* params)
{
   mVoiceParams = dynamic_cast<MacroSynthVoiceParamsP*>(params);
}

void MacroSynthVoiceP::RenderBlock(float* output, int blockSize)
{
   const MacroSynthVoiceParamsP& params = *mVoiceParams;

   plaits::Patch patch{};
   patch.note = mPitch;
   patch.harmonics = params.mHarmonics;
   patch.timbre = params.mTimbre;
   patch.morph = params.mMorph;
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
      case MacroSynthVoiceParamsP::kEnvelope_Ping:
         modulations.trigger_patched = true;
         modulations.trigger = trigger ? 1 : 0;
         gain = mVelocity;
         break;
      case MacroSynthVoiceParamsP::kEnvelope_LPG:
         modulations.trigger_patched = true;
         modulations.trigger = trigger ? 1 : 0;
         modulations.level_patched = true;
         modulations.level = mGate ? mVelocity : 0;
         break;
      case MacroSynthVoiceParamsP::kEnvelope_Gate:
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

   //in ping and lpg modes, end the voice once the low pass gate has closed. plaits delays triggers by a few blocks, so wait for the trigger to register before checking.
   //engines that envelope themselves bypass the low pass gate, and are ended by EurorackNoteVoice's silence detection instead
   const float kLPGClosedGain = 1e-4f;
   const int kTriggerSettleBlocks = plaits::kTriggerDelay + 2;
   if (mBlocksSinceNoteOn < kTriggerSettleBlocks)
      ++mBlocksSinceNoteOn;
   else if (params.mEnvelopeMode != MacroSynthVoiceParamsP::kEnvelope_Gate && !mGate && !mVoice->lpg_bypassed() && mVoice->lpg_gain() < kLPGClosedGain)
      EndVoice();

   //plaits adds one lsb of dc offset to its output, remove it so that silence is actually silent
   float auxMix = params.mAuxMix;
   for (int i = 0; i < blockSize; ++i)
   {
      float main = -(frames[i].out - 1) / 32768.0f;
      float aux = -(frames[i].aux - 1) / 32768.0f;
      output[i] = (main * (1 - auxMix) + aux * auxMix) * gain;
   }
}

MacroSynthVoiceParamsB::MacroSynthVoiceParamsB()
{
   mWaveshaper = std::make_unique<braids::SignatureWaveshaper>();
   mWaveshaper->Init((uint32_t)gRandom());
}

MacroSynthVoiceParamsB::~MacroSynthVoiceParamsB()
{
}

MacroSynthVoiceB::MacroSynthVoiceB(IDrawableModule* owner)
{
   mOscillator = std::make_unique<braids::MacroOscillator>();
   mOscillator->Init();
   mOscillator->set_shape(braids::MACRO_OSC_SHAPE_CSAW);
   mEnvelope = std::make_unique<braids::Envelope>();
   mEnvelope->Init();
   mEnvelope->Trigger(braids::ENV_SEGMENT_DEAD);
   mJitterSource = std::make_unique<braids::VcoJitterSource>();
   mJitterSource->Init();
   InitBlockProcessor(kSampleRateB, kBlockSizeB);
}

MacroSynthVoiceB::~MacroSynthVoiceB()
{
}

void MacroSynthVoiceB::SetVoiceParams(IVoiceParams* params)
{
   mVoiceParams = dynamic_cast<MacroSynthVoiceParamsB*>(params);
}

void MacroSynthVoiceB::OnNoteOn(bool retrigger)
{
   mStrike = true;
}

void MacroSynthVoiceB::OnClear()
{
   mGateLevel = 0;
}

void MacroSynthVoiceB::RenderBlock(float* output, int blockSize)
{
   const MacroSynthVoiceParamsB& params = *mVoiceParams;

   mEnvelope->Update(std::clamp((int)(params.mAttack * 127), 0, 127), std::clamp((int)(params.mDecay * 127), 0, 127));
   uint32_t adValue = mEnvelope->Render();

   mOscillator->set_shape((braids::MacroOscillatorShape)std::clamp(params.mShape, 0, (int)braids::MACRO_OSC_SHAPE_LAST - 1));

   int32_t timbre = (int32_t)(params.mTimbre * 32767) + (int32_t)(adValue * params.mADToTimbre * .5f);
   int32_t color = (int32_t)(params.mColor * 32767) + (int32_t)(adValue * params.mADToColor * .5f);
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

   uint8_t syncBuffer[kBlockSizeB]{};
   int16_t renderBuffer[kBlockSizeB];
   assert(blockSize == kBlockSizeB);
   mOscillator->Render(syncBuffer, renderBuffer, kBlockSizeB);

   int32_t gain;
   if (params.mVCAMode == MacroSynthVoiceParamsB::kVCA_AD)
   {
      gain = (int32_t)(adValue * mVelocity);
      if (mEnvelope->segment() == braids::ENV_SEGMENT_DEAD)
         EndVoice();
   }
   else
   {
      float target = mGate ? mVelocity : 0;
      float timeMs = (mGate ? 1.0f : std::max(params.mGateRelease, 1.0f));
      float step = blockSize * 1000.0f / (kSampleRateB * timeMs);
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
   for (int i = 0; i < kBlockSizeB; ++i)
   {
      if ((i % decimationFactor) == 0)
         heldSample = renderBuffer[i] & bitMask;
      int16_t sample = heldSample * mGainLowpass >> 16;
      mGainLowpass += (gain - mGainLowpass) >> 4;
      int16_t warped = params.mWaveshaper->Transform(sample);
      output[i] = stmlib::Mix(sample, warped, signature) / 32768.0f;
   }
}

MacroSynth::MacroSynth()
: mPolyMgrP(this)
, mPolyMgrB(this)
, mNoteInputBuffer(this)
, mWriteBuffer(gBufferSize)
{
   mPolyMgrP.Init([](IDrawableModule* owner)
                  {
                     return std::unique_ptr<IMidiVoice>(new MacroSynthVoiceP(owner));
                  },
                  &mVoiceParamsP);
   mPolyMgrB.Init([](IDrawableModule* owner)
                  {
                     return std::unique_ptr<IMidiVoice>(new MacroSynthVoiceB(owner));
                  },
                  &mVoiceParamsB);
}

MacroSynth::~MacroSynth()
{
}

void MacroSynth::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   float headerHeight;
   UIBLOCK(3, 3, 140);
   DROPDOWN(mVariantSelector, "variant", (int*)&mVariant, 30);
   UIBLOCK_NEWCOLUMN();
   FLOATSLIDER(mVolumeSlider, "vol", &mVolume, 0, 2);
   ENDUIBLOCK(mWidth, headerHeight);

   //"p" variant layout
   UIBLOCK(3, headerHeight + 4, 140);
   DROPDOWN(mEngineSelector, "model", &mVoiceParamsP.mEngine, 100);
   FLOATSLIDER(mHarmonicsSlider, "harmonics", &mVoiceParamsP.mHarmonics, 0, 1);
   FLOATSLIDER(mTimbreSlider, "timbre", &mTimbre, 0, 1);
   mTimbrePositionP = mTimbreSlider->GetPosition(true);
   FLOATSLIDER(mMorphSlider, "morph", &mVoiceParamsP.mMorph, 0, 1);
   FLOATSLIDER(mAuxMixSlider, "aux mix", &mVoiceParamsP.mAuxMix, 0, 1);
   UIBLOCK_NEWCOLUMN();
   DROPDOWN(mEnvelopeModeSelector, "env", (int*)&mVoiceParamsP.mEnvelopeMode, 90);
   FLOATSLIDER(mDecaySlider, "decay", &mDecay, 0, 1);
   mDecayPositionP = mDecaySlider->GetPosition(true);
   FLOATSLIDER(mLPGColorSlider, "lpg color", &mVoiceParamsP.mLPGColor, 0, 1);
   FLOATSLIDER(mGateReleaseSlider, "release", &mGateRelease, 1, 2000);
   mGateReleasePositionP = mGateReleaseSlider->GetPosition(true);
   FLOATSLIDER(mFrequencyModSlider, "env>freq", &mVoiceParamsP.mFrequencyModAmount, -1, 1);
   FLOATSLIDER(mTimbreModSlider, "env>timbre", &mVoiceParamsP.mTimbreModAmount, -1, 1);
   FLOATSLIDER(mMorphModSlider, "env>morph", &mVoiceParamsP.mMorphModAmount, -1, 1);
   ENDUIBLOCK(mWidth, mHeightP);

   mFrequencyModSlider->AddDetent(0);
   mTimbreModSlider->AddDetent(0);
   mMorphModSlider->AddDetent(0);

   //"b" variant layout, which shares the timbre, decay, and release sliders
   UIBLOCK(3, headerHeight + 4, 140);
   DROPDOWN(mShapeSelector, "shape", &mVoiceParamsB.mShape, 110);
   mTimbrePositionB = ofVec2f(xPos + xOffset, yPos);
   UIBLOCK_SHIFTY(kRowHeight);
   FLOATSLIDER(mColorSlider, "color", &mVoiceParamsB.mColor, 0, 1);
   DROPDOWN(mBitDepthSelector, "bits", &mVoiceParamsB.mBitDepth, 50);
   UIBLOCK_SHIFTRIGHT();
   DROPDOWN(mSampleRateSelector, "rate", &mVoiceParamsB.mSampleRate, 40);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mSignatureSlider, "signature", &mVoiceParamsB.mSignature, 0, 1);
   FLOATSLIDER(mDriftSlider, "drift", &mVoiceParamsB.mDrift, 0, 1);
   UIBLOCK_NEWCOLUMN();
   DROPDOWN(mVCAModeSelector, "vca", (int*)&mVoiceParamsB.mVCAMode, 50);
   mGateReleasePositionB = ofVec2f(xPos + xOffset, yPos);
   UIBLOCK_SHIFTY(kRowHeight);
   FLOATSLIDER(mAttackSlider, "attack", &mVoiceParamsB.mAttack, 0, 1);
   mDecayPositionB = ofVec2f(xPos + xOffset, yPos);
   UIBLOCK_SHIFTY(kRowHeight);
   FLOATSLIDER(mADToTimbreSlider, "ad>timbre", &mVoiceParamsB.mADToTimbre, 0, 1);
   FLOATSLIDER(mADToColorSlider, "ad>color", &mVoiceParamsB.mADToColor, 0, 1);
   FLOATSLIDER(mADToPitchSlider, "ad>pitch", &mVoiceParamsB.mADToPitch, 0, 1);
   ENDUIBLOCK(mWidth, mHeightB);

   mControlsP = { mEngineSelector, mHarmonicsSlider, mMorphSlider, mAuxMixSlider, mEnvelopeModeSelector, mLPGColorSlider, mFrequencyModSlider, mTimbreModSlider, mMorphModSlider };
   mControlsB = { mShapeSelector, mColorSlider, mBitDepthSelector, mSampleRateSelector, mSignatureSlider, mDriftSlider, mVCAModeSelector, mAttackSlider, mADToTimbreSlider, mADToColorSlider, mADToPitchSlider };

   mVariantSelector->AddLabel("b", kVariant_B);
   mVariantSelector->AddLabel("p", kVariant_P);
   mVariantSelector->DrawLabel(true);

   for (int i = 8; i < kNumEngines; ++i)
      mEngineSelector->AddLabel(kEngineNames[i], i);
   //put the 8 new engines after the original engines
   for (int i = 0; i < 8; ++i)
      mEngineSelector->AddLabel(kEngineNames[i], i);
   mEnvelopeModeSelector->AddLabel("ping", MacroSynthVoiceParamsP::kEnvelope_Ping);
   mEnvelopeModeSelector->AddLabel("lowpass gate", MacroSynthVoiceParamsP::kEnvelope_LPG);
   mEnvelopeModeSelector->AddLabel("gate", MacroSynthVoiceParamsP::kEnvelope_Gate);

   for (int i = 0; i < braids::MACRO_OSC_SHAPE_LAST; ++i)
      mShapeSelector->AddLabel(kShapeNames[i], i);
   for (int i = 0; i < 7; ++i)
   {
      mBitDepthSelector->AddLabel(kBitDepthNames[i], i);
      mSampleRateSelector->AddLabel(kSampleRateNames[i], i);
   }
   mVCAModeSelector->AddLabel("gate", MacroSynthVoiceParamsB::kVCA_Gate);
   mVCAModeSelector->AddLabel("ad", MacroSynthVoiceParamsB::kVCA_AD);

   mGateReleaseSlider->SetMode(FloatSlider::kSquare);

   UpdateLayout();
}

void MacroSynth::UpdateLayout()
{
   bool isP = mVariant == kVariant_P;
   for (auto* control : mControlsP)
      control->SetShowing(isP);
   for (auto* control : mControlsB)
      control->SetShowing(!isP);

   const ofVec2f& timbrePosition = isP ? mTimbrePositionP : mTimbrePositionB;
   const ofVec2f& decayPosition = isP ? mDecayPositionP : mDecayPositionB;
   const ofVec2f& releasePosition = isP ? mGateReleasePositionP : mGateReleasePositionB;
   mTimbreSlider->SetPosition(timbrePosition.x, timbrePosition.y);
   mDecaySlider->SetPosition(decayPosition.x, decayPosition.y);
   mGateReleaseSlider->SetPosition(releasePosition.x, releasePosition.y);

   if (isP)
   {
      bool gateMode = mVoiceParamsP.mEnvelopeMode == MacroSynthVoiceParamsP::kEnvelope_Gate;
      mLPGColorSlider->SetShowing(!gateMode);
      mGateReleaseSlider->SetShowing(gateMode);
   }
   else
   {
      mGateReleaseSlider->SetShowing(mVoiceParamsB.mVCAMode == MacroSynthVoiceParamsB::kVCA_Gate);
   }

   mHeight = isP ? mHeightP : mHeightB;
}

void MacroSynth::Process(double time)
{
   PROFILER(MacroSynth);

   IAudioReceiver* target = GetTarget();

   if (!mEnabled || target == nullptr)
      return;

   if (mVariant != mProcessedVariant)
   {
      //silence the variant we're switching away from
      if (mVariant == kVariant_P)
         mPolyMgrB.KillAll();
      else
         mPolyMgrP.KillAll();
      mProcessedVariant = mVariant;
   }

   mNoteInputBuffer.Process(time);

   ComputeSliders(0);

   mVoiceParamsP.mTimbre = mVoiceParamsB.mTimbre = mTimbre;
   mVoiceParamsP.mDecay = mVoiceParamsB.mDecay = mDecay;
   mVoiceParamsP.mGateRelease = mVoiceParamsB.mGateRelease = mGateRelease;

   int bufferSize = target->GetBuffer()->BufferSize();
   assert(bufferSize == gBufferSize);

   mWriteBuffer.Clear();
   GetActivePolyMgr().Process(time, &mWriteBuffer, bufferSize);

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
   {
      GetActivePolyMgr().Start(note.time, note.pitch, note.velocity / 127.0f, note.voiceIdx, note.modulation);
   }
   else
   {
      mPolyMgrP.Stop(note.time, note.pitch, note.voiceIdx);
      mPolyMgrB.Stop(note.time, note.pitch, note.voiceIdx);
   }
}

void MacroSynth::DropdownUpdated(DropdownList* list, int oldVal, double time)
{
   if (list == mVariantSelector)
      UpdateLayout();
}

void MacroSynth::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   UpdateLayout();

   mVariantSelector->Draw();
   mVolumeSlider->Draw();
   mTimbreSlider->Draw();
   mDecaySlider->Draw();
   mGateReleaseSlider->Draw();
   for (auto* control : mControlsP)
      control->Draw();
   for (auto* control : mControlsB)
      control->Draw();
}

void MacroSynth::DrawModuleUnclipped()
{
   if (mDrawDebug)
      GetActivePolyMgr().DrawDebug(mWidth + 3, 0);
}

void MacroSynth::CheckboxUpdated(Checkbox* checkbox, double time)
{
   if (checkbox == mEnabledCheckbox)
   {
      mPolyMgrP.KillAll();
      mPolyMgrB.KillAll();
   }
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
   mPolyMgrP.SetVoiceLimit(voiceLimit);
   mPolyMgrB.SetVoiceLimit(voiceLimit);

   bool mono = mModuleSaveData.GetBool("mono");
   mWriteBuffer.SetNumActiveChannels(mono ? 1 : 2);
}
