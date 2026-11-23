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

    Texturizer.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "Texturizer.h"
#include "SynthGlobals.h"
#include "IAudioReceiver.h"
#include "ModularSynth.h"
#include "Profiler.h"
#include "UIControlMacros.h"

#include "clouds/dsp/granular_processor.h"
#include "beads/dsp/processor.h"
#include "beads/dsp/synth.h"

#include <algorithm>

namespace
{
   const float kRowHeight = 17;

   //"c" variant
   const float kSampleRateC = 32000;
   const int kBlockSizeC = 32;
   const int kLargeBufferSizeC = 118784;
   const int kSmallBufferSizeC = 65536 - 128;

   //"b" variant
   const int kBlockRateB = 4000; //the hardware processes 4000 blocks per second, whatever the sample rate
   const int kMaxBlockSizeB = 12;
   const int kDelayBufferSizeB = 768 * 1024;
   const int kReverbBufferSizeB = 32768;
   const float kSeedGateMsB = 5;
   const float kMaxPitchB = 24;

   int16_t FloatToShort(float sample)
   {
      return (int16_t)std::clamp((int)(sample * 32767.0f), -32768, 32767);
   }
}

//reserves a row in a UIBLOCK for a shared control that gets moved there when its variant is shown
#define UIBLOCK_SLOT(position)               \
   position = ofVec2f(xPos + xOffset, yPos); \
   UIBLOCK_SHIFTY(kRowHeight);

Texturizer::Texturizer()
: IAudioProcessor(gBufferSize)
{
   mLargeBufferC.resize(kLargeBufferSizeC);
   mSmallBufferC.resize(kSmallBufferSizeC);
   mProcessorC = std::make_unique<clouds::GranularProcessor>();
   memset((void*)mProcessorC.get(), 0, sizeof(clouds::GranularProcessor));
   mProcessorC->Init(mLargeBufferC.data(), mLargeBufferC.size(), mSmallBufferC.data(), mSmallBufferC.size());
   mBlockProcessorC.Init(2, 2, kSampleRateC, kBlockSizeC);

   mDelayBufferB.resize(kDelayBufferSizeB);
   mReverbBufferB.resize(kReverbBufferSizeB);
   uint8_t* delayBuffers[3] = { mDelayBufferB.data(), mDelayBufferB.data() + 256 * 1024, mDelayBufferB.data() + 512 * 1024 };
   mProcessorB = std::make_unique<beads::Processor>();
   mProcessorB->Init(delayBuffers, mReverbBufferB.data());
   mSynthB = std::make_unique<beads::Synth>();
   mSynthB->Init(mReverbBufferB.data());
   ConfigureB();
}

Texturizer::~Texturizer()
{
}

