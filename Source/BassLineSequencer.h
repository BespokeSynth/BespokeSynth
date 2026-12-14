/**
    bespoke synth, a software modular synthesizer
    Copyright (C) 2025 Ryan Challinor (contact: awwbees@gmail.com)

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
//  BassLineSequencer.h
//  BespokeSynth
//
//  Created by Ryan Challinor on 1/15/25.
//
//

#pragma once

#include "ClickButton.h"
#include "IDrawableModule.h"
#include "INoteReceiver.h"
#include "INoteSource.h"
#include "IPulseReceiver.h"
#include "Slider.h"
#include "IDrivableSequencer.h"
#include "UIGrid.h"
#include "Scale.h"
#include "NoteStepSequencer.h"

class BassLineSequencer : public IDrawableModule, public IButtonListener, public IDropdownListener, public IIntSliderListener, public ITimeListener, public IPulseReceiver, public INoteSource, public INoteReceiver, public IDrivableSequencer, public UIGridListener, public IFloatSliderListener, public IScaleListener
{
public:
   BassLineSequencer();
   virtual ~BassLineSequencer();
   static IDrawableModule* Create() { return new BassLineSequencer(); }
   static bool AcceptsAudio() { return false; }
   static bool AcceptsNotes() { return true; }
   static bool AcceptsPulses() { return true; }

   void CreateUIControls() override;
   void Init() override;
   bool IsResizable() const override { return true; }
   void Resize(float w, float h) override;

   void SetStep(int step, int tone, StepVelocityType velocity, bool tie);

   //IDrawableModule
   void SetEnabled(bool enabled) override { mEnabled = enabled; }

   //ITimeListener
   void OnTimeEvent(double time) override;

   //IScaleListener
   void OnScaleChanged() override;

   //IPulseReceiver
   void OnPulse(double time, float velocity, int flags) override;

   //INoteReceiver
   void PlayNote(NoteMessage note) override;
   void SendCC(int control, int value, int voiceIdx = -1) override {}

   //IDrivableSequencer
   bool HasExternalPulseSource() const override { return mHasExternalPulseSource; }
   void ResetExternalPulseSource() override { mHasExternalPulseSource = false; }

   //UIGridListener
   void GridUpdated(UIGrid* grid, int col, int row, float value, float oldValue) override;

   void ButtonClicked(ClickButton* button, double time) override;
   void DropdownUpdated(DropdownList* list, int oldVal, double time) override;
   void IntSliderUpdated(IntSlider* slider, int oldVal, double time) override;
   void FloatSliderUpdated(FloatSlider* slider, float oldVal, double time) override;
   void CheckboxUpdated(Checkbox* checkbox, double time) override;

   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;
   void SaveState(FileStreamOut& out) override;
   void LoadState(FileStreamIn& in, int rev) override;
   bool ShouldSerializeForSnapshot() const override { return true; }
   void SaveSnapshotData(FileStreamOut& out, int snapshotIndex) override;
   void LoadSnapshotData(FileStreamIn& in, int snapshotIndex) override;
   static constexpr int kModuleSaveStateRev = 1;
   int GetModuleSaveStateRev() const override { return kModuleSaveStateRev; }

   bool IsEnabled() const override { return mEnabled; }

private:
   //IDrawableModule
   void DrawModule() override;
   void OnClicked(float x, float y, bool right) override;
   void MouseReleased() override;
   bool MouseMoved(float x, float y) override;
   void KeyPressed(int key, bool isRepeat) override;

   void StepBy(double time, float velocity, int flags);
   void ResetStep();
   void UpdateStepControls();
   void UpdateEditStepControl();
   void OnEditStepUpdated();
   ofVec2f GetNoteDrawPos(int stepIdx, float displayWidth, float displayHeight, float lineWidth, bool end);
   void UpdatePitchLabels();
   void BuildPitchLabels();
   int GetPageCount() const { return (int)ceil((float)mLength / mNumVisibleStepControls); }
   float GetDisplayWidth() const { return mWidth - 6; }
   float GetDisplayHeight() const { return mHeight - 102; }
   void SaveSequenceData(FileStreamOut& out);
   void LoadSequenceData(FileStreamIn& in);

   static const int kMaxSteps = 128;
   static const int kMaxStepControls = 16;
   static const int kEditStepControlIndex = kMaxStepControls;
   static constexpr float kDisplayX = 3;
   static constexpr float kMouseClickAccentPortion = .2f;
   static constexpr float kMouseClickTiePortion = .2f;

   struct Step
   {
      Step() {}

      int mTone{ 0 };
      float mVelocity{ 0 };
      bool mTie{ false };
   };

   struct StepControl
   {
      void Move(float x, float y);

      float xPos{ 0 };
      float yPos{ 0 };
      float xMax{ 0 };
      float yMax{ 0 };

      int mTone{ 8 };
      float mVelocity{ 0 };
      bool mTie{ false };

      UIGrid* mGridSquare{ nullptr };
      DropdownList* mToneDropdown{ nullptr };
      Checkbox* mTieCheckbox{ nullptr };
   };

   enum class GlideMode
   {
      PitchBend,
      Legato,
      SlideCC
   };

   enum class StepEditAction
   {
      None,
      SetPitch,
      AdjustAccent,
      ToggleTie
   };

   std::array<Step, kMaxSteps> mSteps;
   std::array<StepControl, kMaxStepControls + 1> mStepControls;
   float mMinWidth{ 0 }, mMinHeight{ 0 };
   bool mHasExternalPulseSource{ false };
   TransportListenerInfo* mTransportListenerInfo{ nullptr };

   float mNoteDisplayY{ 0 };
   int mStepIdx{ 0 };
   int mPlayingPitch{ -1 };
   int mLastVelocity{ 0 };
   bool mLastWasTied{ false };
   int mNoteRange{ 22 };
   int mNumVisibleStepControls{ 16 };
   int mHighlightDisplayStepIdx{ -1 };
   int mHighlightStepControlIdx{ -1 };
   float mHoverStepIdx{ -1 };
   bool mMouseDown{ false };
   ofVec2f mMouseHoverPos{};
   double mMouseClickedTime{ 0 };
   int mStepToEraseOnMouseRelease{ -1 };
   int mHeldInputPitch{ -1 };
   int mWriteNewNotePitch{ -1 };
   float mLastInputVelocity{ 0.0f };
   StepEditAction mHoverEditAction{ StepEditAction::None };

   NoteInterval mInterval{ NoteInterval::kInterval_16n };
   DropdownList* mIntervalSelector{ nullptr };
   int mLength{ 32 };
   IntSlider* mLengthSlider{ nullptr };
   int mOctave{ 1 };
   IntSlider* mOctaveSlider{ nullptr };
   NoteStepSequencer::NoteMode mNoteMode{ NoteStepSequencer::NoteMode::Scale };
   DropdownList* mNoteModeSelector{ nullptr };
   float mGlideTime{ 35 };
   FloatSlider* mGlideSlider{ nullptr };
   ClickButton* mClearButton{ nullptr };
   ClickButton* mShiftLeftButton{ nullptr };
   ClickButton* mShiftRightButton{ nullptr };
   ClickButton* mRandomizeButton{ nullptr };
   float mRandomDensity{ 0.65f };
   FloatSlider* mRandomDensitySlider{ nullptr };
   int mRandomVariety{ 7 };
   IntSlider* mRandomVarietySlider{ nullptr };
   float mRandomAccents{ 0.25f };
   FloatSlider* mRandomAccentsSlider{ nullptr };
   float mRandomTies{ 0.3f };
   FloatSlider* mRandomTiesSlider{ nullptr };
   int mEditPage{ 0 };
   IntSlider* mEditPageSlider{ nullptr };
   int mEditStepControl{ -1 };
   IntSlider* mEditStepControlSlider{ nullptr };
   GlideMode mGlideMode{ GlideMode::PitchBend };
   DropdownList* mGlideModeSelector{ nullptr };

   ModulationParameters mModulation{};
   ModulationChain mPitchBend{ ModulationParameters::kDefaultPitchBend };
};
