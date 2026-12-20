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

    EurorackUtils.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "EurorackUtils.h"
#include "SynthGlobals.h"
#include "ChannelBuffer.h"
#include "Profiler.h"

#include <algorithm>
#include <cmath>

namespace
{
   const int kKernelZeroCrossings = 12;
   const int kKernelResolution = 512; //table entries per input sample
   const double kCutoffMargin = 0.92;
}

void StreamingResampler::Init(int numChannels, double inputRate, double outputRate)
{
   mNumChannels = numChannels;
   mPassthrough = std::abs(inputRate - outputRate) < 1e-6;
   mStep = inputRate / outputRate;
   mBuffers.assign(numChannels, std::vector<float>());
   mKernel.clear();

   if (mPassthrough)
   {
      mHalfWidth = 0;
   }
   else
   {
      double cutoff = kCutoffMargin * std::min(1.0, outputRate / inputRate); //as a fraction of the input nyquist
      double halfWidth = kKernelZeroCrossings / cutoff;
      mHalfWidth = (int)std::ceil(halfWidth);
      mKernel.resize(mHalfWidth * kKernelResolution + 2);
      for (size_t i = 0; i < mKernel.size(); ++i)
      {
         double t = (double)i / kKernelResolution;
         double sinc = (t == 0) ? 1.0 : std::sin(M_PI * cutoff * t) / (M_PI * cutoff * t);
         double windowPos = std::min(1.0, t / halfWidth); //blackman-harris window, centered at 0
         double phase = M_PI * (1.0 + windowPos);
         double window = 0.35875 - 0.48829 * std::cos(phase) + 0.14128 * std::cos(2 * phase) - 0.01168 * std::cos(3 * phase);
         mKernel[i] = (float)(cutoff * sinc * window);
      }
   }

   Reset();
}

void StreamingResampler::Reset()
{
   //prime with half a kernel of silence, so the first output frame lines up with the first input frame
   for (auto& buffer : mBuffers)
      buffer.assign(mHalfWidth, 0.0f);
   mBufferedFrames = mHalfWidth;
   mPos = mHalfWidth;
}

float StreamingResampler::Kernel(double t) const
{
   t = std::abs(t) * kKernelResolution;
   int index = (int)t;
   if (index >= (int)mKernel.size() - 1)
      return 0;
   float frac = (float)(t - index);
   return mKernel[index] + (mKernel[index + 1] - mKernel[index]) * frac;
}

void StreamingResampler::Write(const float* const* input, int numFrames)
{
   for (int ch = 0; ch < mNumChannels; ++ch)
      mBuffers[ch].insert(mBuffers[ch].end(), input[ch], input[ch] + numFrames);
   mBufferedFrames += numFrames;
}

int StreamingResampler::GetReadableFrames() const
{
   if (mPassthrough)
      return mBufferedFrames - (int)mPos;

   double available = (mBufferedFrames - 1 - mHalfWidth) - mPos;
   if (available < 0)
      return 0;
   return (int)std::floor(available / mStep) + 1;
}

void StreamingResampler::Read(float* const* output, int numFrames)
{
   assert(numFrames <= GetReadableFrames());

   if (mPassthrough)
   {
      int start = (int)mPos;
      for (int ch = 0; ch < mNumChannels; ++ch)
      {
         std::copy(mBuffers[ch].begin() + start, mBuffers[ch].begin() + start + numFrames, output[ch]);
         mBuffers[ch].erase(mBuffers[ch].begin(), mBuffers[ch].begin() + start + numFrames);
      }
      mBufferedFrames -= start + numFrames;
      mPos = 0;
      return;
   }

   const int kMaxTaps = 1024;
   float weights[kMaxTaps];
   int numTaps = 2 * mHalfWidth;
   assert(numTaps <= kMaxTaps);
   for (int i = 0; i < numFrames; ++i)
   {
      int center = (int)std::floor(mPos);
      double frac = mPos - center;
      int first = center - mHalfWidth + 1;
      for (int tap = 0; tap < numTaps; ++tap)
         weights[tap] = Kernel((first + tap) - center - frac);

      for (int ch = 0; ch < mNumChannels; ++ch)
      {
         const float* in = mBuffers[ch].data() + first;
         float sum = 0;
         for (int tap = 0; tap < numTaps; ++tap)
            sum += in[tap] * weights[tap];
         output[ch][i] = sum;
      }

      mPos += mStep;
   }

   //discard input that is no longer needed
   int discard = (int)std::floor(mPos) - mHalfWidth;
   if (discard > 0)
   {
      for (auto& buffer : mBuffers)
         buffer.erase(buffer.begin(), buffer.begin() + discard);
      mBufferedFrames -= discard;
      mPos -= discard;
   }
}

