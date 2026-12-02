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
}

Resonator::Resonator()
: IAudioProcessor(gBufferSize)
{
   mReverbBuffer.resize(kReverbBufferSize);
   mPart = std::make_unique<rings::Part>();
   memset((void*)mPart.get(), 0, sizeof(rings::Part));
   mPart->Init(mReverbBuffer.data());
   mStringSynth = std::make_unique<rings::StringSynthPart>();
   memset((void*)mStringSynth.get(), 0, sizeof(rings::StringSynthPart));
   mStringSynth->Init(mReverbBuffer.data());
   mStrummer = std::make_unique<rings::Strummer>();
   mStrummer->Init(0.01f, rings::kSampleRate / kBlockSize);
   mBlockProcessor.Init(2, 2, rings::kSampleRate, kBlockSize);
   mEventScratch.reserve(256);
}

Resonator::~Resonator()
{
}

void Resonator::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 120);
   DROPDOWN(mModelSelector, "model", &mModel, 120);
   DROPDOWN(mStringSynthFxSelector, "fx", &mStringSynthFx, 70);
   DROPDOWN(mPolyphonySelector, "poly", &mPolyphony, 30);
   UIBLOCK_SHIFTRIGHT();
   DROPDOWN(mExciterModeSelector, "exciter", (int*)&mExciterMode, 80);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mStructureSlider, "structure", &mStructure, 0, 1);
   FLOATSLIDER(mBrightnessSlider, "brightness", &mBrightness, 0, 1);
   FLOATSLIDER(mDampingSlider, "damping", &mDamping, 0, 1);
   FLOATSLIDER(mPositionSlider, "position", &mPosition, 0, 1);
   FLOATSLIDER(mVelocityToBrightnessSlider, "vel>bright", &mVelocityToBrightness, 0, 1);
   FLOATSLIDER(mVolumeSlider, "vol", &mVolume, 0, 2);
   DROPDOWN(mOutputModeSelector, "output", (int*)&mOutputMode, 70);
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

   mPolyphonySelector->AddLabel("1", 1);
   mPolyphonySelector->AddLabel("2", 2);
   mPolyphonySelector->AddLabel("4", 4);

   mExciterModeSelector->AddLabel("internal", kExciter_Internal);
   mExciterModeSelector->AddLabel("audio", kExciter_Audio);
   mExciterModeSelector->AddLabel("audio onsets", kExciter_AudioOnsets);

   mOutputModeSelector->AddLabel("summed", kOutput_Summed);
   mOutputModeSelector->AddLabel("odd/even", kOutput_OddEven);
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
      GetBuffer()->Reset();
      return;
   }

   ComputeSliders(0);

   const float* inputs[2] = { GetBuffer()->GetChannel(0), GetBuffer()->GetChannel(inputRight) };
   float* outputs[2] = { gWorkBuffer, gWorkBuffer + bufferSize };

   mEvents.Collect(time, bufferSize, mEventScratch);
   size_t eventIdx = 0;
   int pos = 0;
   while (pos < bufferSize)
   {
      while (eventIdx < mEventScratch.size() && mEventScratch[eventIdx].mSampleOffset <= pos)
      {
         const EurorackEvent& event = mEventScratch[eventIdx];
         if (event.mType == 0) //note
         {
            mPitch = event.mPitch;
            mModulation = event.mModulation;
         }
         mStrumPending = true;
         mStrumStrength = event.mValue;
         ++eventIdx;
      }

      int segmentEnd = eventIdx < mEventScratch.size() ? mEventScratch[eventIdx].mSampleOffset : bufferSize;
      mPitchBend = mModulation.pitchBend ? mModulation.pitchBend->GetValue(pos) : 0;
      mModWheel = GetModWheelAmount(mModulation, pos);
      mPressure = GetPressureAmount(mModulation, pos);
      const float* segmentIn[2] = { inputs[0] + pos, inputs[1] + pos };
      float* segmentOut[2] = { outputs[0] + pos, outputs[1] + pos };
      mBlockProcessor.Process(segmentIn, segmentOut, segmentEnd - pos, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                              {
                                 ProcessBlock(blockIn, blockOut, blockSize);
                              });
      pos = segmentEnd;
   }

   //the hardware's "even" output is normalled into its "odd" output, so with a single cable you hear both
   if (mOutputMode == kOutput_Summed)
   {
      Add(outputs[0], outputs[1], bufferSize);
      BufferCopy(outputs[1], outputs[0], bufferSize);
   }

   for (int ch = 0; ch < 2; ++ch)
   {
      Mult(outputs[ch], mVolume, bufferSize);
      Add(out->GetChannel(ch), outputs[ch], bufferSize);
      GetVizBuffer()->WriteChunk(outputs[ch], bufferSize, ch);
   }

   GetBuffer()->Reset();
}