void Texturizer::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   float headerHeight;
   UIBLOCK(3, 3, 120);
   DROPDOWN(mVariantSelector, "variant", (int*)&mVariant, 30);
   UIBLOCK_NEWCOLUMN();
   FLOATSLIDER(mInputGainSlider, "input gain", &mInputGain, 0, 4);
   ENDUIBLOCK(mWidth, headerHeight);

   //"c" variant layout
   UIBLOCK(3, headerHeight + 4, 120);
   DROPDOWN(mModeSelectorC, "mode", &mModeC, 90);
   FLOATSLIDER(mPositionSliderC, "position", &mPositionC, 0, 1);
   FLOATSLIDER(mSizeSlider, "size", &mSize, 0, 1);
   mPositionsC.mSize = mSizeSlider->GetPosition(true);
   FLOATSLIDER(mPitchSlider, "pitch", &mPitch, -48, 48);
   mPositionsC.mPitch = mPitchSlider->GetPosition(true);
   FLOATSLIDER(mDensitySlider, "density", &mDensity, -1, 1);
   mPositionsC.mDensity = mDensitySlider->GetPosition(true);
   FLOATSLIDER(mTextureSliderC, "texture", &mTextureC, 0, 1);
   CHECKBOX(mFreezeCheckbox, "freeze", &mFreeze);
   mPositionsC.mFreeze = mFreezeCheckbox->GetPosition(true);
   UIBLOCK_NEWCOLUMN();
   DROPDOWN(mBufferQualitySelectorC, "buffer", &mBufferQualityC, 90);
   FLOATSLIDER(mDryWetSlider, "dry/wet", &mDryWet, 0, 1);
   mPositionsC.mDryWet = mDryWetSlider->GetPosition(true);
   FLOATSLIDER(mSpreadSliderC, "spread", &mSpreadC, 0, 1);
   FLOATSLIDER(mFeedbackSlider, "feedback", &mFeedback, 0, 1);
   mPositionsC.mFeedback = mFeedbackSlider->GetPosition(true);
   FLOATSLIDER(mReverbSlider, "reverb", &mReverb, 0, 1);
   mPositionsC.mReverb = mReverbSlider->GetPosition(true);
   ENDUIBLOCK(mWidth, mHeightC);

   //"b" variant layout, which shares some of the controls above
   UIBLOCK(3, headerHeight + 4, 120);
   DROPDOWN(mMediaSelectorB, "quality", &mMediaB, 90);
   FLOATSLIDER(mTimeSliderB, "time", &mTimeB, 0, 1);
   UIBLOCK_SLOT(mPositionsB.mSize);
   FLOATSLIDER(mShapeSliderB, "shape", &mShapeB, 0, 1);
   UIBLOCK_SLOT(mPositionsB.mPitch);
   UIBLOCK_SLOT(mPositionsB.mDensity);
   UIBLOCK_SLOT(mPositionsB.mFreeze);
   CHECKBOX(mMonoCheckboxB, "mono", &mMonoB);
   CHECKBOX(mExternalSeedCheckboxB, "ext seed", &mExternalSeedB);
   CHECKBOX(mSynthModeCheckboxB, "synth", &mSynthModeB);
   UIBLOCK_NEWCOLUMN();
   FLOATSLIDER(mTimeRandomSliderB, "time rnd", &mTimeRandomB, -1, 1);
   FLOATSLIDER(mSizeRandomSliderB, "size rnd", &mSizeRandomB, -1, 1);
   FLOATSLIDER(mShapeRandomSliderB, "shape rnd", &mShapeRandomB, -1, 1);
   FLOATSLIDER(mPitchRandomSliderB, "pitch rnd", &mPitchRandomB, -1, 1);
   UIBLOCK_SLOT(mPositionsB.mFeedback);
   UIBLOCK_SLOT(mPositionsB.mDryWet);
   UIBLOCK_SLOT(mPositionsB.mReverb);
   ENDUIBLOCK(mWidth, mHeightB);

   mControlsC = { mModeSelectorC, mPositionSliderC, mTextureSliderC, mBufferQualitySelectorC, mSpreadSliderC };
   mControlsB = { mMediaSelectorB, mTimeSliderB, mShapeSliderB, mMonoCheckboxB, mExternalSeedCheckboxB, mSynthModeCheckboxB, mTimeRandomSliderB, mSizeRandomSliderB, mShapeRandomSliderB, mPitchRandomSliderB };

   mVariantSelector->AddLabel("c", kVariant_C);
   mVariantSelector->AddLabel("b", kVariant_B);
   mVariantSelector->DrawLabel(true);

   mModeSelectorC->AddLabel("granular", clouds::PLAYBACK_MODE_GRANULAR);
   mModeSelectorC->AddLabel("stretch", clouds::PLAYBACK_MODE_STRETCH);
   mModeSelectorC->AddLabel("looping delay", clouds::PLAYBACK_MODE_LOOPING_DELAY);
   mModeSelectorC->AddLabel("spectral", clouds::PLAYBACK_MODE_SPECTRAL);

   mBufferQualitySelectorC->AddLabel("16 bit stereo", 0);
   mBufferQualitySelectorC->AddLabel("16 bit mono", 1);
   mBufferQualitySelectorC->AddLabel("8 bit stereo", 2);
   mBufferQualitySelectorC->AddLabel("8 bit mono", 3);

   mMediaSelectorB->AddLabel("dirty tape", beads::Processor::MEDIA_DIRTY_TAPE);
   mMediaSelectorB->AddLabel("clean tape", beads::Processor::MEDIA_CLEAN_TAPE);
   mMediaSelectorB->AddLabel("vintage digital", beads::Processor::MEDIA_VINTAGE_DIGITAL);
   mMediaSelectorB->AddLabel("digital", beads::Processor::MEDIA_DIGITAL);

   mDensitySlider->AddDetent(0.0f);
   mPitchSlider->AddDetent(-36);
   mPitchSlider->AddDetent(-24);
   mPitchSlider->AddDetent(-12);
   mPitchSlider->AddDetent(0);
   mPitchSlider->AddDetent(12);
   mPitchSlider->AddDetent(24);
   mPitchSlider->AddDetent(36);

   UpdateLayout();
}

