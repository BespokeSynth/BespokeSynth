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

    GrainDelay.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "GrainDelay.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include "beads/dsp/processor.h"
#include "beads/dsp/synth.h"

#include <algorithm>

namespace
{
   const int kBlockRate = 4000; //the hardware processes 4000 blocks per second, whatever the sample rate
   const int kMaxBlockSize = 12;
   const int kDelayBufferSize = 768 * 1024;
   const int kReverbBufferSize = 32768;
   const float kSeedGateMs = 5;
   const float kMaxPitch = 24;
}

GrainDelay::GrainDelay()
: IAudioProcessor(gBufferSize)
{
   mDelayBuffer.resize(kDelayBufferSize);
   mReverbBuffer.resize(kReverbBufferSize);
   uint8_t* delayBuffers[3] = { mDelayBuffer.data(), mDelayBuffer.data() + 256 * 1024, mDelayBuffer.data() + 512 * 1024 };
   mProcessor = MakeEurorackObject<beads::Processor>();
   mProcessor->Init(delayBuffers, mReverbBuffer.data());
   mSynth = MakeEurorackObject<beads::Synth>();
   mSynth->Init(mReverbBuffer.data());
   Configure();
}

GrainDelay::~GrainDelay()
{
}

void GrainDelay::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 120);
   DROPDOWN(mMediaSelector, "quality", &mMedia, 90);
   FLOATSLIDER(mTimeSlider, "time", &mTime, 0, 1);
   FLOATSLIDER(mSizeSlider, "size", &mSize, 0, 1);
   FLOATSLIDER(mShapeSlider, "shape", &mShape, 0, 1);
   FLOATSLIDER(mPitchSlider, "pitch", &mPitch, -kMaxPitch, kMaxPitch);
   FLOATSLIDER(mDensitySlider, "density", &mDensity, -1, 1);
   CHECKBOX(mFreezeCheckbox, "freeze", &mFreeze);
   CHECKBOX(mMonoCheckbox, "mono", &mMono);
   CHECKBOX(mOnlyOnPulseCheckbox, "only on pulse", &mOnlyOnPulse);
   CHECKBOX(mSynthModeCheckbox, "synth", &mSynthMode);
   UIBLOCK_NEWCOLUMN();
   FLOATSLIDER(mTimeRandomSlider, "time rnd", &mTimeRandom, -1, 1);
   FLOATSLIDER(mSizeRandomSlider, "size rnd", &mSizeRandom, -1, 1);
   FLOATSLIDER(mShapeRandomSlider, "shape rnd", &mShapeRandom, -1, 1);
   FLOATSLIDER(mPitchRandomSlider, "pitch rnd", &mPitchRandom, -1, 1);
   FLOATSLIDER(mFeedbackSlider, "feedback", &mFeedback, 0, 1);
   FLOATSLIDER(mDryWetSlider, "dry/wet", &mDryWet, 0, 1);
   FLOATSLIDER(mReverbSlider, "reverb", &mReverb, 0, 1);
   ENDUIBLOCK(mWidth, mHeight);

   mMediaSelector->AddLabel("dirty tape", beads::Processor::MEDIA_DIRTY_TAPE);
   mMediaSelector->AddLabel("clean tape", beads::Processor::MEDIA_CLEAN_TAPE);
   mMediaSelector->AddLabel("vintage digital", beads::Processor::MEDIA_VINTAGE_DIGITAL);
   mMediaSelector->AddLabel("digital", beads::Processor::MEDIA_DIGITAL);

   mDensitySlider->AddDetent(0.0f);
   mPitchSlider->AddDetent(-24);
   mPitchSlider->AddDetent(-12);
   mPitchSlider->AddDetent(0);
   mPitchSlider->AddDetent(12);
   mPitchSlider->AddDetent(24);
}

void GrainDelay::Configure()
{
   mProcessor->Configure((beads::Processor::Media)std::clamp(mMedia, 0, 3), mMono);
   float sampleRate = mSynthMode ? 48000.0f : mProcessor->sample_rate();
   int blockSize = std::min((int)sampleRate / kBlockRate, kMaxBlockSize);
   mBlockProcessor.Init(2, 2, sampleRate, blockSize);
   mConfiguredMedia = mMedia;
   mConfiguredMono = mMono;
   mConfiguredSynthMode = mSynthMode;
}

void GrainDelay::Process(double time)
{
   PROFILER(GrainDelay);

   IAudioReceiver* target = GetTarget();

   if (target == nullptr)
      return;

   SyncBuffers(2);
   int bufferSize = GetBuffer()->BufferSize();
   ChannelBuffer* out = target->GetBuffer();
   int inputRight = GetBuffer()->NumActiveChannels() > 1 ? 1 : 0;

   if (!mEnabled)
   {
      for (int ch = 0; ch < 2; ++ch)
      {
         float* input = GetBuffer()->GetChannel(ch == 0 ? 0 : inputRight);
         Add(out->GetChannel(ch), input, bufferSize);
         GetVizBuffer()->WriteChunk(input, bufferSize, ch);
      }
      GetBuffer()->Reset();
      return;
   }

   ComputeSliders(0);

   const float* inputs[2] = { GetBuffer()->GetChannel(0), GetBuffer()->GetChannel(inputRight) };
   float* outputs[2] = { gWorkBuffer, gWorkBuffer + bufferSize };
   if (mMedia != mConfiguredMedia || mMono != mConfiguredMono || mSynthMode != mConfiguredSynthMode)
      Configure();
   mBlockProcessor.Process(inputs, outputs, bufferSize, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                           {
                              ProcessBlock(blockIn, blockOut, blockSize);
                           });

   for (int ch = 0; ch < 2; ++ch)
   {
      Add(out->GetChannel(ch), outputs[ch], bufferSize);
      GetVizBuffer()->WriteChunk(outputs[ch], bufferSize, ch);
   }

   GetBuffer()->Reset();
}

