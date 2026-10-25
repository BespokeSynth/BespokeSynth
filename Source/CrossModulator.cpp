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

    CrossModulator.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "CrossModulator.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include "warps/dsp/modulator.h"

#include <algorithm>

namespace
{
   const float kSampleRate = 96000;
   const int kBlockSize = 60;

   int16_t FloatToShort(float sample)
   {
      return (int16_t)std::clamp((int)(sample * 32767.0f), -32768, 32767);
   }

   const char* GetAlgorithmName(float algorithm)
   {
      if (algorithm >= .7f)
         return "vocoder";
      const char* kNames[] = { "xfade", "fold", "analog ring", "digital ring", "xor", "compare" };
      return kNames[std::clamp((int)(algorithm * 8 + .5f), 0, 5)];
   }

   //draws a ~10x10 icon centered on (x,y) for algorithm index 0-5, 6-7 for vocoder, or 8 for frozen vocoder
   void DrawAlgorithmIcon(int index, float x, float y)
   {
      const float r = 5;
      switch (index)
      {
         case 0: //crossfade: two opposing ramps
            ofLine(x - r, y + r, x + r, y - r);
            ofLine(x - r, y - r, x + r, y + r);
            break;
         case 1: //fold: wavefolded sine
            ofBeginShape();
            for (int i = 0; i <= 20; ++i)
            {
               float t = i / 20.0f;
               ofVertex(x - r + t * r * 2, y - r * sinf(2.5f * sinf(t * FTWO_PI)) * .9f);
            }
            ofEndShape(false);
            break;
         case 2: //analog ring: diode
            ofTriangle(x - r * .6f, y - r, x - r * .6f, y + r, x + r * .4f, y);
            ofLine(x + r * .4f, y - r, x + r * .4f, y + r);
            ofLine(x - r, y, x + r, y);
            break;
         case 3: //digital ring: multiplication
            ofCircle(x, y, r);
            ofLine(x - r * .6f, y - r * .6f, x + r * .6f, y + r * .6f);
            ofLine(x - r * .6f, y + r * .6f, x + r * .6f, y - r * .6f);
            break;
         case 4: //xor
            ofCircle(x, y, r);
            ofLine(x - r, y, x + r, y);
            ofLine(x, y - r, x, y + r);
            break;
         case 5: //comparator: op-amp
            ofTriangle(x - r * .8f, y - r, x - r * .8f, y + r, x + r, y);
            ofLine(x - r * .6f, y - r * .4f, x - r * .1f, y - r * .4f);
            ofLine(x - r * .35f, y - r * .65f, x - r * .35f, y - r * .15f);
            ofLine(x - r * .6f, y + r * .4f, x - r * .1f, y + r * .4f);
            break;
         case 6: //vocoder: robot face
            ofRect(x - r, y - r * .4f, r * 2, r * 1.4f, 1);
            ofLine(x, y - r * .4f, x, y - r * .8f);
            ofCircle(x, y - r, r * .2f);
            ofRect(x - r * .6f, y - r * .1f, r * .4f, r * .4f, 0);
            ofRect(x + r * .2f, y - r * .1f, r * .4f, r * .4f, 0);
            ofLine(x - r * .5f, y + r * .6f, x + r * .5f, y + r * .6f);
            for (int i = -1; i <= 1; ++i)
               ofLine(x + i * r * .25f, y + r * .45f, x + i * r * .25f, y + r * .75f);
            break;
         case 7: //vocoder, longer release: rounder robot face with two antennae and ears
            ofRect(x - r * .8f, y - r * .4f, r * 1.6f, r * 1.4f, 2.5f);
            ofLine(x - r * .4f, y - r * .4f, x - r * .7f, y - r * .9f);
            ofLine(x + r * .4f, y - r * .4f, x + r * .7f, y - r * .9f);
            ofLine(x - r * .8f, y + r * .1f, x - r, y + r * .1f);
            ofLine(x + r * .8f, y + r * .1f, x + r, y + r * .1f);
            ofCircle(x - r * .35f, y + r * .1f, r * .2f);
            ofCircle(x + r * .35f, y + r * .1f, r * .2f);
            ofRect(x - r * .35f, y + r * .5f, r * .7f, r * .2f, 0);
            break;
         case 8: //frozen vocoder: snowflake
            for (int i = 0; i < 6; ++i)
            {
               float angle = i * FTWO_PI / 6;
               ofVec2f dir(cosf(angle), sinf(angle));
               ofVec2f side(-dir.y, dir.x);
               ofVec2f branch = ofVec2f(x, y) + dir * r * .6f;
               ofLine(x, y, x + dir.x * r, y + dir.y * r);
               ofLine(branch, branch + (dir - side) * r * .3f);
               ofLine(branch, branch + (dir + side) * r * .3f);
            }
            break;
      }
   }
}

