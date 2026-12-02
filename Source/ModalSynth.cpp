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

    ModalSynth.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "ModalSynth.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include "elements/dsp/part.h"

#include <algorithm>

namespace
{
   const int kBlockSize = 16;
   const int kReverbBufferSize = 32768;
   const float kNoiseGateThreshold = 0.0001f;
   const int kModelOminous = 3;

   float NoiseGate(float sample, float& level)
   {
      float error = sample * sample - level;
      level += error * (error > 0.0f ? 0.1f : 0.0001f);
      float gain = level <= kNoiseGateThreshold ? (1.0f / kNoiseGateThreshold) * level : 1.0f;
      return gain * sample;
   }
}

ModalSynth::ModalSynth()
: IAudioProcessor(gBufferSize)
{
   mReverbBuffer.resize(kReverbBufferSize);
   mPart = std::make_unique<elements::Part>();
   memset((void*)mPart.get(), 0, sizeof(elements::Part));
   mPart->Init(mReverbBuffer.data());
   uint32_t seed[3] = { (uint32_t)gRandom(), (uint32_t)gRandom(), (uint32_t)gRandom() };
   mPart->Seed(seed, 3);
   mBlockProcessor.Init(2, 2, elements::kSampleRate, kBlockSize);
   mEventScratch.reserve(256);
}

ModalSynth::~ModalSynth()
{
}

void ModalSynth::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   float width, height;

   UIBLOCK(3, 3, 120);
   DROPDOWN(mModelSelector, "model", &mModel, 70);
   UIBLOCK_SHIFTRIGHT();
   FLOATSLIDER(mContourSlider, "contour", &mContour, 0, 1);
   UIBLOCK_SHIFTRIGHT();
   CHECKBOX(mLegatoCheckbox, "legato", &mLegato);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mBowLevelSlider, "bow", &mBowLevel, 0, 1);
   UIBLOCK_SHIFTRIGHT();
   FLOATSLIDER(mBlowLevelSlider, "blow", &mBlowLevel, 0, 1);
   UIBLOCK_SHIFTRIGHT();
   FLOATSLIDER(mStrikeLevelSlider, "strike", &mStrikeLevel, 0, 1);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mBowTimbreSlider, "bow timbre", &mBowTimbre, 0, 1);
   UIBLOCK_SHIFTRIGHT();
   FLOATSLIDER(mBlowTimbreSlider, "blow timbre", &mBlowTimbre, 0, 1);
   UIBLOCK_SHIFTRIGHT();
   FLOATSLIDER(mStrikeTimbreSlider, "strike timbre", &mStrikeTimbre, 0, 1);
   ENDUIBLOCK(width, height);
   mWidth = MAX(width, mWidth);
   mHeight = MAX(height, mHeight);

   UIBLOCK(126, mHeight, 120);
   FLOATSLIDER(mFlowSlider, "flow", &mFlow, 0, 1);
   UIBLOCK_SHIFTRIGHT();
   FLOATSLIDER(mMalletSlider, "mallet", &mMallet, 0, 1);
   ENDUIBLOCK(width, height);
   mWidth = MAX(width, mWidth);
   mHeight = MAX(height, mHeight);

   UIBLOCK(3, mHeight + 5, 120);
   FLOATSLIDER(mGeometrySlider, "geometry", &mGeometry, 0, 1);
   FLOATSLIDER(mBrightnessSlider, "brightness", &mBrightness, 0, 1);
   FLOATSLIDER(mDampingSlider, "damping", &mDamping, 0, 1);
   UIBLOCK_NEWCOLUMN();
   FLOATSLIDER(mPositionSlider, "position", &mPosition, 0, 1);
   FLOATSLIDER(mSpaceSlider, "space", &mSpace, 0, 2);
   FLOATSLIDER(mVolumeSlider, "vol", &mVolume, 0, 2);
   UIBLOCK_NEWCOLUMN();
   DROPDOWN(mInputRoutingSelector, "input", (int*)&mInputRouting, 50);
   mInputRoutingSelector->DrawLabel(true);
   DROPDOWN(mModWheelTargetSelector, "modwheel", (int*)&mModWheelTarget, 85);
   mModWheelTargetSelector->DrawLabel(true);
   DROPDOWN(mPressureTargetSelector, "pressure", (int*)&mPressureTarget, 85);
   mPressureTargetSelector->DrawLabel(true);
   ENDUIBLOCK(width, height);
   mWidth = MAX(width, mWidth);
   mHeight = MAX(height, mHeight);
   //the labeled dropdowns are wider than the block's column width
   for (auto* selector : { mModWheelTargetSelector, mPressureTargetSelector })
      mWidth = MAX(mWidth, selector->GetRect(K(local)).getMaxX() + 3);

   mWidth += 5;

   mModelSelector->AddLabel("modal", elements::RESONATOR_MODEL_MODAL);
   mModelSelector->AddLabel("string", elements::RESONATOR_MODEL_STRING);
   mModelSelector->AddLabel("strings", elements::RESONATOR_MODEL_STRINGS);
   mModelSelector->AddLabel("ominous", kModelOminous);

   mInputRoutingSelector->AddLabel("strike", kInput_Strike);
   mInputRoutingSelector->AddLabel("blow", kInput_Blow);
   mInputRoutingSelector->AddLabel("both", kInput_Both);

   for (auto* selector : { mModWheelTargetSelector, mPressureTargetSelector })
   {
      selector->AddLabel("none", kModTarget_None);
      selector->AddLabel("geometry", kModTarget_Geometry);
      selector->AddLabel("brightness", kModTarget_Brightness);
      selector->AddLabel("position", kModTarget_Position);
      selector->AddLabel("bow timbre", kModTarget_BowTimbre);
      selector->AddLabel("blow timbre", kModTarget_BlowTimbre);
      selector->AddLabel("flow", kModTarget_Flow);
   }
}

