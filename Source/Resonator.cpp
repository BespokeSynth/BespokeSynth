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

    Resonator.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "Resonator.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "Profiler.h"
#include "Scale.h"
#include "UIControlMacros.h"

#include "rings/dsp/part.h"
#include "rings/dsp/string_synth_part.h"
#include "rings/dsp/strummer.h"

#include <algorithm>

namespace
{
   const int kBlockSize = 24;
   const int kReverbBufferSize = 32768;
   const float kNoiseGateThreshold = 0.00003f;
   const int kModelStringSynth = rings::RESONATOR_MODEL_LAST;

   enum EventType
   {
      kEvent_NoteOn,
      kEvent_NoteOff,
      kEvent_Pulse
   };
}

ResonatorEngine::ResonatorEngine()
{
   mReverbBuffer.resize(kReverbBufferSize);
   mPart = MakeEurorackObject<rings::Part>();
   mStringSynth = MakeEurorackObject<rings::StringSynthPart>();
   mStrummer = MakeEurorackObject<rings::Strummer>();
   Reset();
}

ResonatorEngine::~ResonatorEngine()
{
}

void ResonatorEngine::Reset()
{
   mPart->Init(mReverbBuffer.data());
   mStringSynth->Init(mReverbBuffer.data());
   mStrummer->Init(0.01f, rings::kSampleRate / kBlockSize);
   mPolyphony = -1;
   mStringSynthPolyphony = -1;
   mStrumPending = false;
   mReleased = false;
   for (int i = 0; i < kMaxVoices; ++i)
   {
      mVoicePitch[i] = mPitch;
      mVoiceReleased[i] = false;
   }
   mInputLevel = 0;
   mInputGateLevel = 0;
}

void ResonatorEngine::NoteOn(float pitch, float strength)
{
   mPitch = pitch;
   Strum(strength);
}

void ResonatorEngine::NoteOff(float pitch)
{
   for (int i = 0; i < kMaxVoices; ++i)
   {
      if (mVoicePitch[i] == pitch)
         mVoiceReleased[i] = true;
   }
   if (mPitch == pitch)
      mReleased = true;
}

void ResonatorEngine::ReleaseAll()
{
   for (int i = 0; i < kMaxVoices; ++i)
      mVoiceReleased[i] = true;
   mReleased = true;
}

void ResonatorEngine::Strum(float strength)
{
   mStrumPending = true;
   mStrumStrength = strength;
   mReleased = false;
}

void ResonatorEngine::SetModulation(float pitchBend, float modWheel, float pressure)
{
   mPitchBend = pitchBend;
   mModWheel = modWheel;
   mPressure = pressure;
}

void ResonatorEngine::ProcessBlock(ResonatorParams& params, int polyphony, const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize == kBlockSize);

   rings::Patch patch;
   patch.structure = std::min(params.mStructure, .9995f);
   //modwheel adds to position, pressure adds to brightness
   patch.brightness = std::clamp(params.mBrightness + mPressure, 0.0f, 1.0f);
   patch.damping = params.mRing;
   patch.release_damping = params.mReleaseDamping;
   patch.position = std::clamp(params.mPosition + mModWheel, 0.0f, 1.0f);

   //the tonic sets the key of the quantized sympathetic strings. use the global scale root for that.
   float tonic = 36 + TheScale->ScaleRoot();

   rings::PerformanceState state;
   state.tonic = tonic;
   state.note = mPitch - tonic;
   state.fm = mPitchBend;
   state.chord = std::clamp((int)(params.mStructure * (rings::kNumChords - 1) + .5f), 0, rings::kNumChords - 1);
   state.internal_exciter = params.mExciterMode == ResonatorParams::kExciter_Internal;
   state.internal_strum = params.mExciterMode == ResonatorParams::kExciter_AudioOnsets;
   state.internal_note = params.mExciterMode == ResonatorParams::kExciter_AudioOnsets;
   state.strum = mStrumPending;
   //strums detected from the audio input carry no velocity
   state.strength = params.mExciterMode == ResonatorParams::kExciter_AudioOnsets ? 1.0f : mStrumStrength;
   state.strength_to_brightness = params.mVelocityToBrightness;
   mStrumPending = false;

   const float kInputGateTimeMs = 5;
   const float inputGateStep = 1000 / (kInputGateTimeMs * rings::kSampleRate);
   float in[kBlockSize];
   for (int i = 0; i < kBlockSize; ++i)
   {
      float sample = state.internal_exciter ? 0 : (input[0][i] + input[1][i]) * .5f;
      float error = sample * sample - mInputLevel;
      mInputLevel += error * (error > 0.0f ? 0.1f : 0.0001f);
      float gain = mInputLevel <= kNoiseGateThreshold ? (1.0f / kNoiseGateThreshold) * mInputLevel : 1.0f;
      mInputGateLevel = mInputGateOpen ? std::min(mInputGateLevel + inputGateStep, 1.0f) : std::max(mInputGateLevel - inputGateStep, 0.0f);
      in[i] = gain * sample * mInputGateLevel;
   }

   //the strike has to happen before we know which voice it goes to, so track which note each voice is playing afterward
   auto processPart = [&](auto& part)
   {
      for (int i = 0; i < kMaxVoices; ++i)
         part.set_released(i, mVoiceReleased[i]);
      part.Process(state, patch, in, output[0], output[1], kBlockSize);
      if (state.strum && state.internal_strum)
         mReleased = false;
      mVoicePitch[part.active_voice()] = mPitch;
      mVoiceReleased[part.active_voice()] = mReleased;
   };

   if (params.mModel == kModelStringSynth)
   {
      mStrummer->Process(nullptr, kBlockSize, &state);
      if (mStringSynthPolyphony != polyphony)
      {
         mStringSynth->set_polyphony(polyphony);
         mStringSynthPolyphony = polyphony;
      }
      mStringSynth->set_fx((rings::FxType)std::clamp(params.mStringSynthFx, 0, (int)rings::FX_LAST - 1));
      processPart(*mStringSynth);
   }
   else
   {
      mStrummer->Process(in, kBlockSize, &state);
      if (mPolyphony != polyphony) //setting the polyphony resets the resonators
      {
         mPart->set_polyphony(polyphony);
         mPolyphony = polyphony;
      }
      mPart->set_model((rings::ResonatorModel)std::clamp(params.mModel, 0, (int)rings::RESONATOR_MODEL_LAST - 1));
      processPart(*mPart);
   }

   //the hardware's "even" output is normalled into its "odd" output, so with a single cable you hear both
   if (params.mOutputMode == ResonatorParams::kOutput_Summed)
   {
      Add(output[0], output[1], kBlockSize);
      BufferCopy(output[1], output[0], kBlockSize);
   }

   if (state.strum)
      params.mLastStrumTime = gTime;
}

