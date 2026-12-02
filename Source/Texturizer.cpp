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

#include <algorithm>

namespace
{
   const float kSampleRate = 32000;
   const int kBlockSize = 32;
   const int kLargeBufferSize = 118784;
   const int kSmallBufferSize = 65536 - 128;

   int16_t FloatToShort(float sample)
   {
      return (int16_t)std::clamp((int)(sample * 32767.0f), -32768, 32767);
   }
}

Texturizer::Texturizer()
: IAudioProcessor(gBufferSize)
{
   mLargeBuffer.resize(kLargeBufferSize);
   mSmallBuffer.resize(kSmallBufferSize);
   mProcessor = std::make_unique<clouds::GranularProcessor>();
   memset((void*)mProcessor.get(), 0, sizeof(clouds::GranularProcessor));
   mProcessor->Init(mLargeBuffer.data(), mLargeBuffer.size(), mSmallBuffer.data(), mSmallBuffer.size());
   mBlockProcessor.Init(2, 2, kSampleRate, kBlockSize);
}

Texturizer::~Texturizer()
{
}

void Texturizer::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 3, 120);
   DROPDOWN(mModeSelector, "mode", &mMode, 90);
   FLOATSLIDER(mPositionSlider, "position", &mPosition, 0, 1);
   FLOATSLIDER(mSizeSlider, "size", &mSize, 0, 1);
   FLOATSLIDER(mPitchSlider, "pitch", &mPitch, -48, 48);
   FLOATSLIDER(mDensitySlider, "density", &mDensity, -1, 1);
   FLOATSLIDER(mTextureSlider, "texture", &mTexture, 0, 1);
   CHECKBOX(mFreezeCheckbox, "freeze", &mFreeze);
   UIBLOCK_NEWCOLUMN();
   DROPDOWN(mBufferQualitySelector, "buffer", &mBufferQuality, 90);
   FLOATSLIDER(mDryWetSlider, "dry/wet", &mDryWet, 0, 1);
   FLOATSLIDER(mSpreadSlider, "spread", &mSpread, 0, 1);
   FLOATSLIDER(mFeedbackSlider, "feedback", &mFeedback, 0, 1);
   FLOATSLIDER(mReverbSlider, "reverb", &mReverb, 0, 1);
   ENDUIBLOCK(mWidth, mHeight);

   mModeSelector->AddLabel("granular", clouds::PLAYBACK_MODE_GRANULAR);
   mModeSelector->AddLabel("stretch", clouds::PLAYBACK_MODE_STRETCH);
   mModeSelector->AddLabel("looping delay", clouds::PLAYBACK_MODE_LOOPING_DELAY);
   mModeSelector->AddLabel("spectral", clouds::PLAYBACK_MODE_SPECTRAL);

   mBufferQualitySelector->AddLabel("16 bit stereo", 0);
   mBufferQualitySelector->AddLabel("16 bit mono", 1);
   mBufferQualitySelector->AddLabel("8 bit stereo", 2);
   mBufferQualitySelector->AddLabel("8 bit mono", 3);

   mDensitySlider->AddDetent(0.0f);
   mPitchSlider->AddDetent(-36);
   mPitchSlider->AddDetent(-24);
   mPitchSlider->AddDetent(-12);
   mPitchSlider->AddDetent(0);
   mPitchSlider->AddDetent(12);
   mPitchSlider->AddDetent(24);
   mPitchSlider->AddDetent(36);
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

   ComputeSliders(0);

   const float* inputs[2] = { GetBuffer()->GetChannel(0), GetBuffer()->GetChannel(inputRight) };
   float* outputs[2] = { gWorkBuffer, gWorkBuffer + bufferSize };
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

void Texturizer::ProcessBlock(const float* const* input, float* const* output, int blockSize)
{
   assert(blockSize == kBlockSize);

   clouds::ShortFrame in[kBlockSize];
   clouds::ShortFrame out[kBlockSize];
   for (int i = 0; i < kBlockSize; ++i)
   {
      in[i].l = FloatToShort(input[0][i]);
      in[i].r = FloatToShort(input[1][i]);
   }

   clouds::Parameters* parameters = mProcessor->mutable_parameters();
   parameters->position = mPosition;
   parameters->size = mSize;
   parameters->pitch = mPitch;
   parameters->density = mDensity / 2 + 0.5f;
   parameters->texture = mTexture;
   parameters->dry_wet = mDryWet;
   parameters->stereo_spread = mSpread;
   parameters->feedback = mFeedback;
   parameters->reverb = mReverb;
   parameters->freeze = mFreeze;
   parameters->trigger = mTriggerPending;
   parameters->gate = mTriggerPending;
   mTriggerPending = false;

   mProcessor->set_playback_mode((clouds::PlaybackMode)std::clamp(mMode, 0, (int)clouds::PLAYBACK_MODE_LAST - 1));
   mProcessor->set_quality(std::clamp(mBufferQuality, 0, 3));
   mProcessor->Process(in, out, kBlockSize);
   mProcessor->Prepare();

   for (int i = 0; i < kBlockSize; ++i)
   {
      output[0][i] = out[i].l / 32768.0f;
      output[1][i] = out[i].r / 32768.0f;
   }
}

void Texturizer::OnPulse(double time, float velocity, int flags)
{
   mTriggerPending = true;
   mLastTriggerTime = time;
}

void Texturizer::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mModeSelector->Draw();
   mPositionSlider->Draw();
   mSizeSlider->Draw();
   mPitchSlider->Draw();
   mDensitySlider->Draw();
   mTextureSlider->Draw();
   mFreezeCheckbox->Draw();
   mBufferQualitySelector->Draw();
   mDryWetSlider->Draw();
   mSpreadSlider->Draw();
   mFeedbackSlider->Draw();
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