void Texturizer::UpdateLayout()
{
   bool isC = mVariant == kVariant_C;
   for (auto* control : mControlsC)
      control->SetShowing(isC);
   for (auto* control : mControlsB)
      control->SetShowing(!isC);

   const SharedPositions& positions = isC ? mPositionsC : mPositionsB;
   mSizeSlider->SetPosition(positions.mSize.x, positions.mSize.y);
   mPitchSlider->SetPosition(positions.mPitch.x, positions.mPitch.y);
   mDensitySlider->SetPosition(positions.mDensity.x, positions.mDensity.y);
   mFreezeCheckbox->SetPosition(positions.mFreeze.x, positions.mFreeze.y);
   mFeedbackSlider->SetPosition(positions.mFeedback.x, positions.mFeedback.y);
   mDryWetSlider->SetPosition(positions.mDryWet.x, positions.mDryWet.y);
   mReverbSlider->SetPosition(positions.mReverb.x, positions.mReverb.y);

   mHeight = isC ? mHeightC : mHeightB;
}

void Texturizer::DropdownUpdated(DropdownList* list, int oldVal, double time)
{
   if (list == mVariantSelector)
      UpdateLayout();
}

void Texturizer::ConfigureB()
{
   mProcessorB->Configure((beads::Processor::Media)std::clamp(mMediaB, 0, 3), mMonoB);
   float sampleRate = mSynthModeB ? 48000.0f : mProcessorB->sample_rate();
   int blockSize = std::min((int)sampleRate / kBlockRateB, kMaxBlockSizeB);
   mBlockProcessorB.Init(2, 2, sampleRate, blockSize);
   mConfiguredMediaB = mMediaB;
   mConfiguredMonoB = mMonoB;
   mConfiguredSynthModeB = mSynthModeB;
}

void Texturizer::Process(double time)
{
   PROFILER(Texturizer);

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

   if (mVariant != mProcessedVariant)
   {
      //start the newly selected variant from a clean resampler state
      if (mVariant == kVariant_C)
         mBlockProcessorC.Reset();
      else
         mBlockProcessorB.Reset();
      mProcessedVariant = mVariant;
   }

   ComputeSliders(0);

   const float* inputs[2] = { GetBuffer()->GetChannel(0), GetBuffer()->GetChannel(inputRight) };
   float* outputs[2] = { gWorkBuffer, gWorkBuffer + bufferSize };
   if (mVariant == kVariant_C)
   {
      mBlockProcessorC.Process(inputs, outputs, bufferSize, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                               {
                                  ProcessBlockC(blockIn, blockOut, blockSize);
                               });
   }
   else
   {
      if (mMediaB != mConfiguredMediaB || mMonoB != mConfiguredMonoB || mSynthModeB != mConfiguredSynthModeB)
         ConfigureB();
      mBlockProcessorB.Process(inputs, outputs, bufferSize, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                               {
                                  ProcessBlockB(blockIn, blockOut, blockSize);
                               });
   }

   for (int ch = 0; ch < 2; ++ch)
   {
      Add(out->GetChannel(ch), outputs[ch], bufferSize);
      GetVizBuffer()->WriteChunk(outputs[ch], bufferSize, ch);
   }

   GetBuffer()->Reset();
}

void Texturizer::ProcessBlockC(const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize == kBlockSizeC);

   clouds::ShortFrame in[kBlockSizeC];
   clouds::ShortFrame out[kBlockSizeC];
   for (int i = 0; i < kBlockSizeC; ++i)
   {
      in[i].l = FloatToShort(input[0][i] * mInputGain);
      in[i].r = FloatToShort(input[1][i] * mInputGain);
   }

   clouds::Parameters* parameters = mProcessorC->mutable_parameters();
   parameters->position = mPositionC;
   parameters->size = mSize;
   parameters->pitch = mPitch;
   parameters->density = mDensity / 2 + 0.5f;
   parameters->texture = mTextureC;
   parameters->dry_wet = mDryWet;
   parameters->stereo_spread = mSpreadC;
   parameters->feedback = mFeedback;
   parameters->reverb = mReverb;
   parameters->freeze = mFreeze;
   parameters->trigger = mTriggerPendingC;
   parameters->gate = mTriggerPendingC;
   mTriggerPendingC = false;

   mProcessorC->set_playback_mode((clouds::PlaybackMode)std::clamp(mModeC, 0, (int)clouds::PLAYBACK_MODE_LAST - 1));
   mProcessorC->set_quality(std::clamp(mBufferQualityC, 0, 3));
   mProcessorC->Process(in, out, kBlockSizeC);
   mProcessorC->Prepare();

   for (int i = 0; i < kBlockSizeC; ++i)
   {
      output[0][i] = out[i].l / 32768.0f;
      output[1][i] = out[i].r / 32768.0f;
   }
}