void EurorackBlockProcessor::Init(int numInputChannels, int numOutputChannels, double internalSampleRate, int blockSize)
{
   mNumInputChannels = numInputChannels;
   mNumOutputChannels = numOutputChannels;
   mInternalSampleRate = internalSampleRate;
   mBlockSize = blockSize;

   mBlockInput.assign(numInputChannels, std::vector<float>(blockSize));
   mBlockOutput.assign(numOutputChannels, std::vector<float>(blockSize));
   mBlockInputPtrs.resize(numInputChannels);
   mBlockOutputPtrs.resize(numOutputChannels);
   for (int ch = 0; ch < numInputChannels; ++ch)
      mBlockInputPtrs[ch] = mBlockInput[ch].data();
   for (int ch = 0; ch < numOutputChannels; ++ch)
      mBlockOutputPtrs[ch] = mBlockOutput[ch].data();

   InitResamplers();
}

void EurorackBlockProcessor::InitResamplers()
{
   mHostSampleRate = gSampleRate;
   if (mNumInputChannels > 0)
      mInputResampler.Init(mNumInputChannels, gSampleRate, mInternalSampleRate);
   mOutputResampler.Init(mNumOutputChannels, mInternalSampleRate, gSampleRate);
   Reset();
}

void EurorackBlockProcessor::Reset()
{
   if (mNumInputChannels > 0)
   {
      mInputResampler.Reset();
      mOutputResampler.Reset();

      //prime the output with a block of silence, so that it doesn't underrun while waiting for the next full input block
      for (auto& channel : mBlockOutput)
         std::fill(channel.begin(), channel.end(), 0.0f);
      mOutputResampler.Write(mBlockOutputPtrs.data(), mBlockSize);
   }
   else
   {
      mOutputResampler.Reset();
   }
}

void EurorackBlockProcessor::Process(const float* const* input, float* const* output, int numFrames, const ProcessFn& processFn)
{
   if (mHostSampleRate != gSampleRate)
      InitResamplers();

   if (mNumInputChannels > 0)
   {
      mInputResampler.Write(input, numFrames);
      while (mInputResampler.GetReadableFrames() >= mBlockSize)
      {
         mInputResampler.Read(mBlockInputPtrs.data(), mBlockSize);
         processFn(mBlockInputPtrs.data(), mBlockOutputPtrs.data(), mBlockSize);
         mOutputResampler.Write(mBlockOutputPtrs.data(), mBlockSize);
      }
   }
   else
   {
      while (mOutputResampler.GetReadableFrames() < numFrames)
      {
         processFn(nullptr, mBlockOutputPtrs.data(), mBlockSize);
         mOutputResampler.Write(mBlockOutputPtrs.data(), mBlockSize);
      }
   }

   int readable = std::min(numFrames, mOutputResampler.GetReadableFrames());
   int missing = numFrames - readable;
   if (missing > 0)
   {
      //underrun, which shouldn't happen in practice. pad the start with silence.
      for (int ch = 0; ch < mNumOutputChannels; ++ch)
         std::fill(output[ch], output[ch] + missing, 0.0f);
   }
   if (readable > 0)
   {
      float* offsetOutput[16];
      assert(mNumOutputChannels <= 16);
      for (int ch = 0; ch < mNumOutputChannels; ++ch)
         offsetOutput[ch] = output[ch] + missing;
      mOutputResampler.Read(offsetOutput, readable);
   }
}

void EurorackNoteVoice::InitBlockProcessor(double internalSampleRate, int blockSize, int numInputChannels, int numOutputChannels)
{
   assert(numInputChannels <= kMaxChannels && numOutputChannels >= 1 && numOutputChannels <= kMaxChannels);
   mNumInputChannels = numInputChannels;
   mNumOutputChannels = numOutputChannels;
   mBlockProcessor.Init(numInputChannels, numOutputChannels, internalSampleRate, blockSize);
}