ResonatorVoice::ResonatorVoice(IDrawableModule* owner)
{
   InitBlockProcessor(rings::kSampleRate, kBlockSize, 2, 2);
}

void ResonatorVoice::SetVoiceParams(IVoiceParams* params)
{
   mVoiceParams = dynamic_cast<ResonatorParams*>(params);
}

bool ResonatorVoice::Process(double time, ChannelBuffer* out, int oversampling)
{
   if (IsDone(time))
      return false;

   if (mNeedsReset) //a new note is starting, so clear what is left of the previous one
   {
      mEngine.Reset();
      mBlockProcessor.Reset();
      mNeedsReset = false;
   }

   return EurorackNoteVoice::Process(time, out, oversampling);
}

void ResonatorVoice::RenderMultichannelBlock(const float* const* input, float* const* output, int blockSize)
{
   mEngine.SetPitch(mPitch - mPitchBend);
   mEngine.SetModulation(mPitchBend, mModWheel, mPressure);
   mEngine.SetInputGate(mGate); //only held notes are excited by the input, so that released notes can fall silent
   mEngine.ProcessBlock(*mVoiceParams, 1, input, output, blockSize);
}

const float* ResonatorVoice::GetInput(int channel, int& numFrames)
{
   numFrames = mVoiceParams->mInputFrames;
   return mVoiceParams->mInput[channel];
}

void ResonatorVoice::OnNoteOn(bool retrigger)
{
   mEngine.Strum(mVelocity);
}

void ResonatorVoice::OnNoteOff()
{
   mEngine.ReleaseAll();
}

void ResonatorVoice::OnClear()
{
   mGate = false;
   mNeedsReset = true;
}

Resonator::Resonator()
: IAudioProcessor(gBufferSize)
, mPolyMgr(this)
, mNoteInputBuffer(this)
, mWriteBuffer(gBufferSize)
{
   mBlockProcessor.Init(2, 2, rings::kSampleRate, kBlockSize);
   mEventScratch.reserve(256);
   mWriteBuffer.SetNumActiveChannels(2);
   mPolyMgr.Init([](IDrawableModule* owner)
                 {
                    return std::unique_ptr<IMidiVoice>(new ResonatorVoice(owner));
                 },
                 &mParams);
}

Resonator::~Resonator()
{
}

