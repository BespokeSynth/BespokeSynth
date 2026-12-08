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

    EurorackUtils.h
    Created: 12 Oct 2026

    shared helpers for the modules built on the eurorack module DSP code in
    libs/eurorack (see libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include <vector>
#include <functional>
#include <mutex>
#include <memory>
#include <new>
#include <cstring>

#include "IModulator.h"
#include "IPulseReceiver.h"
#include "IMidiVoice.h"
#include "Transport.h"

class IDrawableModule;
class PatchCableSource;
class ChannelBuffer;
class DropdownList;

//allocates a DSP object from the firmware code in zeroed memory. on the hardware these objects live in static memory,
//which is zeroed at boot, and some of the code relies on that for fields that Init() doesn't set.
template <typename T>
std::unique_ptr<T> MakeEurorackObject()
{
   static_assert(alignof(T) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__, "over-aligned types need an aligned allocation");
   void* memory = ::operator new(sizeof(T));
   memset(memory, 0, sizeof(T));
   return std::unique_ptr<T>(new (memory) T());
}

//streaming windowed-sinc sample rate converter, for running DSP code that was written for a fixed sample rate
class StreamingResampler
{
public:
   void Init(int numChannels, double inputRate, double outputRate);
   void Reset();
   bool IsInitialized() const { return mNumChannels > 0; }

   void Write(const float* const* input, int numFrames);
   int GetReadableFrames() const;
   void Read(float* const* output, int numFrames);

private:
   float Kernel(double t) const;

   int mNumChannels{ 0 };
   bool mPassthrough{ true };
   double mStep{ 1 }; //input frames per output frame
   double mPos{ 0 }; //position of the next output frame, in input frames from the start of mBuffers
   int mHalfWidth{ 0 };
   std::vector<float> mKernel;
   std::vector<std::vector<float>> mBuffers;
   int mBufferedFrames{ 0 };
};

//runs a processor that works on fixed-size blocks at a fixed internal sample rate, converting to and from gSampleRate
class EurorackBlockProcessor
{
public:
   using ProcessFn = std::function<void(const float* const* input, float* const* output, int blockSize)>;

   void Init(int numInputChannels, int numOutputChannels, double internalSampleRate, int blockSize);
   void Reset();
   //input may be null if there are no input channels
   void Process(const float* const* input, float* const* output, int numFrames, const ProcessFn& processFn);
   double GetInternalSampleRate() const { return mInternalSampleRate; }

private:
   void InitResamplers();

   int mNumInputChannels{ 0 };
   int mNumOutputChannels{ 0 };
   double mInternalSampleRate{ 48000 };
   int mBlockSize{ 1 };
   int mHostSampleRate{ 0 };
   StreamingResampler mInputResampler;
   StreamingResampler mOutputResampler;
   std::vector<std::vector<float>> mBlockInput;
   std::vector<std::vector<float>> mBlockOutput;
   std::vector<float*> mBlockInputPtrs;
   std::vector<float*> mBlockOutputPtrs;
};

//a note's modwheel and pressure, for adding to parameters. 0 if the note doesn't carry that modulation.
inline float GetModWheelAmount(const ModulationParameters& modulation, int samplesIn)
{
   return modulation.modWheel ? modulation.modWheel->GetValue(samplesIn) : 0;
}
inline float GetPressureAmount(const ModulationParameters& modulation, int samplesIn)
{
   return modulation.pressure ? modulation.pressure->GetValue(samplesIn) : 0;
}

//base for polyphonic voices that render mono audio in fixed-size blocks at a fixed internal sample rate.
//handles note start/stop timing within the buffer, sample rate conversion, panning, and ending the voice once it falls silent.
class EurorackNoteVoice : public IMidiVoice
{
public:
   //IMidiVoice
   void Start(double time, float amount) override;
   void Stop(double time) override;
   void ClearVoice() override;
   bool Process(double time, ChannelBuffer* out, int oversampling) override;
   bool IsDone(double time) override { return !mActive; }

protected:
   void InitBlockProcessor(double internalSampleRate, int blockSize);
   virtual void RenderBlock(float* output, int blockSize) = 0;
   virtual void OnNoteOn(bool retrigger) {}
   virtual void OnNoteOff() {}
   virtual void OnClear() {}
   void EndVoice(); //call when the voice has finished its release

   bool mGate{ false };
   float mVelocity{ 0 };
   float mPitch{ 60 }; //pitch (including bend) at the start of the current render segment
   float mModWheel{ 0 }; //modwheel at the start of the current render segment
   float mPressure{ 0 }; //pressure at the start of the current render segment

private:
   void RenderSegment(float* output, int numFrames, int samplesIn);

   EurorackBlockProcessor mBlockProcessor;
   double mStartTime{ -1 };
   double mStopTime{ -1 };
   float mPendingVelocity{ 0 };
   bool mActive{ false };
   int mSilentSamples{ 0 };
   std::vector<float> mOutputBuffer;
};

//a modulation output whose value is computed per-sample for each buffer, for modules with several cv outputs
class EurorackModulatorOutput : public IModulator
{
public:
   void Init(IDrawableModule* owner, bool bipolar);
   PatchCableSource* GetCableSource() const { return mTargetCableSource; }
   void UpdateControl() { OnModulatorRepatch(); }

   //values are 0 to 1 (or -1 to 1 if bipolar), and get mapped to the target's modulation range
   void SetValue(int sampleIdx, float value);
   void SetAllValues(float value);
   float GetLastValue() const;

   //IModulator
   float Value(int samplesIn = 0) override;
   bool Active() const override;

private:
   IDrawableModule* mOwner{ nullptr };
   bool mBipolar{ false };
   std::vector<float> mValues;
};

//collects pulse/note/gate events that arrive during a buffer and converts them to sample offsets
struct EurorackEvent
{
   int mSampleOffset{ 0 };
   float mValue{ 0 };
   int mType{ 0 };
   int mPitch{ 0 };
   ModulationParameters mModulation;
};

class EurorackEventQueue
{
public:
   void Add(double time, float value, int type, int pitch = 0, ModulationParameters modulation = ModulationParameters());
   //returns events for the buffer starting at bufferStartTime, sorted by sample offset. events in the future are kept for later.
   void Collect(double bufferStartTime, int bufferSize, std::vector<EurorackEvent>& events);

private:
   struct TimedEvent
   {
      double mTime{ 0 };
      float mValue{ 0 };
      int mType{ 0 };
      int mPitch{ 0 };
      ModulationParameters mModulation;
   };
   static constexpr int kMaxEvents = 256;
   TimedEvent mEvents[kMaxEvents];
   int mNumEvents{ 0 };
   std::mutex mMutex;
};

//tracks held notes for monophonic modules, with last-note priority
class EurorackNoteStack
{
public:
   void NoteOn(int pitch, float velocity, ModulationParameters modulation);
   void NoteOff(int pitch);
   void Clear() { mNumNotes = 0; }
   bool HasNotes() const { return mNumNotes > 0; }
   int GetPitch() const { return mNumNotes > 0 ? mNotes[mNumNotes - 1].mPitch : mLastPitch; }
   float GetVelocity() const { return mNumNotes > 0 ? mNotes[mNumNotes - 1].mVelocity : mLastVelocity; }
   float GetPitchBend(int samplesIn) const;
   float GetModWheel(int samplesIn) const { return GetModWheelAmount(GetModulation(), samplesIn); }
   float GetPressure(int samplesIn) const { return GetPressureAmount(GetModulation(), samplesIn); }

private:
   const ModulationParameters& GetModulation() const { return mNumNotes > 0 ? mNotes[mNumNotes - 1].mModulation : mLastModulation; }

   struct HeldNote
   {
      int mPitch{ 0 };
      float mVelocity{ 0 };
      ModulationParameters mModulation;
   };
   static constexpr int kMaxNotes = 128;
   HeldNote mNotes[kMaxNotes];
   int mNumNotes{ 0 };
   int mLastPitch{ 60 };
   float mLastVelocity{ 0 };
   ModulationParameters mLastModulation;
};

void DrawEurorackOutputLabel(PatchCableSource* cable, const char* label, float x, float y);

//clock sources for modules with clock inputs: off, external pulses, or synced to the transport
enum EurorackClockSource
{
   kEurorackClock_None = -1,
   kEurorackClock_Pulses = -2
};
void AddEurorackClockLabels(DropdownList* list, bool includePulses, const char* noneLabel = "off");

//fills a buffer with a square wave clock (1 for the first half of each interval) synced to the transport
void FillTransportClock(float* buffer, int bufferSize, double startTime, NoteInterval interval);

//converts a gate signal (rendered at the host rate and resampled) into gate flags
inline uint8_t ToGateFlags(uint8_t previousFlags, float gateSignal)
{
   bool high = gateSignal > .5f;
   bool previousHigh = previousFlags & 1;
   if (high)
      return previousHigh ? 1 : 3;
   else
      return previousHigh ? 4 : 0;
}