void EurorackNoteVoice::Start(double time, float amount)
{
   mStartTime = time;
   mPendingVelocity = amount;
   mActive = true;
   mSilentSamples = 0;
}

void EurorackNoteVoice::EndVoice()
{
   if (mStartTime < 0) //don't end if there's another note waiting to start
      mActive = false;
}

void EurorackNoteVoice::Stop(double time)
{
   mStopTime = time;
}

void EurorackNoteVoice::ClearVoice()
{
   mStartTime = -1;
   mStopTime = -1;
   mActive = false;
   mClearPending = true; //handled in Process(), since this can be called from outside of the audio thread
   OnClear();
}

bool EurorackNoteVoice::Process(double time, ChannelBuffer* out, int oversampling)
{
   PROFILER(EurorackNoteVoice);

   if (!mActive)
      return false;

   if (mClearPending)
   {
      mClearPending = false;
      mGate = false;
      mAwaitingFirstNote = true;
      mBlockProcessor.Reset();
   }

   const float kSilenceThreshold = 1e-5f;
   const float kSilenceTimeMs = 100;

   int bufferSize = out->BufferSize();
   for (int ch = 0; ch < mNumOutputChannels; ++ch)
   {
      if ((int)mOutputBuffers[ch].size() < bufferSize)
         mOutputBuffers[ch].resize(bufferSize);
   }
   for (int ch = 0; ch < mNumInputChannels; ++ch)
   {
      if ((int)mInputBuffers[ch].size() < bufferSize)
         mInputBuffers[ch].resize(bufferSize);
      int inputFrames = 0;
      const float* input = GetInput(ch, inputFrames);
      inputFrames = input != nullptr ? std::min(inputFrames, bufferSize) : 0; //there can be less input than we need, when fading out a stolen voice
      if (inputFrames > 0)
         std::copy(input, input + inputFrames, mInputBuffers[ch].begin());
      std::fill(mInputBuffers[ch].begin() + inputFrames, mInputBuffers[ch].begin() + bufferSize, 0.0f);
   }

   //split the buffer at note on/off times
   int pos = 0;
   while (pos < bufferSize)
   {
      int startOffset = mStartTime >= 0 ? std::max(pos, (int)((mStartTime - time) * gSampleRateMs)) : bufferSize;
      int stopOffset = mStopTime >= 0 ? std::max(pos, (int)((mStopTime - time) * gSampleRateMs)) : bufferSize;

      if (stopOffset <= pos && stopOffset <= startOffset)
      {
         mStopTime = -1;
         if (mGate)
         {
            mGate = false;
            OnNoteOff();
         }
         continue;
      }
      if (startOffset <= pos)
      {
         mStartTime = -1;
         mAwaitingFirstNote = false;
         bool retrigger = mGate;
         mGate = true;
         mVelocity = mPendingVelocity;
         OnNoteOn(retrigger);
         continue;
      }

      int segmentEnd = std::min(bufferSize, std::min(startOffset, stopOffset));
      if (mAwaitingFirstNote)
      {
         //don't let the state of the previous note sound before the new note starts
         for (int ch = 0; ch < mNumOutputChannels; ++ch)
            std::fill(mOutputBuffers[ch].begin() + pos, mOutputBuffers[ch].begin() + segmentEnd, 0.0f);
      }
      else
      {
         RenderSegment(segmentEnd - pos, pos);
      }
      pos = segmentEnd;
   }

   float peak = 0;
   for (int ch = 0; ch < mNumOutputChannels; ++ch)
   {
      for (int i = 0; i < bufferSize; ++i)
         peak = std::max(peak, std::abs(mOutputBuffers[ch][i]));
   }

   const float* outputLeft = mOutputBuffers[0].data();
   const float* outputRight = mOutputBuffers[mNumOutputChannels - 1].data();

   if (out->NumActiveChannels() == 1)
   {
      for (int i = 0; i < bufferSize; ++i)
         out->GetChannel(0)[i] += (outputLeft[i] + outputRight[i]) * .5f;
   }
   else
   {
      float leftGain = GetLeftPanGain(GetPan());
      float rightGain = GetRightPanGain(GetPan());
      for (int i = 0; i < bufferSize; ++i)
      {
         out->GetChannel(0)[i] += outputLeft[i] * leftGain;
         out->GetChannel(1)[i] += outputRight[i] * rightGain;
      }
   }

   if (!mGate && mStartTime < 0)
   {
      if (peak < kSilenceThreshold)
         mSilentSamples += bufferSize;
      else
         mSilentSamples = 0;
      if (mSilentSamples * gInvSampleRateMs > kSilenceTimeMs)
         mActive = false;
   }
   else
   {
      mSilentSamples = 0;
   }

   return true;
}