void GrainDelay::ProcessBlock(const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize <= kMaxBlockSize);

   //like the hardware's seed input, pulses become short gates
   if (mSeedPending && mOnlyOnPulse)
      mSeedGateSamples = std::max(1, (int)(kSeedGateMs * .001f * mBlockProcessor.GetInternalSampleRate()));

   beads::FloatFrame in[kMaxBlockSize];
   beads::FloatFrame out[kMaxBlockSize];
   bool freeze[kMaxBlockSize];
   stmlib::GateFlags seed[kMaxBlockSize];
   for (int i = 0; i < blockSize; ++i)
   {
      in[i].l = std::clamp(input[0][i], -1.0f, 1.0f);
      in[i].r = std::clamp(input[1][i], -1.0f, 1.0f);
      freeze[i] = mFreeze;
      bool seedHigh = mSeedGateSamples > 0;
      if (mSeedGateSamples > 0)
         --mSeedGateSamples;
      mPreviousSeedFlags = seed[i] = stmlib::ExtractGateFlags(mPreviousSeedFlags, seedHigh);
   }

   beads::Parameters p;
   p.time.base = mTime;
   p.time.attenuverter = mTimeRandom;
   p.time.cv = 0;
   p.time.has_cv = false;
   p.size.base = mSize;
   p.size.attenuverter = mSizeRandom;
   p.size.cv = 0;
   p.size.has_cv = false;
   p.shape.base = mShape;
   p.shape.attenuverter = mShapeRandom;
   p.shape.cv = 0;
   p.shape.has_cv = false;
   p.pitch.base = std::clamp(mPitch, -kMaxPitch, kMaxPitch);
   p.pitch.attenuverter = mPitchRandom;
   p.pitch.cv = 0;
   p.pitch.has_cv = false;
   p.monophonic_mode = false;

   beads::ModulatedParameter density;
   density.base = mDensity / 2 + 0.5f;
   density.cv = 0;

   beads::Processor::MixParameters mix;
   mix.feedback = mFeedback;
   mix.dry_wet = mDryWet;
   mix.reverb_amount = mReverb;
   mix.output_gate = false;

   //with "only on pulse", pulses act like the hardware's seed input and the seed button is locked, so that density
   //divides (or randomly skips) the incoming triggers.
   //otherwise, the seed button is held, so that grains free-run at the rate set by density, and a pulse briefly releases
   //it. the rising edge that follows restarts the grain clock and fires a grain immediately (and is the only thing that
   //fires grains when density is centered).
   beads::SeedButtonState seedButtonState = mOnlyOnPulse ? beads::SEED_BUTTON_STATE_LOCKED : beads::SEED_BUTTON_STATE_ON;
   if (mSeedPending && !mOnlyOnPulse)
      seedButtonState = beads::SEED_BUTTON_STATE_OFF;
   mSeedPending = false;
   const stmlib::GateFlags* seedInput = mOnlyOnPulse ? seed : nullptr;

   if (mSynthMode)
      mSynth->Render(seedButtonState, seedInput, freeze, (beads::Synth::Resolution)std::clamp(mMedia, 0, 3), density, p, mix, out, blockSize);
   else
      mProcessor->Process(seedButtonState, seedInput, freeze, density, p, mix, in, out, blockSize);

   for (int i = 0; i < blockSize; ++i)
   {
      output[0][i] = out[i].l;
      output[1][i] = out[i].r;
   }
}

void GrainDelay::OnPulse(double time, float velocity, int flags)
{
   mSeedPending = true;
   mLastTriggerTime = time;
}

void GrainDelay::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mMediaSelector->Draw();
   mTimeSlider->Draw();
   mSizeSlider->Draw();
   mShapeSlider->Draw();
   mPitchSlider->Draw();
   mDensitySlider->Draw();
   mFreezeCheckbox->Draw();
   mMonoCheckbox->Draw();
   mOnlyOnPulseCheckbox->Draw();
   mSynthModeCheckbox->Draw();
   mTimeRandomSlider->Draw();
   mSizeRandomSlider->Draw();
   mShapeRandomSlider->Draw();
   mPitchRandomSlider->Draw();
   mFeedbackSlider->Draw();
   mDryWetSlider->Draw();
   mReverbSlider->Draw();

   float triggerFade = 1 - std::clamp((float)(gTime - mLastTriggerTime) / 150.0f, 0.0f, 1.0f);
   if (triggerFade > 0)
   {
      ofPushStyle();
      ofFill();
      ofSetColor(255, 255, 255, 255 * triggerFade);
      ofRect(mWidth - 12, mHeight - 12, 8, 8);
      ofPopStyle();
   }
}