void Texturizer::ProcessBlockB(const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize <= kMaxBlockSizeB);

   //like the hardware's seed input, pulses become short gates
   if (mSeedPendingB && mExternalSeedB)
      mSeedGateSamplesB = std::max(1, (int)(kSeedGateMsB * .001f * mBlockProcessorB.GetInternalSampleRate()));

   beads::FloatFrame in[kMaxBlockSizeB];
   beads::FloatFrame out[kMaxBlockSizeB];
   bool freeze[kMaxBlockSizeB];
   stmlib::GateFlags seed[kMaxBlockSizeB];
   for (int i = 0; i < blockSize; ++i)
   {
      in[i].l = std::clamp(input[0][i] * mInputGain, -1.0f, 1.0f);
      in[i].r = std::clamp(input[1][i] * mInputGain, -1.0f, 1.0f);
      freeze[i] = mFreeze;
      bool seedHigh = mSeedGateSamplesB > 0;
      if (mSeedGateSamplesB > 0)
         --mSeedGateSamplesB;
      mPreviousSeedFlagsB = seed[i] = stmlib::ExtractGateFlags(mPreviousSeedFlagsB, seedHigh);
   }

   beads::Parameters p;
   p.time.base = mTimeB;
   p.time.attenuverter = mTimeRandomB;
   p.time.cv = 0;
   p.time.has_cv = false;
   p.size.base = mSize;
   p.size.attenuverter = mSizeRandomB;
   p.size.cv = 0;
   p.size.has_cv = false;
   p.shape.base = mShapeB;
   p.shape.attenuverter = mShapeRandomB;
   p.shape.cv = 0;
   p.shape.has_cv = false;
   p.pitch.base = std::clamp(mPitch, -kMaxPitchB, kMaxPitchB);
   p.pitch.attenuverter = mPitchRandomB;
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

   //with an external seed, the seed button is locked, so that density divides (or randomly skips) the incoming triggers.
   //otherwise, the seed button is held, so that grains free-run at the rate set by density, and a pulse briefly releases
   //it. the rising edge that follows restarts the grain clock and fires a grain immediately (and is the only thing that
   //fires grains when density is centered).
   beads::SeedButtonState seedButtonState = mExternalSeedB ? beads::SEED_BUTTON_STATE_LOCKED : beads::SEED_BUTTON_STATE_ON;
   if (mSeedPendingB && !mExternalSeedB)
      seedButtonState = beads::SEED_BUTTON_STATE_OFF;
   mSeedPendingB = false;
   const stmlib::GateFlags* seedInput = mExternalSeedB ? seed : nullptr;

   if (mSynthModeB)
      mSynthB->Render(seedButtonState, seedInput, freeze, (beads::Synth::Resolution)std::clamp(mMediaB, 0, 3), density, p, mix, out, blockSize);
   else
      mProcessorB->Process(seedButtonState, seedInput, freeze, density, p, mix, in, out, blockSize);

   for (int i = 0; i < blockSize; ++i)
   {
      output[0][i] = out[i].l;
      output[1][i] = out[i].r;
   }
}

void Texturizer::OnPulse(double time, float velocity, int flags)
{
   if (mVariant == kVariant_C)
      mTriggerPendingC = true;
   else
      mSeedPendingB = true;
   mLastTriggerTime = time;
}

void Texturizer::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   UpdateLayout();

   mVariantSelector->Draw();
   mInputGainSlider->Draw();
   mSizeSlider->Draw();
   mPitchSlider->Draw();
   mDensitySlider->Draw();
   mFreezeCheckbox->Draw();
   mFeedbackSlider->Draw();
   mDryWetSlider->Draw();
   mReverbSlider->Draw();
   for (auto* control : mControlsC)
      control->Draw();
   for (auto* control : mControlsB)
      control->Draw();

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
