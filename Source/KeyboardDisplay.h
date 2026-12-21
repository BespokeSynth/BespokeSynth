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
#include "ClickButton.h"
#include "Slider.h"
#include "TextEntry.h"
#include "ModulationChain.h"
#include <unordered_map>

class KeyboardDisplay;
class NoteDisplayFeedback;

//a popup that shows some of keyboarddisplay's controls. the controls still belong to the keyboarddisplay (so they save
//and load with it), and keep positions relative to it. this sits over them, draws them, and passes them its mouse input
class KeyboardDisplayBehaviorPopup : public IDrawableModule
{
public:
   void Open(KeyboardDisplay* owner);
   bool HasTitleBar() const override { return false; }
   void GetDimensions(float& width, float& height) override;
   bool IsSaveable() override { return false; }
   IDrawableModule* GetControlsOwner() override;

   void MouseReleased() override;

private:
   void DrawModule() override;
   void OnClicked(float x, float y, bool right) override;
   bool MouseMoved(float x, float y) override;

   KeyboardDisplay* mOwner{ nullptr };
};

class KeyboardDisplay : public IDrawableModule, public NoteEffectBase, public IKeyboardFocusListener, public ITouchListener, public IDropdownListener, public IButtonListener, public IFloatSliderListener, public ITextEntryListener
{
   friend class KeyboardDisplayBehaviorPopup;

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
   void ButtonClicked(ClickButton* button, double time) override;
   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override {}
   void TextEntryComplete(TextEntry* entry) override {}

   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SaveLayout(ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;
   void SaveState(FileStreamOut& out) override;
   void LoadState(FileStreamIn& in, int rev) override;
   static constexpr int kModuleSaveStateRev = 4;
   int GetModuleSaveStateRev() const override { return kModuleSaveStateRev; }

   bool IsEnabled() const override { return mEnabled; }

   void SetNoteDisplayFeedback(NoteDisplayFeedback* feedback);

   enum class ColorMode
   {
      None, //every key the same color
      BlackWhite, //like a piano's black and white keys
      Scale //roots, pentatonic notes and the rest of the scale stand out
   };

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
      FourthsGrid, //chromatic grid, rows go up a fourth
      FourthsScaleGrid, //scale grid, rows go up a fourth
      Harpejji, //strings a whole step apart, with semitone frets going up each string
      WickiHayden, //hex layouts from here on
      WickiHaydenScale,
      HarmonicTable,
      HarmonicTableScale,
      Janko,
      Accordion,
      FifthsGrid, //chromatic grid, rows go up a fifth
      TritoneGrid, //chromatic grid, rows go up a tritone
      Gerhard, //flat-topped hexes, semitones up each column
      GerhardScale,
      GerhardVertical, //the gerhard layout turned so semitones go across
      GerhardVerticalScale,
      Beeboard,
      BeeboardScale
   };

   enum class KeyShape
   {
      Rect,
      PointyHex, //a pointy-topped hexagon filling mRect
      FlatHex //a flat-topped hexagon filling mRect
   };

   struct Key
   {
      int mPitch{ 0 }; //can be outside of midi's range, those keys draw empty
      ofRectangle mRect; //the bounds, for hex keys
      KeyShape mShape{ KeyShape::Rect };
      float mVelocityMinY{ 0 }; //for velocity from click height
      float mVelocityMaxY{ 0 };
      bool Contains(float x, float y) const;
      float GetDistanceFromCenter(float x, float y) const; //0 at the center, 1 at the edge of the shape
   };

   struct KeyboardDrawOptions
   {
      Layout mLayout{ Layout::Keyboard };
      float mWidth{ 300 };
      float mHeight{ 100 };
      int mNumOctaves{ 3 };
      int mRootOctave{ 3 };
      int mPitchOffset{ 0 }; //semitones from the root octave to the first key. scale layouts start on the next scale note from there
      LabelMode mLabelMode{ LabelMode::All };
      ColorMode mColorMode{ ColorMode::BlackWhite };
      bool mEnabled{ true };
   };

   static void DrawKeyboard(int x, int y, const KeyboardDrawOptions& options, std::array<double, 128>* lastOnTimes = nullptr, std::array<double, 128>* lastOffTimes = nullptr);
   static ofRectangle GetKeyboardKeyRect(int pitch, bool& isBlackKey, const KeyboardDrawOptions& options); //for Layout::Keyboard
   static Key GetHighlight(const Key& key, const KeyboardDrawOptions& options);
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
   bool IsBehaviorPopupOpen() const;
   void UpdateBehaviorControlsVisibility();
   void LayoutBehaviorControls(); //stacks the popup's controls, which changes with which ones are showing
   void DrawBehaviorHeaders();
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
   bool SlideToKey(int pressId, float x, float y);
   bool GlideToKey(int pressId, float x, float y);
   void StartGlide(int pressId, float carry);
   bool IsGliding() const { return mDragMode == DragMode::GlideToHorizontal || mDragMode == DragMode::GlideToAll; }
   void StopGlide(int pressId);
   void StartDrag(int pressId, float x, float y);
   bool IsPitchHeld(int pitch) const;
   void SendKeyNote(double time, int pitch, int velocity, int pressId);
   void UpdateExpression(int pressId);
   static float ApplyDragDeadZone(float distance);
   bool IsExpressionDragging() const;
   bool IsMPE() const;
   struct Drag;
   ofVec2f GetDragOffset(const Drag& drag) const; //how far a drag has moved, along the axes that have expression on
   float GetDragBend(const Drag& drag) const; //semitones a drag bends its note by
   float GetSemitonesPerPixel(const Key& key) const;
   static float GetModulationRange(const Key& key);
   void DrawDrags();
   void DrawInputExpression();
   void DrawDrag(ofVec2f origin, ofVec2f offset, float radius);
   void OutputNote(NoteMessage note);