void Resonator::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 120);
   DROPDOWN(mModelSelector, "model", &mParams.mModel, 120);
   DROPDOWN(mStringSynthFxSelector, "fx", &mParams.mStringSynthFx, 70);
   DROPDOWN(mVoiceModeSelector, "voices", (int*)&mParams.mVoiceMode, 36);
   UIBLOCK_SHIFTRIGHT();
   DROPDOWN(mExciterModeSelector, "exciter", (int*)&mParams.mExciterMode, 80);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mStructureSlider, "structure", &mParams.mStructure, 0, 1);
   FLOATSLIDER(mBrightnessSlider, "brightness", &mParams.mBrightness, 0, 1);
   FLOATSLIDER(mRingSlider, "ring", &mParams.mRing, 0, 1);
   FLOATSLIDER(mReleaseDampingSlider, "release damp", &mParams.mReleaseDamping, 0, 1);
   FLOATSLIDER(mPositionSlider, "position", &mParams.mPosition, 0, 1);
   FLOATSLIDER(mVelocityToBrightnessSlider, "vel>bright", &mParams.mVelocityToBrightness, 0, 1);
   FLOATSLIDER(mVolumeSlider, "vol", &mVolume, 0, 2);
   DROPDOWN(mOutputModeSelector, "output", (int*)&mParams.mOutputMode, 70);
   ENDUIBLOCK(mWidth, mHeight);

   mModelSelector->AddLabel("modal", rings::RESONATOR_MODEL_MODAL);
   mModelSelector->AddLabel("sympathetic", rings::RESONATOR_MODEL_SYMPATHETIC_STRING);
   mModelSelector->AddLabel("string", rings::RESONATOR_MODEL_STRING);
   mModelSelector->AddLabel("fm voice", rings::RESONATOR_MODEL_FM_VOICE);
   mModelSelector->AddLabel("sympathetic quantized", rings::RESONATOR_MODEL_SYMPATHETIC_STRING_QUANTIZED);
   mModelSelector->AddLabel("string and reverb", rings::RESONATOR_MODEL_STRING_AND_REVERB);
   mModelSelector->AddLabel("string synth", kModelStringSynth);

   mStringSynthFxSelector->AddLabel("formant", rings::FX_FORMANT);
   mStringSynthFxSelector->AddLabel("chorus", rings::FX_CHORUS);
   mStringSynthFxSelector->AddLabel("reverb", rings::FX_REVERB);
   mStringSynthFxSelector->AddLabel("formant 2", rings::FX_FORMANT_2);
   mStringSynthFxSelector->AddLabel("ensemble", rings::FX_ENSEMBLE);
   mStringSynthFxSelector->AddLabel("reverb 2", rings::FX_REVERB_2);

   mVoiceModeSelector->AddLabel("1", ResonatorParams::kVoices_1);
   mVoiceModeSelector->AddLabel("2", ResonatorParams::kVoices_2);
   mVoiceModeSelector->AddLabel("4", ResonatorParams::kVoices_4);
   mVoiceModeSelector->AddLabel("poly", ResonatorParams::kVoices_Poly);

   mExciterModeSelector->AddLabel("internal", ResonatorParams::kExciter_Internal);
   mExciterModeSelector->AddLabel("audio", ResonatorParams::kExciter_Audio);
   mExciterModeSelector->AddLabel("audio onsets", ResonatorParams::kExciter_AudioOnsets);

   mOutputModeSelector->AddLabel("summed", ResonatorParams::kOutput_Summed);
   mOutputModeSelector->AddLabel("odd/even", ResonatorParams::kOutput_OddEven);
}

void Resonator::Process(double time)
{
   PROFILER(Resonator);

   IAudioReceiver* target = GetTarget();

   if (target == nullptr)
      return;

   SyncBuffers(2);
   int bufferSize = GetBuffer()->BufferSize();
   ChannelBuffer* out = target->GetBuffer();
   int inputRight = GetBuffer()->NumActiveChannels() > 1 ? 1 : 0;

   if (!mEnabled)
   {
      if (!mSilenced) //we don't receive note offs while disabled, so don't leave any notes held
         SilenceVoices();
      GetBuffer()->Reset();
      return;
   }
   mSilenced = false;

   if (IsPoly() != mWasPoly)
   {
      SilenceVoices();
      mSilenced = false;
      mWasPoly = IsPoly();
   }

   mNoteInputBuffer.Process(time);

   ComputeSliders(0);

   const float* inputs[2] = { GetBuffer()->GetChannel(0), GetBuffer()->GetChannel(inputRight) };
   float* outputs[2] = { mWriteBuffer.GetChannel(0), mWriteBuffer.GetChannel(1) };

   mEvents.Collect(time, bufferSize, mEventScratch);
   if (mWasPoly)
      ProcessPoly(time, inputs, bufferSize);
   else
      ProcessShared(time, inputs, outputs, bufferSize);

   for (int ch = 0; ch < 2; ++ch)
   {
      Mult(outputs[ch], mVolume, bufferSize);
      Add(out->GetChannel(ch), outputs[ch], bufferSize);
      GetVizBuffer()->WriteChunk(outputs[ch], bufferSize, ch);
   }

   GetBuffer()->Reset();
}