CrossModulator::CrossModulator()
: IAudioProcessor(gBufferSize)
{
   mModulator = std::make_unique<warps::Modulator>();
   memset((void*)mModulator.get(), 0, sizeof(warps::Modulator));
   mModulator->Init(kSampleRate);
   mBlockProcessor.Init(2, 1, kSampleRate, kBlockSize);
}

CrossModulator::~CrossModulator()
{
}

void CrossModulator::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 32, 280);
   FLOATSLIDER(mAlgorithmSlider, "algorithm", &mAlgorithm, 0, 1);
   ENDUIBLOCK(mWidth, mHeight);

   UIBLOCK(3, mHeight + 6, 140);
   FLOATSLIDER(mTimbreSlider, "timbre", &mTimbre, 0, 1);
   FLOATSLIDER(mCarrierLevelSlider, "carrier level", &mCarrierLevel, 0, 1);
   FLOATSLIDER(mModulatorLevelSlider, "modulator level", &mModulatorLevel, 0, 1);
   UIBLOCK_NEWCOLUMN();
   DROPDOWN(mCarrierTypeSelector, "carrier", &mCarrierType, 70);
   UIBLOCK_SHIFTRIGHT();
   CHECKBOX(mFrequencyShifterCheckbox, "freq shift", &mFrequencyShifter);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mCarrierNoteSlider, "carrier note", &mCarrierNote, 12, 108);
   FLOATSLIDER(mVolumeSlider, "vol", &mVolume, 0, 2);
   ENDUIBLOCK(mWidth, mHeight);

   mCarrierTypeSelector->AddLabel("external", (int)CarrierType::External);
   mCarrierTypeSelector->AddLabel("sine", (int)CarrierType::Sine);
   mCarrierTypeSelector->AddLabel("triangle", (int)CarrierType::Triangle);
   mCarrierTypeSelector->AddLabel("saw", (int)CarrierType::Saw);
}

void CrossModulator::UpdateCarrierLabels()
{
   //the vocoder uses a different set of internal carrier shapes than the cross-modulation algorithms
   bool vocoder = !mFrequencyShifter && mAlgorithm >= .7f;
   if (vocoder == mShowingVocoderCarrierLabels)
      return;
   mShowingVocoderCarrierLabels = vocoder;
   mCarrierTypeSelector->SetLabel(vocoder ? "saw" : "sine", (int)CarrierType::Sine);
   mCarrierTypeSelector->SetLabel(vocoder ? "pulse" : "triangle", (int)CarrierType::Triangle);
   mCarrierTypeSelector->SetLabel(vocoder ? "noise" : "saw", (int)CarrierType::Saw);
}

void CrossModulator::SetCarrierBuffer(float* buffer, int bufferSize)
{
   if ((int)mCarrierBuffer.size() < bufferSize)
      mCarrierBuffer.resize(bufferSize);
   BufferCopy(mCarrierBuffer.data(), buffer, bufferSize);
   mCarrierBufferSet = true;
}

void CrossModulator::Process(double time)
{
   PROFILER(CrossModulator);

   IAudioReceiver* target = GetTarget();

   if (target == nullptr)
      return;

   SyncBuffers(1);
   int bufferSize = GetBuffer()->BufferSize();
   ChannelBuffer* out = target->GetBuffer();

   if ((int)mCarrierBuffer.size() < bufferSize)
      mCarrierBuffer.resize(bufferSize);
   if (!mCarrierBufferSet)
      std::fill(mCarrierBuffer.begin(), mCarrierBuffer.end(), 0.0f);
   mCarrierBufferSet = false;

   if (!mEnabled)
   {
      Add(out->GetChannel(0), GetBuffer()->GetChannel(0), bufferSize);
      GetVizBuffer()->WriteChunk(GetBuffer()->GetChannel(0), bufferSize, 0);
      GetBuffer()->Reset();
      return;
   }

   ComputeSliders(0);

   //mono sum of the main input is the modulator
   float* modulator = gWorkBuffer + bufferSize;
   BufferCopy(modulator, GetBuffer()->GetChannel(0), bufferSize);
   for (int ch = 1; ch < GetBuffer()->NumActiveChannels(); ++ch)
      Add(modulator, GetBuffer()->GetChannel(ch), bufferSize);
   if (GetBuffer()->NumActiveChannels() > 1)
      Mult(modulator, 1.0f / GetBuffer()->NumActiveChannels(), bufferSize);

   const float* inputs[2] = { mCarrierBuffer.data(), modulator };
   float* outputs[1] = { gWorkBuffer };
   mBlockProcessor.Process(inputs, outputs, bufferSize, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                           {
                              ProcessBlock(blockIn, blockOut, blockSize);
                           });

   Mult(outputs[0], mVolume, bufferSize);
   Add(out->GetChannel(0), outputs[0], bufferSize);
   GetVizBuffer()->WriteChunk(outputs[0], bufferSize, 0);

   GetBuffer()->Reset();
}

