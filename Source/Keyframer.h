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

    Keyframer.h
    Created: 12 Oct 2026

    four-channel keyframe interpolator (and four-phase lfo), built on the open
    source "frames" firmware code by Emilie Gillet (MIT license, see
    libs/eurorack/README.md)

  ==============================================================================
*/

#pragma once

#include "IDrawableModule.h"
#include "IAudioPoller.h"
#include "IPulseReceiver.h"
#include "Slider.h"
#include "Checkbox.h"
#include "DropdownList.h"
#include "ClickButton.h"
#include "EurorackUtils.h"

#include <array>
#include <memory>
#include <vector>

namespace frames
{
   class Keyframer;
   class PolyLfo;
}

class Keyframer : public IDrawableModule, public IAudioPoller, public IPulseReceiver, public IPulseSource, public IFloatSliderListener, public IDropdownListener, public IButtonListener
{
public:
   Keyframer();
   virtual ~Keyframer();
   static IDrawableModule* Create() { return new Keyframer(); }
   static bool AcceptsAudio() { return false; }
   static bool AcceptsNotes() { return false; }
   static bool AcceptsPulses() { return true; }

   void Init() override;
   void CreateUIControls() override;

   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //IAudioPoller
   void OnTransportAdvanced(float amount) override;

   //IPulseReceiver
   void OnPulse(double time, float velocity, int flags) override;

   void PostRepatch(PatchCableSource* cableSource, bool fromUserClick) override;

   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override;
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override {}
   void ButtonClicked(ClickButton* button, double time) override;

   void SaveState(FileStreamOut& out) override;
   void LoadState(FileStreamIn& in, int rev) override;
   int GetModuleSaveStateRev() const override { return 0; }

   bool IsEnabled() const override { return mEnabled; }

private:
   static constexpr int kNumChannels = 4;

   enum Mode
   {
      kMode_Keyframer,
      kMode_Sequencer,
      kMode_PolyLFO
   };

   struct Channel
   {
      float mValue{ 0 };
      int mEasing{ 1 };
      float mResponse{ 0 };
      FloatSlider* mValueSlider{ nullptr };
      DropdownList* mEasingSelector{ nullptr };
      FloatSlider* mResponseSlider{ nullptr };
      EurorackModulatorOutput mOutput;
      std::vector<float> mOutputBuffer;
   };

   //IDrawableModule
   void DrawModule() override;

   uint16_t GetTimestamp() const;
   int FindKeyframeAtPlayhead() const;
   float ApplyResponse(float level, float response) const;
   void RenderPolyLFOBlock(float* const* output, int blockSize);

   std::unique_ptr<frames::Keyframer> mKeyframer;
   std::unique_ptr<frames::PolyLfo> mPolyLFO;
   EurorackBlockProcessor mPolyLFOProcessor;
   std::array<Channel, kNumChannels> mChannels;
   PatchCableSource* mTriggerCable{ nullptr };
   EurorackEventQueue mEvents;
   std::vector<EurorackEvent> mEventScratch;
   int mPreviousPosition{ -2 };
   int mPreviousNearestKeyframe{ -2 };
   bool mCanFireTrigger{ false };
   int mSequencerStep{ 0 };

   float mFrame{ 0 };
   int mMode{ kMode_Keyframer };
   FloatSlider* mFrameSlider{ nullptr };
   DropdownList* mModeSelector{ nullptr };
   ClickButton* mAddButton{ nullptr };
   ClickButton* mRemoveButton{ nullptr };
   ClickButton* mClearButton{ nullptr };
};