void Resonator::ProcessShared(double time, const float* const* input, float* const* output, int bufferSize)
{
   size_t eventIdx = 0;
   int pos = 0;
   while (pos < bufferSize)
   {
      while (eventIdx < mEventScratch.size() && mEventScratch[eventIdx].mSampleOffset <= pos)
      {
         const EurorackEvent& event = mEventScratch[eventIdx];
         switch (event.mType)
         {
            case kEvent_NoteOn:
               mModulation = event.mModulation;
               mEngine.NoteOn(event.mPitch, event.mValue);
               break;
            case kEvent_NoteOff:
               mEngine.NoteOff(event.mPitch);
               break;
            case kEvent_Pulse:
               mEngine.Strum(event.mValue);
               break;
         }
         ++eventIdx;
      }

      int segmentEnd = eventIdx < mEventScratch.size() ? mEventScratch[eventIdx].mSampleOffset : bufferSize;
      mEngine.SetModulation(mModulation.pitchBend ? mModulation.pitchBend->GetValue(pos) : 0, GetModWheelAmount(mModulation, pos), GetPressureAmount(mModulation, pos));
      const float* segmentIn[2] = { input[0] + pos, input[1] + pos };
      float* segmentOut[2] = { output[0] + pos, output[1] + pos };
      mBlockProcessor.Process(segmentIn, segmentOut, segmentEnd - pos, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                              {
                                 mEngine.ProcessBlock(mParams, mParams.mVoiceMode, blockIn, blockOut, blockSize);
                              });
      pos = segmentEnd;
   }
}

void Resonator::ProcessPoly(double time, const float* const* input, int bufferSize)
{
   mParams.mInput[0] = input[0];
   mParams.mInput[1] = input[1];
   mParams.mInputFrames = bufferSize;

   //pulses strike all of the held notes
   for (const EurorackEvent& event : mEventScratch)
   {
      if (event.mType != kEvent_Pulse)
         continue;
      for (int i = 0; i < kNumVoices; ++i)
      {
         const VoiceInfo& voice = mPolyMgr.GetVoiceInfo(i);
         if (voice.mNoteOn && voice.mTime < time) //notes that start during this buffer already get struck
            voice.mVoice->Start(time + event.mSampleOffset * gInvSampleRateMs, event.mValue);
      }
   }

   mWriteBuffer.Clear();
   mPolyMgr.Process(time, &mWriteBuffer, bufferSize);
}

void Resonator::SilenceVoices()
{
   mEngine.Reset();
   mBlockProcessor.Reset();
   mPolyMgr.KillAll();
   mSilenced = true;
}

void Resonator::PlayNote(NoteMessage note)
{
   if (!mEnabled)
      return;

   if (!IsPoly())
   {
      if (note.velocity > 0)
         mEvents.Add(note.time, note.velocity / 127.0f, kEvent_NoteOn, note.pitch, note.modulation);
      else
         mEvents.Add(note.time, 0, kEvent_NoteOff, note.pitch);
      return;
   }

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

void Resonator::OnPulse(double time, float velocity, int flags)
{
   if (!mEnabled)
      return;

   mEvents.Add(time, velocity, kEvent_Pulse);
}

void Resonator::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mStringSynthFxSelector->SetShowing(mParams.mModel == kModelStringSynth);

   mModelSelector->Draw();
   mStringSynthFxSelector->Draw();
   mVoiceModeSelector->Draw();
   mExciterModeSelector->Draw();
   mStructureSlider->Draw();
   mBrightnessSlider->Draw();
   mVelocityToBrightnessSlider->Draw();
   mRingSlider->Draw();
   mReleaseDampingSlider->Draw();
   mPositionSlider->Draw();
   mVolumeSlider->Draw();
   mOutputModeSelector->Draw();

   float strumFade = 1 - std::clamp((float)(gTime - mParams.mLastStrumTime) / 150.0f, 0.0f, 1.0f);
   if (strumFade > 0)
   {
      ofPushStyle();
      ofFill();
      ofSetColor(255, 255, 255, 255 * strumFade);
      ofRect(mWidth - 12, mHeight - 12, 8, 8);
      ofPopStyle();
   }
}

void Resonator::DrawModuleUnclipped()
{
   if (mDrawDebug && IsPoly())
      mPolyMgr.DrawDebug(mWidth + 3, 0);
}

void Resonator::LoadLayout(const ofxJSONElement& moduleInfo)
{
   mModuleSaveData.LoadInt("voicelimit", moduleInfo, 8, -1, kNumVoices);

   SetUpFromSaveData();
}

void Resonator::SetUpFromSaveData()
{
   int voiceLimit = mModuleSaveData.GetInt("voicelimit");
   if (voiceLimit <= 0)
      voiceLimit = kNumVoices;
   mPolyMgr.SetVoiceLimit(voiceLimit);
}