void CrossModulator::ProcessBlock(const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize == kBlockSize);

   warps::ShortFrame in[kBlockSize];
   warps::ShortFrame out[kBlockSize];
   for (int i = 0; i < kBlockSize; ++i)
   {
      in[i].l = FloatToShort(input[0][i]);
      in[i].r = FloatToShort(input[1][i]);
   }

   warps::Parameters* parameters = mModulator->mutable_parameters();
   parameters->channel_drive[0] = mCarrierLevel * mCarrierLevel;
   parameters->channel_drive[1] = mModulatorLevel * mModulatorLevel;
   float algorithm = mAlgorithm;
   if (algorithm <= 0.125f)
      algorithm = std::clamp(algorithm * 1.08f - 0.01f, 0.0f, 1.0f); //prevent wavefolder bleed, as on the hardware
   parameters->modulation_algorithm = algorithm;
   parameters->modulation_parameter = mTimbre;
   parameters->frequency_shift_pot = mAlgorithm;
   parameters->frequency_shift_cv = 0;
   parameters->phase_shift = mAlgorithm;
   parameters->note = mCarrierNote;
   parameters->carrier_shape = std::clamp(mCarrierType, 0, 3);

   mModulator->set_easter_egg(mFrequencyShifter);
   mModulator->Process(in, out, kBlockSize);

   for (int i = 0; i < kBlockSize; ++i)
      output[0][i] = out[i].l / 32768.0f;
}

void CrossModulator::PlayNote(NoteMessage note)
{
   if (note.velocity > 0)
      mCarrierNote = note.pitch;
}

void CrossModulator::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   ofPushStyle();
   const char* label = mFrequencyShifter ? "frequency shift" : GetAlgorithmName(mAlgorithm);
   ofSetColor(255, 255, 100, gModuleDrawAlpha);
   DrawTextNormal(label, 3, 13);
   ofPopStyle();

   mCarrierNoteSlider->SetShowing(mCarrierType != (int)CarrierType::External);
   UpdateCarrierLabels();

   mAlgorithmSlider->Draw();
   mTimbreSlider->Draw();
   mCarrierLevelSlider->Draw();
   mModulatorLevelSlider->Draw();
   mCarrierTypeSelector->Draw();
   mFrequencyShifterCheckbox->Draw();
   mCarrierNoteSlider->Draw();
   mVolumeSlider->Draw();

   //algorithm icons above the slider, brightened by how much each one is in use
   {
      ofVec2f sliderPos = mAlgorithmSlider->GetPosition(K(local));
      ofVec2f sliderSize = mAlgorithmSlider->IClickable::GetDimensions();
      float vocoderAmount = std::clamp((mAlgorithm - .7f) * 20 + .5f, 0.0f, 1.0f);
      float iconY = sliderPos.y - 8;

      ofPushStyle();
      ofNoFill();
      ofSetLineWidth(0.5f);
      for (int i = 0; i <= 8; ++i)
      {
         //0-5 are the cross-modulation algorithms, 6-8 the vocoder from short release to frozen
         float amount;
         if (mFrequencyShifter)
            amount = 0;
         else if (i < 6)
            amount = std::max(0.0f, 1 - std::abs(std::min(mAlgorithm * 8, 5.0f) - i)) * (1 - vocoderAmount);
         else
            amount = std::max(0.0f, 1 - std::abs(std::max(mAlgorithm * 8, 6.0f) - i)) * vocoderAmount;
         float x = sliderPos.x + 1 + (sliderSize.x - 2) * mAlgorithmSlider->ValToPos(i / 8.0f, true);
         x = std::clamp(x, sliderPos.x + 6, sliderPos.x + sliderSize.x - 6);
         ofSetColor(ofLerp(120, 255, amount), ofLerp(120, 255, amount), ofLerp(120, 100, amount), gModuleDrawAlpha);
         DrawAlgorithmIcon(i, x, iconY);
      }
      ofPopStyle();
   }
}