   static constexpr int kMousePressId = -1; //touch ids are >= 0
   static constexpr float kDragDeadZone = 8; //how far an expression drag goes before it bends or modulates, the size of the cross drawn at its start

   static void SetPitchColor(int pitch, const KeyboardDrawOptions& options);
   static void DrawKeyShape(const Key& key);
   static void GetGridKeys(const KeyboardDrawOptions& options, int columnStep, int rowStep, KeyShape shape, bool inScaleTones, std::vector<Key>& keys);
   static int GetScaleStartTone(const KeyboardDrawOptions& options, int& rootKey);
   static std::string GetKeyLabel(int pitch, LabelMode mode);

   enum class LatchMode
   {
      Off,
      Mono,
      Poly
   };

   enum class DragMode
   {
      Stay, //notes stay on their key
      Horizontal, //moves the note to the key it's dragged onto in the same row
      All, //moves the note to the key it's dragged onto
      GlideToHorizontal, //bends the note to the pitch of the key it's dragged onto in the same row
      GlideToAll //bends the note to the pitch of the key it's dragged onto
   };

   enum class OffOn
   {
      Off,
      On
   };

   enum class ModWheelMode
   {
      Off,
      Up, //from dragging up
      Down, //from dragging down
      Bipolar //from dragging up or down
   };

   enum class VelocityMode
   {
      Fixed,
      ClickHeight,
      TouchSize,
      Accelerometer,
      Center
   };

   Layout mLayout{ Layout::Keyboard };
   DropdownList* mLayoutSelector{ nullptr };
   int mRootOctave{ 3 };
   DropdownList* mRootOctaveSelector{ nullptr };
   int mPitchOffset{ 0 };
   TextEntry* mPitchOffsetEntry{ nullptr };
   int mNumOctaves{ 2 };
   DropdownList* mNumOctavesSelector{ nullptr };
   DropdownList* mColorModeSelector{ nullptr };
   ClickButton* mBehaviorButton{ nullptr };
   std::array<IUIControl*, 6> mControls{}; //the row of controls above the keyboard

   //in the behavior popup
   LatchMode mLatchMode{ LatchMode::Off };
   DropdownList* mLatchModeSelector{ nullptr };
   VelocityMode mVelocityMode{ VelocityMode::Fixed };
   DropdownList* mVelocityModeSelector{ nullptr };
   DragMode mDragMode{ DragMode::Stay };
   DropdownList* mDragModeSelector{ nullptr };
   float mGlideTime{ 50 }; //ms
   FloatSlider* mGlideTimeSlider{ nullptr };
   OffOn mPitchBendMode{ OffOn::Off };
   DropdownList* mPitchBendSelector{ nullptr };
   ModWheelMode mModWheelMode{ ModWheelMode::Off };
   DropdownList* mModWheelSelector{ nullptr };
   OffOn mPressureMode{ OffOn::Off };
   DropdownList* mPressureSelector{ nullptr };
   std::vector<IUIControl*> mBehaviorControls;
   ofRectangle mBehaviorArea; //where the behavior popup sits, relative to this module
   float mMPEHeaderY{ 0 };
   KeyboardDisplayBehaviorPopup mBehaviorPopup;
   bool mBehaviorPopupWasOpen{ false }; //as of the last poll

   NoteDisplayFeedback* mNoteDisplayFeedback{ nullptr }; //when set, lights its notes instead of ours
   bool mHideControls{ false };
   float mControlsHeight{ 0 };
   std::unordered_map<int, int> mHeldPitches{}; //press id (a touch, or the mouse) -> pitch it's holding down
   std::array<bool, 128> mLatchedPitches{};
   bool mAllowHoverTypingInput{ true };
   ColorMode mColorMode{ ColorMode::BlackWhite };
   LabelMode mLabelMode{ LabelMode::Octaves };
   std::array<double, 128> mLastOnTime{};
   std::array<double, 128> mLastOffTime{};
   std::unordered_map<int, int> mKeyPressRegister{};
   KeyboardDrawOptions mDrawOptions;
   std::vector<Key> mKeys; //reused for hit testing
   struct Drag
   {
      ofVec2f mOrigin; //where the press started. x moves to where expression restarts when it slides to a new key; y stays, so horizontal drags keep to its row
      ofVec2f mPosition;
      float mSemitonesPerPixel{ 0 }; //so dragging across the keys bends to roughly the keys you pass
      float mModulationRange{ 0 }; //how far to drag for full modulation
   };
   std::unordered_map<int, Drag> mDrags{}; //press id -> its drag
   Modulations mModulation{ false }; //per voice, for MPE. pitch bends here are from gliding
   Modulations mDragBends{ false }; //pitch bends from dragging, added onto mModulation's
   std::array<int, 128> mPitchVoices{}; //the voice each sounding pitch was sent with, for MPE. -1 for none
   std::array<ModulationParameters, 128> mInputModulation{}; //the expression of each MPE note coming in, to draw like a drag. no pitch bend chain for none
   int mNextVoice{ 0 };
   std::array<float, kNumVoices> mPressureTargets{};
   float mPressureSmoothing{ 150 }; //ms to glide between pressures, since touch sizes change in coarse steps
   std::unordered_map<int, ofVec2f> mPendingPresses{}; //touches waiting for the accelerometer to tell how hard they landed -> where they are
   std::unordered_map<int, int> mPressVelocities{}; //so slides keep the velocity their press landed with
   std::unordered_map<int, int> mGlidePitches{}; //press id -> the key its note is bending to, for the glide to modes
   bool mListeningForImpacts{ false };
   float mImpactMin{ .05f }; //jolts in g, see TouchSensing::GetImpact
   float mImpactMax{ .15f };
};
