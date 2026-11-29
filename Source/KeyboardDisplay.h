/**
    bespoke synth, a software modular synthesizer
    Copyright (C) 2021 Ryan Challinor (contact: awwbees@gmail.com)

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
//
//  KeyboardDisplay.h
//  Bespoke
//
//  Created by Ryan Challinor on 5/12/16.
//  Tweaked by ArkyonVeil on April/2024
//

#pragma once

#include "IDrawableModule.h"
#include "NoteEffectBase.h"
#include "ITouchListener.h"
#include "DropdownList.h"
#include "Checkbox.h"
#include <unordered_map>

class KeyboardDisplay : public IDrawableModule, public NoteEffectBase, public IKeyboardFocusListener, public ITouchListener, public IDropdownListener
{
public:
   KeyboardDisplay();
   ~KeyboardDisplay();
   static IDrawableModule* Create() { return new KeyboardDisplay(); }
   static bool AcceptsAudio() { return false; }
   static bool AcceptsNotes() { return true; }
   static bool AcceptsPulses() { return false; }

   void CreateUIControls() override;

   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //INoteReceiver
   void PlayNote(NoteMessage note) override;

   void MouseReleased() override;
   void KeyReleased(int key) override;

   //IKeyboardFocusListener
   void OnKeyPressed(int key, bool isRepeat) override;
   bool ShouldConsumeKey(int key) override;
   bool CanTakeFocus() override { return mAllowHoverTypingInput; }

   //ITouchListener
   bool WantsTouch(float x, float y) override;
   void TouchPressed(int touchId, float x, float y) override;
   void TouchMoved(int touchId, float x, float y) override;
   void TouchReleased(int touchId) override;

   void CheckboxUpdated(Checkbox* checkbox, double time) override;
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override;

   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;
   void SaveState(FileStreamOut& out) override;
   void LoadState(FileStreamIn& in, int rev) override;
   int GetModuleSaveStateRev() const override { return 4; }

   bool IsEnabled() const override { return mEnabled; }

   enum class LabelMode
   {
      None,
      Octaves, //the C of each octave
      Roots, //the root of the current scale
      All
   };

   struct KeyboardDrawOptions
   {
      float mWidth{ 300 };
      float mHeight{ 100 };
      int mNumOctaves{ 3 };
      int mRootOctave{ 3 };
      LabelMode mLabelMode{ LabelMode::Octaves };
      bool mShowScale{ false };
      bool mEnabled{ true };
   };

   static void DrawKeyboard(int x, int y, const KeyboardDrawOptions& options, std::array<double, 128>* lastOnTimes = nullptr, std::array<double, 128>* lastOffTimes = nullptr);
   static ofRectangle GetKeyboardKeyRect(int pitch, bool& isBlackKey, const KeyboardDrawOptions& options);

private:
   //IDrawableModule
   void DrawModule() override;
   void OnClicked(float x, float y, bool right) override;
   bool MouseMoved(float x, float y) override;
   bool IsResizable() const override { return true; }
   ofVec2f GetMinimumDimensions() override;
   void UpdateDrawOptions();
   float GetKeyboardYOffset() const { return mHideControls ? 0 : mControlsHeight; }
   void UpdateControlsVisibility();
   void ClampOctaveRange();
   void ReleaseLatchedPitches();
   int GetPitchAt(float x, float y, int& velocity);
   bool IsPitchSounding(int pitch) const { return mLatchedPitches[pitch] || IsPitchHeld(pitch); }
   void PressKey(int pressId, float x, float y);
   void ReleaseKey(int pressId);
   void SlideKey(int pressId, float x, float y);
   bool IsPitchHeld(int pitch) const;

   static constexpr int kMousePressId = -1; //touch ids are >= 0

   static void SetPitchColor(int pitch, const KeyboardDrawOptions& options);
   static std::string GetKeyLabel(int pitch, LabelMode mode);

   enum class LatchMode
   {
      Off,
      Mono,
      Poly
   };

   enum class VelocityMode
   {
      Fixed,
      ClickHeight
   };

   int mRootOctave{ 3 };
   DropdownList* mRootOctaveSelector{ nullptr };
   int mNumOctaves{ 3 };
   DropdownList* mNumOctavesSelector{ nullptr };
   LatchMode mLatchMode{ LatchMode::Off };
   DropdownList* mLatchModeSelector{ nullptr };
   bool mSlide{ false };
   Checkbox* mSlideCheckbox{ nullptr };
   Checkbox* mShowScaleCheckbox{ nullptr };
   VelocityMode mVelocityMode{ VelocityMode::Fixed };
   DropdownList* mVelocityModeSelector{ nullptr };
   std::array<IUIControl*, 6> mControls{}; //the row of controls above the keyboard
   bool mHideControls{ false };
   float mControlsHeight{ 0 };
   std::unordered_map<int, int> mHeldPitches{}; //press id (a touch, or the mouse) -> pitch it's holding down
   std::array<bool, 128> mLatchedPitches{};
   bool mAllowHoverTypingInput{ true };
   bool mShowScale{ false };
   LabelMode mLabelMode{ LabelMode::Octaves };
   std::array<double, 128> mLastOnTime{};
   std::array<double, 128> mLastOffTime{};
   std::unordered_map<int, int> mKeyPressRegister{};
   KeyboardDrawOptions mDrawOptions;
};