void ModalSynth::Process(double time)
{
   PROFILER(ModalSynth);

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

   mNoteEvents.Collect(time, bufferSize, mEventScratch);
   size_t eventIdx = 0;
   int pos = 0;
   while (pos < bufferSize)
   {
      while (eventIdx < mEventScratch.size() && mEventScratch[eventIdx].mSampleOffset <= pos)
      {
         const EurorackEvent& event = mEventScratch[eventIdx];
         if (event.mValue > 0)
         {
            if (!mLegato || !mNoteStack.HasNotes())
               mRetrigger = true;
            mNoteStack.NoteOn(event.mPitch, event.mValue, event.mModulation);
         }
         else
         {
            mNoteStack.NoteOff(event.mPitch);
         }
         ++eventIdx;
      }

      int segmentEnd = eventIdx < mEventScratch.size() ? mEventScratch[eventIdx].mSampleOffset : bufferSize;
      mPitchBend = mNoteStack.GetPitchBend(pos);
      mModWheel = mNoteStack.GetModWheel(pos);
      mPressure = mNoteStack.GetPressure(pos);
      const float* segmentIn[2] = { inputs[0] + pos, inputs[1] + pos };
      float* segmentOut[2] = { outputs[0] + pos, outputs[1] + pos };
      mBlockProcessor.Process(segmentIn, segmentOut, segmentEnd - pos, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                              {
                                 ProcessBlock(blockIn, blockOut, blockSize);
                              });
      pos = segmentEnd;
   }

   for (int ch = 0; ch < 2; ++ch)
   {
      Mult(outputs[ch], mVolume, bufferSize);
      Add(out->GetChannel(ch), outputs[ch], bufferSize);
      GetVizBuffer()->WriteChunk(outputs[ch], bufferSize, ch);
   }

   GetBuffer()->Reset();
}