void EurorackNoteVoice::RenderSegment(int numFrames, int samplesIn)
{
   mPitch = GetPitch(samplesIn);
   mPitchBend = GetModulators().pitchBend ? GetModulators().pitchBend->GetValue(samplesIn) : ModulationParameters::kDefaultPitchBend;
   mModWheel = GetModWheelAmount(GetModulators(), samplesIn);
   mPressure = GetPressureAmount(GetModulators(), samplesIn);
   const float* inputs[kMaxChannels]{};
   float* outputs[kMaxChannels]{};
   for (int ch = 0; ch < mNumInputChannels; ++ch)
      inputs[ch] = mInputBuffers[ch].data() + samplesIn;
   for (int ch = 0; ch < mNumOutputChannels; ++ch)
      outputs[ch] = mOutputBuffers[ch].data() + samplesIn;
   mBlockProcessor.Process(inputs, outputs, numFrames, [this](const float* const* blockIn, float* const* blockOut, int blockSize)
                           {
                              RenderMultichannelBlock(blockIn, blockOut, blockSize);
                           });
}

void EurorackEventQueue::Add(double time, float value, int type, int pitch, ModulationParameters modulation)
{
   std::lock_guard<std::mutex> lock(mMutex);
   if (mNumEvents < kMaxEvents)
   {
      mEvents[mNumEvents].mTime = time;
      mEvents[mNumEvents].mValue = value;
      mEvents[mNumEvents].mType = type;
      mEvents[mNumEvents].mPitch = pitch;
      mEvents[mNumEvents].mModulation = modulation;
      ++mNumEvents;
   }
}

void EurorackEventQueue::Collect(double bufferStartTime, int bufferSize, std::vector<EurorackEvent>& events)
{
   std::lock_guard<std::mutex> lock(mMutex);
   events.clear();
   double bufferEndTime = bufferStartTime + bufferSize * gInvSampleRateMs;
   int numRemaining = 0;
   for (int i = 0; i < mNumEvents; ++i)
   {
      if (mEvents[i].mTime < bufferEndTime)
      {
         EurorackEvent event;
         event.mSampleOffset = ofClamp((int)((mEvents[i].mTime - bufferStartTime) * gSampleRateMs), 0, bufferSize - 1);
         event.mValue = mEvents[i].mValue;
         event.mType = mEvents[i].mType;
         event.mPitch = mEvents[i].mPitch;
         event.mModulation = mEvents[i].mModulation;
         events.push_back(event);
      }
      else
      {
         mEvents[numRemaining++] = mEvents[i];
      }
   }
   mNumEvents = numRemaining;
   std::stable_sort(events.begin(), events.end(), [](const EurorackEvent& a, const EurorackEvent& b)
                    {
                       return a.mSampleOffset < b.mSampleOffset;
                    });
}

void EurorackNoteStack::NoteOn(int pitch, float velocity, ModulationParameters modulation)
{
   NoteOff(pitch);
   if (mNumNotes == kMaxNotes)
      NoteOff(mNotes[0].mPitch);
   mNotes[mNumNotes].mPitch = pitch;
   mNotes[mNumNotes].mVelocity = velocity;
   mNotes[mNumNotes].mModulation = modulation;
   ++mNumNotes;
   mLastPitch = pitch;
   mLastVelocity = velocity;
   mLastModulation = modulation;
}

void EurorackNoteStack::NoteOff(int pitch)
{
   for (int i = 0; i < mNumNotes; ++i)
   {
      if (mNotes[i].mPitch == pitch)
      {
         for (int j = i; j < mNumNotes - 1; ++j)
            mNotes[j] = mNotes[j + 1];
         --mNumNotes;
         break;
      }
   }
}

float EurorackNoteStack::GetPitchBend(int samplesIn) const
{
   const ModulationParameters& modulation = GetModulation();
   return modulation.pitchBend ? modulation.pitchBend->GetValue(samplesIn) : ModulationParameters::kDefaultPitchBend;
}