void Resonator::ProcessBlock(const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize == kBlockSize);

   rings::Patch patch;
   patch.structure = std::min(mStructure, .9995f);
   //modwheel adds to position, pressure adds to brightness
   patch.brightness = std::clamp(mBrightness + mPressure, 0.0f, 1.0f);
   patch.damping = mDamping;
   patch.position = std::clamp(mPosition + mModWheel, 0.0f, 1.0f);

   //the tonic sets the key of the quantized sympathetic strings. use the global scale root for that.
   float tonic = 36 + TheScale->ScaleRoot();

   rings::PerformanceState state;
   state.tonic = tonic;
   state.note = mPitch - tonic;
   state.fm = mPitchBend;
   state.chord = std::clamp((int)(mStructure * (rings::kNumChords - 1) + .5f), 0, rings::kNumChords - 1);
   state.internal_exciter = mExciterMode == kExciter_Internal;
   state.internal_strum = mExciterMode == kExciter_AudioOnsets;
   state.internal_note = mExciterMode == kExciter_AudioOnsets;
   state.strum = mStrumPending;
   //strums detected from the audio input carry no velocity
   state.strength = mExciterMode == kExciter_AudioOnsets ? 1.0f : mStrumStrength;
   state.strength_to_brightness = mVelocityToBrightness;
   mStrumPending = false;

   float in[kBlockSize];
   for (int i = 0; i < kBlockSize; ++i)
   {
      float sample = state.internal_exciter ? 0 : (input[0][i] + input[1][i]) * .5f;
      float error = sample * sample - mInputLevel;
      mInputLevel += error * (error > 0.0f ? 0.1f : 0.0001f);
      float gain = mInputLevel <= kNoiseGateThreshold ? (1.0f / kNoiseGateThreshold) * mInputLevel : 1.0f;
      in[i] = gain * sample;
   }

   if (mModel == kModelStringSynth)
   {
      mStrummer->Process(nullptr, kBlockSize, &state);
      if (mStringSynthPolyphony != mPolyphony)
      {
         mStringSynth->set_polyphony(mPolyphony);
         mStringSynthPolyphony = mPolyphony;
      }
      mStringSynth->set_fx((rings::FxType)std::clamp(mStringSynthFx, 0, (int)rings::FX_LAST - 1));
      mStringSynth->Process(state, patch, in, output[0], output[1], kBlockSize);
   }
   else
   {
      mStrummer->Process(in, kBlockSize, &state);
      if (mPart->polyphony() != mPolyphony) //setting the polyphony resets the resonators
         mPart->set_polyphony(mPolyphony);
      mPart->set_model((rings::ResonatorModel)std::clamp(mModel, 0, (int)rings::RESONATOR_MODEL_LAST - 1));
      mPart->Process(state, patch, in, output[0], output[1], kBlockSize);
   }

   if (state.strum)
      mLastStrumTime = gTime;
}

void Resonator::PlayNote(NoteMessage note)
{
   if (!mEnabled)
      return;

   if (note.velocity > 0)
      mEvents.Add(note.time, note.velocity / 127.0f, 0, note.pitch, note.modulation);
}

void Resonator::OnPulse(double time, float velocity, int flags)
{
   if (!mEnabled)
      return;

   mEvents.Add(time, velocity, 1);
}

void Resonator::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mStringSynthFxSelector->SetShowing(mModel == kModelStringSynth);

   mModelSelector->Draw();
   mStringSynthFxSelector->Draw();
   mPolyphonySelector->Draw();
   mExciterModeSelector->Draw();
   mStructureSlider->Draw();
   mBrightnessSlider->Draw();
   mVelocityToBrightnessSlider->Draw();
   mDampingSlider->Draw();
   mPositionSlider->Draw();
   mVolumeSlider->Draw();
   mOutputModeSelector->Draw();

   float strumFade = 1 - std::clamp((float)(gTime - mLastStrumTime) / 150.0f, 0.0f, 1.0f);
   if (strumFade > 0)
   {
      ofPushStyle();
      ofFill();
      ofSetColor(255, 255, 255, 255 * strumFade);
      ofRect(mWidth - 12, mHeight - 12, 8, 8);
      ofPopStyle();
   }
}