void ModalSynth::ProcessBlock(const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize == kBlockSize);

   float modOffsets[kNumModTargets]{};
   modOffsets[mModWheelTarget] += mModWheel;
   modOffsets[mPressureTarget] += mPressure;
   auto modulated = [&modOffsets](float value, ModTarget target)
   {
      return std::clamp(value + modOffsets[target], 0.0f, .9995f);
   };

   elements::Patch* patch = mPart->mutable_patch();
   patch->exciter_envelope_shape = mContour;
   patch->exciter_bow_level = mBowLevel;
   patch->exciter_blow_level = mBlowLevel;
   patch->exciter_strike_level = mStrikeLevel;
   patch->exciter_blow_meta = modulated(mFlow, kModTarget_Flow);
   patch->exciter_strike_meta = std::min(mMallet, .9995f);
   patch->exciter_bow_timbre = modulated(mBowTimbre, kModTarget_BowTimbre);
   patch->exciter_blow_timbre = modulated(mBlowTimbre, kModTarget_BlowTimbre);
   patch->exciter_strike_timbre = std::min(mStrikeTimbre, .995f);
   patch->resonator_geometry = modulated(mGeometry, kModTarget_Geometry);
   patch->resonator_brightness = modulated(mBrightness, kModTarget_Brightness);
   patch->resonator_damping = std::min(mDamping, .9995f);
   patch->resonator_position = modulated(mPosition, kModTarget_Position);
   patch->space = mSpace;

   mPart->set_easter_egg(mModel == kModelOminous);
   if (mModel != kModelOminous)
      mPart->set_resonator_model((elements::ResonatorModel)std::clamp(mModel, 0, (int)elements::RESONATOR_MODEL_STRINGS));

   elements::PerformanceState state;
   state.gate = mNoteStack.HasNotes() && !mRetrigger;
   state.note = mNoteStack.GetPitch() + mPitchBend;
   state.modulation = 0;
   state.strength = mNoteStack.GetVelocity();
   mRetrigger = false;

   float strikeIn[kBlockSize];
   float blowIn[kBlockSize];
   for (int i = 0; i < kBlockSize; ++i)
   {
      float sample = (input[0][i] + input[1][i]) * .5f;
      float strike = (mInputRouting == kInput_Strike || mInputRouting == kInput_Both) ? sample : 0;
      float blow = (mInputRouting == kInput_Blow || mInputRouting == kInput_Both) ? sample : 0;
      strikeIn[i] = NoiseGate(strike, mStrikeInputLevel);
      blowIn[i] = NoiseGate(blow, mBlowInputLevel);
   }

   mPart->Process(state, blowIn, strikeIn, output[0], output[1], kBlockSize);
}

void ModalSynth::PlayNote(NoteMessage note)
{
   if (!mEnabled)
      return;

   mNoteEvents.Add(note.time, note.velocity / 127.0f, 0, note.pitch, note.modulation);
}

void ModalSynth::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mModelSelector->Draw();
   mLegatoCheckbox->Draw();
   mContourSlider->Draw();
   mBowLevelSlider->Draw();
   mBlowLevelSlider->Draw();
   mStrikeLevelSlider->Draw();
   mFlowSlider->Draw();
   mMalletSlider->Draw();
   mBowTimbreSlider->Draw();
   mBlowTimbreSlider->Draw();
   mStrikeTimbreSlider->Draw();
   mInputRoutingSelector->Draw();
   mModWheelTargetSelector->Draw();
   mPressureTargetSelector->Draw();
   mGeometrySlider->Draw();
   mBrightnessSlider->Draw();
   mDampingSlider->Draw();
   mPositionSlider->Draw();
   mSpaceSlider->Draw();
   mVolumeSlider->Draw();

   //exciter and resonator level meters
   ofPushStyle();
   ofFill();
   float meterX = mWidth - 5;
   float exciterMeterY = 21;
   float resonatorMeterY = 77;
   float meterH = 48;
   ofSetColor(80, 80, 80, gModuleDrawAlpha);
   ofRect(meterX, exciterMeterY, 3, meterH, 0);
   ofRect(meterX, resonatorMeterY, 3, meterH, 0);
   ofSetColor(255, 200, 0, gModuleDrawAlpha);
   float exciter = std::clamp(mPart->exciter_level(), 0.0f, 1.0f);
   ofRect(meterX, exciterMeterY + meterH * (1 - exciter), 3, meterH * exciter, 0);
   ofSetColor(0, 200, 255, gModuleDrawAlpha);
   float resonator = std::clamp(mPart->resonator_level(), 0.0f, 1.0f);
   ofRect(meterX, resonatorMeterY + meterH * (1 - resonator), 3, meterH * resonator, 0);
   ofPopStyle();
}
