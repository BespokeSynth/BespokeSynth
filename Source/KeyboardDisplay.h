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
#include "ModulationChain.h"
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

   enum class Layout
   {
      Keyboard,
      Linear, //like a piano, but every key is the same size
      Scale, //one key per scale note
      ScaleGrid, //one key per scale note, an octave per row
      Fourths, //chromatic grid, rows go up a fourth
      FourthsScale, //scale grid, rows go up a fourth
      Harpejji, //strings a whole step apart, with semitone frets going up each string
      WickiHayden, //hex layouts from here on
      WickiHaydenScale,
      HarmonicTable,
      HarmonicTableScale,
      Janko,
      Accordion
   };

   struct Key
   {
      int mPitch{ 0 }; //can be outside of midi's range, those keys draw empty
      ofRectangle mRect; //the bounds, for hex keys
      bool mIsHex{ false }; //a pointy-topped hexagon filling mRect
      float mVelocityMinY{ 0 }; //for velocity from click height
      float mVelocityMaxY{ 0 };
      bool Contains(float x, float y) const;
   };

   struct KeyboardDrawOptions
   {
      Layout mLayout{ Layout::Keyboard };
      float mWidth{ 300 };
      float mHeight{ 100 };
      int mNumOctaves{ 3 };
      int mRootOctave{ 3 };
      LabelMode mLabelMode{ LabelMode::All };
      bool mShowScale{ false };
      bool mEnabled{ true };
   };

   static void DrawKeyboard(int x, int y, const KeyboardDrawOptions& options, std::array<double, 128>* lastOnTimes = nullptr, std::array<double, 128>* lastOffTimes = nullptr);
   static ofRectangle GetKeyboardKeyRect(int pitch, bool& isBlackKey, const KeyboardDrawOptions& options); //for Layout::Keyboard
   static void GetKeys(const KeyboardDrawOptions& options, std::vector<Key>& keys); //in drawing order, so later keys are on top

private:
   //IDrawableModule
   void DrawModule() override;
   void Poll() override;
   void OnClicked(float x, float y, bool right) override;
   bool MouseMoved(float x, float y) override;
   bool IsResizable() const override { return true; }
   void UpdateDrawOptions();
   float GetKeyboardYOffset() const { return mHideControls ? 0 : mControlsHeight; }
   void UpdateControlsVisibility();
   void ClampOctaveRange();
   void ReleaseLatchedPitches();
   int GetPitchAt(float x, float y, int& velocity);
   const Key* GetKeyAt(float x, float y); //the topmost key, or null. y is relative to the keyboard
   bool IsPitchSounding(int pitch) const { return mLatchedPitches[pitch] || IsPitchHeld(pitch); }
   void PressKey(int pressId, float x, float y);
   void StartPress(int pressId, float x, float y, int velocityOverride);
   void ResolvePendingPress(int pressId, bool force);
   void ResolvePendingPresses(bool force);
   void UpdateImpactListening();
   void ReleaseKey(int pressId);
   void SlideKey(int pressId, float x, float y);
   bool IsPitchHeld(int pitch) const;
   void SendKeyNote(double time, int pitch, int velocity, int pressId);
   void UpdateExpression(int pressId);
   void DrawDrags();

   static constexpr int kMousePressId = -1; //touch ids are >= 0
   static constexpr float kDragDeadZone = 8; //how far an expression drag goes before it bends or modulates, the size of the cross drawn at its start

   static void SetPitchColor(int pitch, const KeyboardDrawOptions& options);
   static void DrawKeyShape(const Key& key);
   static void GetGridKeys(const KeyboardDrawOptions& options, int columnStep, int rowStep, bool hex, bool inScaleTones, std::vector<Key>& keys);
   static std::string GetKeyLabel(int pitch, LabelMode mode);

   enum class LatchMode
   {
      Off,
      Mono,
      Poly
   };

   enum class DragMode
   {
      None,
      NewNote, //moves the note to the key the press is dragged onto
      Expression //bends the note's pitch with horizontal drags, and raises its modulation with upward drags
   };

   enum class VelocityMode
   {
      Fixed,
      ClickHeight,
      TouchSize,
      Accelerometer
   };

   Layout mLayout{ Layout::Keyboard };
   DropdownList* mLayoutSelector{ nullptr };
   int mRootOctave{ 3 };
   DropdownList* mRootOctaveSelector{ nullptr };
   int mNumOctaves{ 2 };
   DropdownList* mNumOctavesSelector{ nullptr };
   LatchMode mLatchMode{ LatchMode::Off };
   DropdownList* mLatchModeSelector{ nullptr };
   DragMode mDragMode{ DragMode::None };
   DropdownList* mDragModeSelector{ nullptr };
   Checkbox* mShowScaleCheckbox{ nullptr };
   VelocityMode mVelocityMode{ VelocityMode::Fixed };
   DropdownList* mVelocityModeSelector{ nullptr };
   bool mTouchPressure{ false };
   Checkbox* mTouchPressureCheckbox{ nullptr };
   std::array<IUIControl*, 8> mControls{}; //the row of controls above the keyboard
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
   std::vector<Key> mKeys; //reused for hit testing
   struct Drag
   {
      ofVec2f mOrigin; //where the press started
      ofVec2f mPosition;
      float mSemitonesPerPixel{ 0 }; //so dragging across the keys bends to roughly the keys you pass
      float mModulationRange{ 0 }; //how far up to drag for full modulation
   };
   std::unordered_map<int, Drag> mDrags{}; //press id -> its drag, for expression
   Modulations mModulation{ false }; //per voice, for expression and touch pressure
   std::array<int, 128> mPitchVoices{}; //the voice each sounding pitch was sent with, for touch pressure. -1 for none
   int mNextVoice{ 0 };
   std::array<float, kNumVoices> mPressureTargets{};
   float mPressureSmoothing{ 150 }; //ms to glide between pressures, since touch sizes change in coarse steps
   std::unordered_map<int, ofVec2f> mPendingPresses{}; //touches waiting for the accelerometer to tell how hard they landed -> where they are
   std::unordered_map<int, int> mPressVelocities{}; //so slides keep the velocity their press landed with
   bool mListeningForImpacts{ false };
   float mImpactMin{ .05f }; //jolts in g, see TouchSensing::GetImpact
   float mImpactMax{ .15f };
};
