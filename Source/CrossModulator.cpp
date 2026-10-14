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

   UIBLOCK(3, 3, 140);
   FLOATSLIDER(mAlgorithmSlider, "algorithm", &mAlgorithm, 0, 1);
   FLOATSLIDER(mTimbreSlider, "timbre", &mTimbre, 0, 1);
   FLOATSLIDER(mCarrierLevelSlider, "carrier level", &mCarrierLevel, 0, 1);
   FLOATSLIDER(mModulatorLevelSlider, "modulator level", &mModulatorLevel, 0, 1);
   DROPDOWN(mCarrierShapeSelector, "carrier", &mCarrierShape, 70);
   UIBLOCK_SHIFTRIGHT();
   CHECKBOX(mFrequencyShifterCheckbox, "freq shifter", &mFrequencyShifter);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mCarrierNoteSlider, "carrier note", &mCarrierNote, 12, 108);
   FLOATSLIDER(mVolumeSlider, "vol", &mVolume, 0, 2);
   ENDUIBLOCK(mWidth, mHeight);

   mHeight += 12;

   mCarrierShapeSelector->AddLabel("external", 0);
   mCarrierShapeSelector->AddLabel("sine", 1);
   mCarrierShapeSelector->AddLabel("triangle", 2);
   mCarrierShapeSelector->AddLabel("saw", 3);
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
   parameters->carrier_shape = std::clamp(mCarrierShape, 0, 3);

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

   mAlgorithmSlider->Draw();
   mTimbreSlider->Draw();
   mCarrierLevelSlider->Draw();
   mModulatorLevelSlider->Draw();
   mCarrierShapeSelector->Draw();
   mFrequencyShifterCheckbox->Draw();
   mCarrierNoteSlider->Draw();
   mVolumeSlider->Draw();

   const char* label = mFrequencyShifter ? "frequency shift" : GetAlgorithmName(mAlgorithm);
   DrawTextNormal(label, 3, mHeight - 3);
}
