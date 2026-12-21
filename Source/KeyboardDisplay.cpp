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
//  KeyboardDisplay.cpp
//  Bespoke
//
//  Created by Ryan Challinor on 5/12/16.
//  Tweaked by ArkyonVeil on April/2024
//

#include "KeyboardDisplay.h"
#include "SynthGlobals.h"
#include "Scale.h"
#include "ModuleContainer.h"
#include "FileStream.h"
#include "QwertyToPitchMapping.h"
#include "ModularSynth.h"
#include "UIControlMacros.h"
#include "TouchSensing.h"
#include "NoteDisplayFeedback.h"
#include "FillSaveDropdown.h"

namespace
{
   int TouchAmountToVelocity(float amount)
   {
      return (int)ofLerp(60, 127, amount);
   }

   const int kMaxOctave = 10; //octaves past this are above midi's range. the keyboard can extend past it, those keys draw empty

   bool IsBlackKey(int pitch)
   {
      pitch %= 12;
      return pitch == 1 || pitch == 3 || pitch == 6 || pitch == 8 || pitch == 10;
   }
}

KeyboardDisplay::KeyboardDisplay()
: IDrawableModule(500, 150)
{
   for (int i = 0; i < 128; ++i)
   {
      mLastOnTime[i] = 0;
      mLastOffTime[i] = 0;
   }
   mPitchVoices.fill(-1);
   for (int i = 0; i < kNumVoices; ++i) //a note's bend is its glide plus its drag, so a press can wobble while it glides
      mModulation.GetPitchBend(i)->SetSidechain(mDragBends.GetPitchBend(i));

   mBehaviorPopup.SetName("behavior");
   mBehaviorPopup.SetTypeName("keyboarddisplaybehavior", kModuleCategory_Other);

   if (TheSynth != nullptr)
      TheSynth->AddTouchListener(this);
}

KeyboardDisplay::~KeyboardDisplay()
{
   while (IsBehaviorPopupOpen())
      TheSynth->PopModalFocusItem();
   if (mListeningForImpacts)
      TouchSensing::RemoveImpactListener(this);
   if (TheSynth != nullptr)
      TheSynth->RemoveTouchListener(this);
}

void KeyboardDisplay::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK0();
   DROPDOWN(mLayoutSelector, "layout", (int*)&mLayout, 125);
   UIBLOCK_SHIFTRIGHT();
   UIBLOCK_SHIFTX(5);
   DROPDOWN(mRootOctaveSelector, "octave", &mRootOctave, 40);
   mRootOctaveSelector->DrawLabel(true);
   UIBLOCK_SHIFTRIGHT();
   TEXTENTRY_NUM(mPitchOffsetEntry, "offset", 3, &mPitchOffset, -48, 48);
   mPitchOffsetEntry->DrawLabel(true);
   UIBLOCK_SHIFTRIGHT();
   DROPDOWN(mNumOctavesSelector, "range", &mNumOctaves, 30);
   mNumOctavesSelector->DrawLabel(true);
   UIBLOCK_SHIFTRIGHT();
   UIBLOCK_SHIFTX(5);
   DROPDOWN(mColorModeSelector, "color mode", (int*)&mColorMode, 82);
   mColorModeSelector->DrawLabel(true);
   UIBLOCK_SHIFTRIGHT();
   UIBLOCK_SHIFTX(5);
   BUTTON(mBehaviorButton, "behavior");
   ENDUIBLOCK1(mControlsHeight);

   mWidth = mBehaviorButton->GetRect(K(local)).getMaxX() + 3;

   //the behavior popup's controls, in a column under the behavior button
   ofRectangle buttonRect = mBehaviorButton->GetRect(K(local));
   mBehaviorArea.x = buttonRect.x;
   mBehaviorArea.y = buttonRect.getMaxY() + 2;
   UIBLOCK(mBehaviorArea.x + 3, mBehaviorArea.y + 3);
   DROPDOWN(mLatchModeSelector, "latch", (int*)&mLatchMode, 50);
   DROPDOWN(mVelocityModeSelector, "velocity", (int*)&mVelocityMode, 90);
   DROPDOWN(mDragModeSelector, "drag", (int*)&mDragMode, 115);
   FLOATSLIDER(mGlideTimeSlider, "glide time", &mGlideTime, 0, 500);
   DROPDOWN(mPitchBendSelector, "pitchbend", (int*)&mPitchBendMode, 40);
   DROPDOWN(mModWheelSelector, "modwheel", (int*)&mModWheelMode, 60);
   DROPDOWN(mPressureSelector, "pressure", (int*)&mPressureMode, 40);
   ENDUIBLOCK0();

   mGlideTimeSlider->SetMode(FloatSlider::kSquare);

   mColorModeSelector->AddLabel("none", (int)ColorMode::None);
   mColorModeSelector->AddLabel("black/white", (int)ColorMode::BlackWhite);
   mColorModeSelector->AddLabel("scale", (int)ColorMode::Scale);

   mLayoutSelector->AddLabel("keyboard", (int)Layout::Keyboard);
   mLayoutSelector->AddLabel("linear", (int)Layout::Linear);
   mLayoutSelector->AddLabel("scale", (int)Layout::Scale);
   mLayoutSelector->AddLabel("scale grid", (int)Layout::ScaleGrid);
   mLayoutSelector->AddLabel("fourths grid", (int)Layout::FourthsGrid);
   mLayoutSelector->AddLabel("fourths scale grid", (int)Layout::FourthsScaleGrid);
   mLayoutSelector->AddLabel("fifths grid", (int)Layout::FifthsGrid);
   mLayoutSelector->AddLabel("tritone grid", (int)Layout::TritoneGrid);
   mLayoutSelector->AddLabel("harpejji", (int)Layout::Harpejji);
   mLayoutSelector->AddLabel("wicki-hayden", (int)Layout::WickiHayden);
   mLayoutSelector->AddLabel("wicki-hayden scale", (int)Layout::WickiHaydenScale);
   mLayoutSelector->AddLabel("harmonic table", (int)Layout::HarmonicTable);
   mLayoutSelector->AddLabel("harmonic table scale", (int)Layout::HarmonicTableScale);
   mLayoutSelector->AddLabel("janko", (int)Layout::Janko);
   mLayoutSelector->AddLabel("accordion", (int)Layout::Accordion);
   mLayoutSelector->AddLabel("gerhard", (int)Layout::Gerhard);
   mLayoutSelector->AddLabel("gerhard scale", (int)Layout::GerhardScale);
   mLayoutSelector->AddLabel("gerhard vertical", (int)Layout::GerhardVertical);
   mLayoutSelector->AddLabel("gerhard vertical scale", (int)Layout::GerhardVerticalScale);
   mLayoutSelector->AddLabel("beeboard", (int)Layout::Beeboard);
   mLayoutSelector->AddLabel("beeboard scale", (int)Layout::BeeboardScale);

   for (int i = 0; i < kMaxOctave; ++i)
      mRootOctaveSelector->AddLabel(NoteName(i * 12, false, true), i);
   for (int i = 1; i <= kMaxOctave; ++i)
      mNumOctavesSelector->AddLabel(ofToString(i), i);

   mLatchModeSelector->AddLabel("off", (int)LatchMode::Off);
   mLatchModeSelector->AddLabel("mono", (int)LatchMode::Mono);
   mLatchModeSelector->AddLabel("poly", (int)LatchMode::Poly);

   mDragModeSelector->AddLabel("stay", (int)DragMode::Stay);
   mDragModeSelector->AddLabel("horizontal", (int)DragMode::Horizontal);
   mDragModeSelector->AddLabel("all", (int)DragMode::All);
   mDragModeSelector->AddLabel("glide to horizontal", (int)DragMode::GlideToHorizontal);
   mDragModeSelector->AddLabel("glide to all", (int)DragMode::GlideToAll);

   mVelocityModeSelector->AddLabel("fixed", (int)VelocityMode::Fixed);
   mVelocityModeSelector->AddLabel("click height", (int)VelocityMode::ClickHeight);
   mVelocityModeSelector->AddLabel("touch size", (int)VelocityMode::TouchSize);
   mVelocityModeSelector->AddLabel("accelerometer", (int)VelocityMode::Accelerometer);
   mVelocityModeSelector->AddLabel("center", (int)VelocityMode::Center);

   for (auto* selector : { mPitchBendSelector, mPressureSelector })
   {
      selector->AddLabel("off", (int)OffOn::Off);
      selector->AddLabel("on", (int)OffOn::On);
   }

   mModWheelSelector->AddLabel("off", (int)ModWheelMode::Off);
   mModWheelSelector->AddLabel("up", (int)ModWheelMode::Up);
   mModWheelSelector->AddLabel("down", (int)ModWheelMode::Down);
   mModWheelSelector->AddLabel("bipolar", (int)ModWheelMode::Bipolar);

   mControls = { mLayoutSelector, mRootOctaveSelector, mPitchOffsetEntry, mNumOctavesSelector, mColorModeSelector, mBehaviorButton };
   mBehaviorControls = { mLatchModeSelector, mVelocityModeSelector, mDragModeSelector, mGlideTimeSlider, mPitchBendSelector, mModWheelSelector, mPressureSelector };
   for (auto* control : mBehaviorControls)
   {
      if (auto* dropdown = dynamic_cast<DropdownList*>(control))
         dropdown->DrawLabel(true);
   }
   UpdateBehaviorControlsVisibility();
}

bool KeyboardDisplay::IsBehaviorPopupOpen() const
{
   return TheSynth != nullptr && TheSynth->IsModalFocusItem((IDrawableModule*)&mBehaviorPopup);
}

//the behavior controls only take clicks while their popup is up
void KeyboardDisplay::UpdateBehaviorControlsVisibility()
{
   bool open = IsBehaviorPopupOpen();
   for (auto* control : mBehaviorControls)
      control->SetShowing(open && (control != mGlideTimeSlider || IsGliding()));
   LayoutBehaviorControls();
}

//a column of the showing controls, with the dropdowns lined up after their labels
void KeyboardDisplay::LayoutBehaviorControls()
{
   float columnX = mBehaviorArea.x + 3;
   float labelWidth = 0;
   for (auto* control : mBehaviorControls)
   {
      if (control != mGlideTimeSlider) //the slider draws its name inside itself
         labelWidth = std::max(labelWidth, GetStringWidth(control->Name()));
   }
   float right = 0;
   for (auto* control : mBehaviorControls)
   {
      if (control != mGlideTimeSlider)
         right = std::max(right, columnX + labelWidth - GetStringWidth(control->Name()) + control->GetRect(K(local)).width);
   }
   float y = mBehaviorArea.y + 3;
   for (auto* control : mBehaviorControls)
   {
      if (control == mGlideTimeSlider)
      {
         if (!IsGliding())
            continue;
         mGlideTimeSlider->SetDimensions(right - columnX, 15);
         mGlideTimeSlider->SetPosition(columnX, y);
      }
      else
      {
         control->SetPosition(columnX + labelWidth - GetStringWidth(control->Name()), y);
      }
      y += control->GetRect(K(local)).height + 2;
      if (control == mGlideTimeSlider || (control == mDragModeSelector && !IsGliding()))
      {
         y += 4;
         mMPEHeaderY = y;
         y += 14;
      }
   }
   mBehaviorArea.width = right + 3 - mBehaviorArea.x;
   mBehaviorArea.height = y - mBehaviorArea.y + 1;
}

void KeyboardDisplay::DrawBehaviorHeaders()
{
   ofPushStyle();
   ofSetColor(255, 255, 255, 120);
   ofLine(mBehaviorArea.x + 3, mMPEHeaderY + 1, mBehaviorArea.getMaxX() - 3, mMPEHeaderY + 1);
   ofSetColor(255, 255, 255);
   DrawTextBold("MPE", mBehaviorArea.x + 3, mMPEHeaderY + 13);
   ofPopStyle();
}

void KeyboardDisplay::ButtonClicked(ClickButton* button, double time)
{
   if (button == mBehaviorButton && !mBehaviorPopupWasOpen) //clicking the button while the popup is open just closes it
   {
      mBehaviorPopup.Open(this);
      UpdateBehaviorControlsVisibility();
   }
}

void KeyboardDisplayBehaviorPopup::Open(KeyboardDisplay* owner)
{
   mOwner = owner;
   SetOwningContainer(owner->GetOwningContainer());
   ofVec2f ownerPos = owner->GetPosition();
   SetPosition(ownerPos.x + owner->mBehaviorArea.x, ownerPos.y + owner->mBehaviorArea.y);
   TheSynth->PushModalFocusItem(this);
}

void KeyboardDisplayBehaviorPopup::GetDimensions(float& width, float& height)
{
   width = mOwner ? mOwner->mBehaviorArea.width : 0;
   height = mOwner ? mOwner->mBehaviorArea.height : 0;
}

IDrawableModule* KeyboardDisplayBehaviorPopup::GetControlsOwner()
{
   return mOwner;
}

void KeyboardDisplayBehaviorPopup::DrawModule()
{
   const ofRectangle& area = mOwner->mBehaviorArea;
   ofPushStyle();
   ofFill();
   ofSetColor(40, 40, 40); //solid, since module backgrounds let what's behind show through
   ofRect(0, 0, area.width, area.height);
   ofPopStyle();

   ofPushMatrix();
   ofTranslate(-area.x, -area.y);
   for (auto* control : mOwner->mBehaviorControls)
      control->Draw();
   mOwner->DrawBehaviorHeaders();
   ofPopMatrix();
}

void KeyboardDisplayBehaviorPopup::OnClicked(float x, float y, bool right)
{
   const ofRectangle& area = mOwner->mBehaviorArea;
   for (auto* control : mOwner->mBehaviorControls)
   {
      if (control->TestClick(x + area.x, y + area.y, right))
         break;
   }
}

bool KeyboardDisplayBehaviorPopup::MouseMoved(float x, float y)
{
   const ofRectangle& area = mOwner->mBehaviorArea;
   for (auto* control : mOwner->mBehaviorControls)
   {
      control->NotifyMouseMoved(x + area.x, y + area.y);
      //the controls' own hover checks look for their module under the mouse, which this covers up, so hover them here for tooltips
      if (control->IsShowing() && control->GetRect(K(local)).contains(x + area.x, y + area.y) && (gHoveredUIControl == nullptr || !gHoveredUIControl->IsMouseDown()))
         gHoveredUIControl = control;
   }
   return false;
}

void KeyboardDisplayBehaviorPopup::MouseReleased()
{
   for (auto* control : mOwner->mBehaviorControls)
      control->MouseReleased();
}

void KeyboardDisplay::UpdateControlsVisibility()
{
   for (auto* control : mControls)
      control->SetShowing(!mHideControls);
}

void KeyboardDisplay::ClampOctaveRange()
{
   mNumOctaves = std::clamp(mNumOctaves, 1, kMaxOctave);
   mRootOctave = std::clamp(mRootOctave, 0, kMaxOctave - 1);
}

void KeyboardDisplay::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   for (auto* control : mControls)
      control->Draw();

   UpdateDrawOptions();
   if (mNoteDisplayFeedback)
      DrawKeyboard(0, GetKeyboardYOffset(), mDrawOptions, mNoteDisplayFeedback->GetLastOnTimes(), mNoteDisplayFeedback->GetLastOffTimes());
   else
      DrawKeyboard(0, GetKeyboardYOffset(), mDrawOptions, &mLastOnTime, &mLastOffTime);

   if (IsExpressionDragging() || mPressureMode == OffOn::On)
      DrawDrags();
   if (mNoteDisplayFeedback == nullptr)
      DrawInputExpression();
}

void KeyboardDisplay::SetNoteDisplayFeedback(NoteDisplayFeedback* feedback)
{
   mNoteDisplayFeedback = feedback;
   mModuleSaveData.SetString("notedisplayfeedback", mNoteDisplayFeedback ? mNoteDisplayFeedback->Path() : "");
}

//drags shape each note's MPE expression, measured from where the note started (or slid onto its key)
bool KeyboardDisplay::IsExpressionDragging() const
{
   return mPitchBendMode == OffOn::On || mModWheelMode != ModWheelMode::Off;
}

//each note gets its own voice, so its expression can be its own
bool KeyboardDisplay::IsMPE() const
{
   return IsExpressionDragging() || mPressureMode == OffOn::On || IsGliding();
}

ofVec2f KeyboardDisplay::GetDragOffset(const Drag& drag) const
{
   float dx = mPitchBendMode == OffOn::On ? drag.mPosition.x - drag.mOrigin.x : 0;
   float dy = drag.mPosition.y - drag.mOrigin.y;
   if (mModWheelMode == ModWheelMode::Off)
      dy = 0;
   else if (mModWheelMode == ModWheelMode::Up)
      dy = std::min(dy, 0.0f);
   else if (mModWheelMode == ModWheelMode::Down)
      dy = std::max(dy, 0.0f);
   return ofVec2f(dx, dy);
}

namespace
{
   const float kPressureRadiusMin = 4;
   const float kPressureRadiusMax = 20;
   const float kPressureFingerAddition = 20; // how much to add when the pressure is the result of a finger touching

   float GetPressureRadius(float pressure)
   {
      return ofLerp(kPressureRadiusMin, kPressureRadiusMax, ofClamp(pressure, 0, 1));
   }
}

//a cross where each press started, and a circle where its expression is now. the circle grows with pressure
void KeyboardDisplay::DrawDrags()
{
   for (const auto& entry : mDrags)
   {
      const Drag& drag = entry.second;
      float radius = kPressureRadiusMin;
      auto held = mHeldPitches.find(entry.first);
      if (mPressureMode == OffOn::On && held != mHeldPitches.end() && held->second != -1 && mPitchVoices[held->second] != -1)
         radius = GetPressureRadius(mModulation.GetPressure(mPitchVoices[held->second])->GetIndividualValue(0));
      if (entry.first != kMousePressId) //a finger, which covers more than a mouse pointer
         radius += kPressureFingerAddition;
      DrawDrag(drag.mOrigin, GetDragOffset(drag), radius);
   }
}

//MPE notes coming in draw like drags from the center of their key's highlight: pitch bend across the keys, modwheel up from it, pressure as the circle's size
void KeyboardDisplay::DrawInputExpression()
{
   if (std::none_of(mInputModulation.begin(), mInputModulation.end(), [](const ModulationParameters& modulation)
                    {
                       return modulation.pitchBend != nullptr;
                    }))
      return;

   GetKeys(mDrawOptions, mKeys);

   //many layouts repeat pitches, so show each on the key closest to the keyboard's center
   ofVec2f center(mDrawOptions.mWidth * .5f, mDrawOptions.mHeight * .5f);
   std::array<const Key*, 128> closestKeys{};
   for (const auto& key : mKeys)
   {
      if (key.mPitch < 0 || key.mPitch >= 128 || mInputModulation[key.mPitch].pitchBend == nullptr)
         continue;
      const Key*& closest = closestKeys[key.mPitch];
      if (closest == nullptr || key.mRect.getCenter().distanceSquared(center) < closest->mRect.getCenter().distanceSquared(center))
         closest = &key;
   }

   float keyboardY = GetKeyboardYOffset();
   for (const Key* closest : closestKeys)
   {
      if (closest == nullptr)
         continue;
      const Key& key = *closest;
      const ModulationParameters& modulation = mInputModulation[key.mPitch];

      ofVec2f origin = GetHighlight(key, mDrawOptions).mRect.getCenter() + ofVec2f(0, keyboardY);
      ofVec2f offset(modulation.pitchBend->GetValue(0) / GetSemitonesPerPixel(key), 0);
      if (modulation.modWheel != nullptr)
         offset.y = -modulation.modWheel->GetValue(0) * GetModulationRange(key); //up, like a drag in the "up" modwheel mode
      float radius = kPressureRadiusMin;
      if (modulation.pressure != nullptr)
         radius = GetPressureRadius(modulation.pressure->GetValue(0));
      DrawDrag(origin, offset, radius);
   }
}

//a cross at the origin, and a circle at the offset from it, joined by a line
void KeyboardDisplay::DrawDrag(ofVec2f origin, ofVec2f offset, float radius)
{
   ofPushStyle();
   ofNoFill();
   ofSetLineWidth(1.5f);
   ofSetColor(255, 255, 255, 200);
   ofVec2f circle = origin + offset;
   ofLine(origin.x - kDragDeadZone, origin.y, origin.x + kDragDeadZone, origin.y);
   ofLine(origin.x, origin.y - kDragDeadZone, origin.x, origin.y + kDragDeadZone);
   ofPushStyle();
   ofSetColor(255, 255, 255, 80);
   ofFill();
   ofCircle(circle.x, circle.y, radius);
   ofPopStyle();
   ofCircle(circle.x, circle.y, radius);
   float distance = sqrtf(offset.lengthSquared());
   if (distance > radius) //stop at the circle's edge
   {
      float toEdge = 1 - radius / distance;
      ofLine(origin, origin + offset * toEdge);
   }
   ofPopStyle();
}

void KeyboardDisplay::Poll()
{
   IDrawableModule::Poll();

   UpdateImpactListening();
   ResolvePendingPresses(!K(force)); //in case the accelerometer stopped sending readings

   bool popupOpen = IsBehaviorPopupOpen();
   if (popupOpen != mBehaviorPopupWasOpen) //it closes from clicks elsewhere, without telling us
      UpdateBehaviorControlsVisibility();
   mBehaviorPopupWasOpen = popupOpen;

   //fingers press harder without moving, so keep pressure up to date here rather than when the touch moves
   if (mPressureMode == OffOn::On)
   {
      for (const auto& press : mHeldPitches)
      {
         int pitch = press.second;
         if (pitch == -1 || mPitchVoices[pitch] == -1)
            continue;
         float amount = TouchSensing::GetPressAmount(press.first, !K(forVelocity));
         int voiceIdx = mPitchVoices[pitch];
         if (amount >= 0 && amount != mPressureTargets[voiceIdx])
         {
            mPressureTargets[voiceIdx] = amount;
            ModulationChain* pressure = mModulation.GetPressure(voiceIdx);
            pressure->RampValue(gTime, pressure->GetIndividualValue(0), amount, mPressureSmoothing);
         }
      }
   }
}

//sends a note from pressing keys. with MPE, each note gets its own voice, so its expression can be its own
void KeyboardDisplay::SendKeyNote(double time, int pitch, int velocity, int pressId)
{
   int voiceIdx = -1;
   if (velocity > 0)
   {
      if (IsMPE())
      {
         for (int i = 0; i < kNumVoices && voiceIdx == -1; ++i) //take turns through the voices, to let released notes ring out
         {
            int check = (mNextVoice + i) % kNumVoices;
            if (std::find(mPitchVoices.begin(), mPitchVoices.end(), check) == mPitchVoices.end())
               voiceIdx = check;
         }
         if (voiceIdx != -1)
         {
            mNextVoice = (voiceIdx + 1) % kNumVoices;
            float pressure = mPressureMode == OffOn::On ? TouchSensing::GetPressAmount(pressId, !K(forVelocity)) : -1;
            if (pressure < 0) //unknown, or not following touches
               pressure = ModulationParameters::kDefaultPressure;
            mModulation.GetPressure(voiceIdx)->SetValue(pressure); //a new note starts at its touch's pressure, without gliding
            mPressureTargets[voiceIdx] = pressure;
            mModulation.GetPitchBend(voiceIdx)->SetValue(ModulationParameters::kDefaultPitchBend);
            mDragBends.GetPitchBend(voiceIdx)->SetValue(0);
            mModulation.GetModWheel(voiceIdx)->SetValue(ModulationParameters::kDefaultModWheel);
         }
      }
      mPitchVoices[pitch] = voiceIdx;
   }
   else
   {
      voiceIdx = mPitchVoices[pitch];
      mPitchVoices[pitch] = -1;
   }

   ModulationParameters modulation;
   if (voiceIdx != -1)
      modulation = ModulationParameters(mModulation.GetPitchBend(voiceIdx), mModulation.GetModWheel(voiceIdx), mModulation.GetPressure(voiceIdx), 0);
   OutputNote(NoteMessage(time, pitch, velocity, voiceIdx, modulation));
}

void KeyboardDisplay::UpdateDrawOptions()
{
   mDrawOptions.mLayout = mLayout;
   mDrawOptions.mWidth = mWidth;
   mDrawOptions.mHeight = mHeight - GetKeyboardYOffset();
   mDrawOptions.mNumOctaves = mNumOctaves;
   mDrawOptions.mRootOctave = mRootOctave;
   mDrawOptions.mPitchOffset = mPitchOffset;
   mDrawOptions.mLabelMode = mLabelMode;
   mDrawOptions.mColorMode = mColorMode;
   mDrawOptions.mEnabled = IsEnabled();
}

//notes coming in from other modules. MPE ones show their expression like drags
void KeyboardDisplay::PlayNote(NoteMessage note)
{
   if (note.pitch >= 0 && note.pitch < 128)
   {
      if (note.velocity > 0 && note.voiceIdx != -1 && note.modulation.pitchBend != nullptr)
         mInputModulation[note.pitch] = note.modulation;
      else
         mInputModulation[note.pitch] = ModulationParameters();
   }
   OutputNote(note);
}

//sends a note on, and lights its key
void KeyboardDisplay::OutputNote(NoteMessage note)
{
   PlayNoteOutput(note);

   if (note.pitch >= 0 && note.pitch < 128)
   {
      if (note.velocity > 0)
      {
         mLastOnTime[note.pitch] = note.time;
         mLastOffTime[note.pitch] = 0;
      }
      else
      {
         mLastOffTime[note.pitch] = note.time;
      }
   }
}

void KeyboardDisplay::OnClicked(float x, float y, bool right)
{
   UpdateBehaviorControlsVisibility(); //a click outside the behavior popup closes it, then carries on to here, where its controls shouldn't take it

   IDrawableModule::OnClicked(x, y, right);

   if (IsHoveringOverResizeHandle() || !IsEnabled())
      return;

   PressKey(kMousePressId, x, y);
}

bool KeyboardDisplay::MouseMoved(float x, float y)
{
   bool ret = IDrawableModule::MouseMoved(x, y);
   SlideKey(kMousePressId, x, y);
   return ret;
}

void KeyboardDisplay::MouseReleased()
{
   IDrawableModule::MouseReleased();
   ReleaseKey(kMousePressId);
}

const KeyboardDisplay::Key* KeyboardDisplay::GetKeyAt(float x, float y)
{
   UpdateDrawOptions();
   GetKeys(mDrawOptions, mKeys);
   for (auto it = mKeys.rbegin(); it != mKeys.rend(); ++it) //topmost first
   {
      if (it->Contains(x, y))
         return &*it;
   }
   return nullptr;
}

int KeyboardDisplay::GetPitchAt(float x, float y, int& velocity)
{
   float keyboardY = y - GetKeyboardYOffset();
   const Key* key = GetKeyAt(x, keyboardY);
   if (key == nullptr || key->mPitch < 0 || key->mPitch > 127)
      return -1;

   velocity = int(kVelocityNormal * 127);
   if (mVelocityMode == VelocityMode::ClickHeight)
      velocity = (int)ofMap(keyboardY, key->mVelocityMinY, key->mVelocityMaxY, 20, 127, K(clamp));
   if (mVelocityMode == VelocityMode::Center)
      velocity = (int)ofMap(key->GetDistanceFromCenter(x, keyboardY), 0, 1, 127, 20, K(clamp));
   return key->mPitch;
}

bool KeyboardDisplay::IsPitchHeld(int pitch) const
{
   for (const auto& held : mHeldPitches)
   {
      if (held.second == pitch)
         return true;
   }
   return false;
}

//each press (the mouse, or a finger) holds down its own key, so several fingers can play a chord
void KeyboardDisplay::PressKey(int pressId, float x, float y)
{
   ReleaseKey(pressId); //in case we missed the release

   if (mVelocityMode == VelocityMode::Accelerometer && pressId != kMousePressId)
   {
      mPendingPresses[pressId] = ofVec2f(x, y);
      ResolvePendingPress(pressId, !K(force));
   }
   else
   {
      StartPress(pressId, x, y, -1);
   }
}

//the note waits until the accelerometer readings around the touch arrive, which is usually within about 10ms
void KeyboardDisplay::ResolvePendingPress(int pressId, bool force)
{
   auto it = mPendingPresses.find(pressId);
   if (it == mPendingPresses.end())
      return;

   float impact = 0;
   TouchSensing::ImpactState state = TouchSensing::GetImpact(pressId, force, impact);
   if (state == TouchSensing::ImpactState::Waiting)
      return;

   ofVec2f pos = it->second;
   mPendingPresses.erase(it);

   int velocity = -1;
   if (state == TouchSensing::ImpactState::Ready && mImpactMax > mImpactMin && mImpactMin > 0) //logarithmic, since taps range from feather light to very hard
      velocity = TouchAmountToVelocity(ofMap(log(std::max(impact, 1e-6f)), log(mImpactMin), log(mImpactMax), 0, 1, K(clamp)));
   StartPress(pressId, pos.x, pos.y, velocity);
}

void KeyboardDisplay::ResolvePendingPresses(bool force)
{
   std::vector<int> pressIds;
   for (const auto& press : mPendingPresses)
      pressIds.push_back(press.first);
   for (int pressId : pressIds)
      ResolvePendingPress(pressId, force);
}

void KeyboardDisplay::UpdateImpactListening()
{
   bool listen = mVelocityMode == VelocityMode::Accelerometer && IsEnabled();
   if (listen == mListeningForImpacts)
      return;
   mListeningForImpacts = listen;
   if (listen)
      TouchSensing::AddImpactListener(this, [this]()
                                      {
                                         ResolvePendingPresses(!K(force));
                                      });
   else
      TouchSensing::RemoveImpactListener(this);
   ResolvePendingPresses(K(force));
}

void KeyboardDisplay::StartPress(int pressId, float x, float y, int velocityOverride)
{
   int velocity = 127;
   int pitch = GetPitchAt(x, y, velocity);
   if (pitch == -1)
      return;

   if (mVelocityMode == VelocityMode::TouchSize)
   {
      float amount = TouchSensing::GetPressAmount(pressId, K(forVelocity));
      if (amount >= 0)
         velocity = TouchAmountToVelocity(amount);
   }
   if (velocityOverride >= 0)
      velocity = velocityOverride;
   mPressVelocities[pressId] = velocity;

   StartDrag(pressId, x, y);

   double time = NextBufferTime(false);
   if (mLatchMode == LatchMode::Mono)
   {
      if (mHeldPitches.empty()) //the first key of a new chord replaces the latched chord, so the mouse latches one note at a time
      {
         bool tappedLoneLatchedPitch = mLatchedPitches[pitch] && std::count(mLatchedPitches.begin(), mLatchedPitches.end(), true) == 1;
         ReleaseLatchedPitches();

         if (tappedLoneLatchedPitch) //tapping the only latched key turns it off
         {
            mHeldPitches[pressId] = -1;
            return;
         }
      }

      if (!IsPitchSounding(pitch))
         SendKeyNote(time, pitch, velocity, pressId);
      mLatchedPitches[pitch] = true;
   }
   else if (mLatchMode == LatchMode::Poly) //each key toggles its own latch
   {
      if (mLatchedPitches[pitch])
      {
         mLatchedPitches[pitch] = false;
         if (!IsPitchHeld(pitch))
            SendKeyNote(time, pitch, 0, pressId);
         mHeldPitches[pressId] = -1;
         return;
      }

      if (!IsPitchSounding(pitch))
         SendKeyNote(time, pitch, velocity, pressId);
      mLatchedPitches[pitch] = true;
   }
   else
   {
      if (!IsPitchSounding(pitch))
         SendKeyNote(time, pitch, velocity, pressId);
   }

   mHeldPitches[pressId] = pitch;
}

//every press tracks its drag, for expression and for horizontal slides
void KeyboardDisplay::StartDrag(int pressId, float x, float y)
{
   const Key* key = GetKeyAt(x, y - GetKeyboardYOffset());
   if (key == nullptr)
      return;
   Drag drag;
   drag.mOrigin.set(x, y);
   drag.mPosition.set(x, y);
   drag.mModulationRange = GetModulationRange(*key);
   drag.mSemitonesPerPixel = GetSemitonesPerPixel(*key);
   mDrags[pressId] = drag;
}

//static
//how far to drag for full modulation
float KeyboardDisplay::GetModulationRange(const Key& key)
{
   return std::max(key.mRect.height, 40.0f);
}

//the average pitch change across this key's row, so a drag lands on about the pitch of the key under it. mKeys must be current
float KeyboardDisplay::GetSemitonesPerPixel(const Key& key) const
{
   float minX = key.mRect.getCenter().x, maxX = minX;
   int minPitch = key.mPitch, maxPitch = minPitch;
   for (const auto& other : mKeys)
   {
      if (std::abs(other.mRect.y - key.mRect.y) > 1)
         continue;
      float otherX = other.mRect.getCenter().x;
      if (otherX < minX)
      {
         minX = otherX;
         minPitch = other.mPitch;
      }
      if (otherX > maxX)
      {
         maxX = otherX;
         maxPitch = other.mPitch;
      }
   }
   if (maxX - minX > 1 && maxPitch > minPitch)
      return (maxPitch - minPitch) / (maxX - minX);
   return 1 / std::max(key.mRect.width, 1.0f);
}

//dragging a press can move its note to another key, and shape the note's pitch bend and modulation
void KeyboardDisplay::SlideKey(int pressId, float x, float y)
{
   auto pending = mPendingPresses.find(pressId);
   if (pending != mPendingPresses.end())
   {
      pending->second.set(x, y);
      return;
   }

   if (!IsEnabled())
      return;

   auto drag = mDrags.find(pressId);
   if (drag == mDrags.end())
      return;
   drag->second.mPosition.set(x, y);

   if (IsGliding())
   {
      bool horizontal = mDragMode == DragMode::GlideToHorizontal;
      float glideY = horizontal ? drag->second.mOrigin.y : y;
      float oldDragBend = GetDragBend(drag->second);
      if (GlideToKey(pressId, x, glideY))
      {
         if (!horizontal) //otherwise it stays in the row, so keep modulating from where the press started
            StartDrag(pressId, x, y);
         //bend from the middle of the new key, so the finger plays it unbent there
         const Key* key = GetKeyAt(x, glideY - GetKeyboardYOffset());
         mDrags[pressId].mOrigin.x = key != nullptr ? key->mRect.getCenter().x : x;
         //that makes the drag bend jump, so start the glide offset by the jump, to glide through it rather than lurch
         StartGlide(pressId, oldDragBend - GetDragBend(mDrags[pressId]));
      }
   }
   else if (mDragMode != DragMode::Stay)
   {
      //the pitch sounding at this position before the note changes, so a bent note's pitch can carry on into the new note
      auto held = mHeldPitches.find(pressId);
      int oldPitch = held != mHeldPitches.end() ? held->second : -1;
      float oldBend = GetDragBend(drag->second);

      if (SlideToKey(pressId, x, mDragMode == DragMode::Horizontal ? drag->second.mOrigin.y : y))
      {
         if (mDragMode == DragMode::All) //expression starts over on the new key
            StartDrag(pressId, x, y);
         Drag& newDrag = mDrags[pressId];
         newDrag.mOrigin.x = x;
         if (mPitchBendMode == OffOn::On && oldPitch != -1 && newDrag.mSemitonesPerPixel > 0)
         {
            //move the origin so the new note starts bent to the same pitch the old note was at
            float distance = (oldPitch + oldBend - mHeldPitches[pressId]) / newDrag.mSemitonesPerPixel;
            if (distance > 0)
               distance += kDragDeadZone;
            else if (distance < 0)
               distance -= kDragDeadZone;
            newDrag.mOrigin.x = x - distance;
         }
      }
   }

   if (IsExpressionDragging())
      UpdateExpression(pressId);
}

//picks the key at x, y for a press's note to glide to, and lights it instead. returns whether it changed keys
bool KeyboardDisplay::GlideToKey(int pressId, float x, float y)
{
   auto held = mHeldPitches.find(pressId);
   if (held == mHeldPitches.end() || held->second == -1 || mPitchVoices[held->second] == -1)
      return false;

   int velocity;
   int pitch = GetPitchAt(x, y, velocity);
   int startPitch = held->second;
   auto glide = mGlidePitches.find(pressId);
   int currentPitch = glide != mGlidePitches.end() ? glide->second : startPitch;
   if (pitch == -1 || pitch == currentPitch) //off the keyboard, stay bent to the last key
      return false;

   mLastOffTime[currentPitch] = gTime;
   mLastOnTime[pitch] = gTime;
   mLastOffTime[pitch] = 0;
   mGlidePitches[pressId] = pitch;
   return true;
}

//bends a press's note from where it is (offset by carry) to the key it's gliding to
void KeyboardDisplay::StartGlide(int pressId, float carry)
{
   int startPitch = mHeldPitches[pressId];
   ModulationChain* bend = mModulation.GetPitchBend(mPitchVoices[startPitch]);
   bend->RampValue(gTime, bend->GetIndividualValue(0) + carry, mGlidePitches[pressId] - startPitch, mGlideTime);
}

//unlights the key a press glided to
void KeyboardDisplay::StopGlide(int pressId)
{
   auto glide = mGlidePitches.find(pressId);
   if (glide == mGlidePitches.end())
      return;
   mLastOffTime[glide->second] = gTime;
   mGlidePitches.erase(glide);
}

//moves a press's note to the key at x, y. returns whether it moved
bool KeyboardDisplay::SlideToKey(int pressId, float x, float y)
{
   auto it = mHeldPitches.find(pressId);
   if (it == mHeldPitches.end())
      return false;

   int velocity = 127;
   int pitch = GetPitchAt(x, y, velocity);
   bool velocityFromLanding = mVelocityMode == VelocityMode::TouchSize || mVelocityMode == VelocityMode::Accelerometer;
   if (velocityFromLanding && mPressVelocities.count(pressId) > 0)
      velocity = mPressVelocities[pressId];
   int oldPitch = it->second;
   if (oldPitch == -1) //this press turned a latched note off, so it has nothing to slide
      return false;
   if (pitch == -1 || pitch == oldPitch) //off the keyboard, keep the last key
      return false;

   double time = NextBufferTime(false);
   if (!IsPitchSounding(pitch))
      SendKeyNote(time, pitch, velocity, pressId);
   it->second = pitch;
   if (mLatchMode != LatchMode::Off) //the latched note slides along with the press
   {
      mLatchedPitches[pitch] = true;
      mLatchedPitches[oldPitch] = false;
   }
   if (!IsPitchSounding(oldPitch))
      SendKeyNote(time, oldPitch, 0, pressId);
   return true;
}

//semitones a drag bends its note by
float KeyboardDisplay::GetDragBend(const Drag& drag) const
{
   return ApplyDragDeadZone(GetDragOffset(drag).x) * drag.mSemitonesPerPixel;
}

//static
//so a finger can wobble on its key without bending or modulating
float KeyboardDisplay::ApplyDragDeadZone(float distance)
{
   return distance > 0 ? std::max(distance - kDragDeadZone, 0.0f) : std::min(distance + kDragDeadZone, 0.0f);
}

void KeyboardDisplay::UpdateExpression(int pressId)
{
   auto held = mHeldPitches.find(pressId);
   if (held == mHeldPitches.end() || held->second == -1 || mPitchVoices[held->second] == -1)
      return;

   const Drag& drag = mDrags[pressId];
   int voiceIdx = mPitchVoices[held->second];
   ofVec2f offset = GetDragOffset(drag);
   if (mPitchBendMode == OffOn::On)
      mDragBends.GetPitchBend(voiceIdx)->SetValue(GetDragBend(drag));
   if (mModWheelMode != ModWheelMode::Off) //the offset only goes the directions this mode modulates for
      mModulation.GetModWheel(voiceIdx)->SetValue(ofClamp(std::abs(ApplyDragDeadZone(offset.y)) / drag.mModulationRange, 0, 1));
}

void KeyboardDisplay::ReleaseKey(int pressId)
{
   ResolvePendingPress(pressId, K(force)); //a quick tap can end before its impact is known, it still gets its note
   mPressVelocities.erase(pressId);
   mDrags.erase(pressId);
   StopGlide(pressId);

   auto it = mHeldPitches.find(pressId);
   if (it == mHeldPitches.end())
      return;

   int pitch = it->second;
   mHeldPitches.erase(it);
   if (pitch != -1 && !IsPitchSounding(pitch))
      SendKeyNote(NextBufferTime(false), pitch, 0, pressId);
}

bool KeyboardDisplay::WantsTouch(float x, float y)
{
   if (!IsEnabled() || Minimized())
      return false;

   //the other interaction modes have their own uses for touches on modules (interface mode acts like click mode while zoomed)
   if (TheSynth->IsTouchNavigationMode() || TheSynth->IsRepatchMode() || TheSynth->IsInterfaceMode())
      return false;

   if (x < 0 || y < GetKeyboardYOffset() || x > mWidth || y > mHeight)
      return false;

   return !IsInResizeCorner(x, y); //leave the resize handle to the usual mouse handling
}

void KeyboardDisplay::TouchPressed(int touchId, float x, float y)
{
   PressKey(touchId, x, y);
}

void KeyboardDisplay::TouchMoved(int touchId, float x, float y)
{
   SlideKey(touchId, x, y);
}

void KeyboardDisplay::TouchReleased(int touchId)
{
   ReleaseKey(touchId);
}

//static
//the shape lit up on a sounding key
KeyboardDisplay::Key KeyboardDisplay::GetHighlight(const Key& key, const KeyboardDrawOptions& options)
{
   Key highlight = key;
   if (options.mLayout == Layout::Keyboard) //the bottom third
   {
      highlight.mRect.height /= 3;
      highlight.mRect.y += highlight.mRect.height * 2;
   }
   else //a smaller shape in the middle
   {
      const float kMargin = .1f;
      highlight.mRect = ofRectangle(key.mRect.x + key.mRect.width * kMargin, key.mRect.y + key.mRect.height * kMargin, key.mRect.width * (1 - kMargin * 2), key.mRect.height * (1 - kMargin * 2));
   }
   return highlight;
}

//static
void KeyboardDisplay::SetPitchColor(int pitch, const KeyboardDrawOptions& options)
{
   if (options.mColorMode == ColorMode::Scale)
   {
      if (TheScale->IsRoot(pitch))
         ofSetColor(0, 200, 0);
      else if (TheScale->IsInPentatonic(pitch))
         ofSetColor(255, 128, 0);
      else if (TheScale->IsInScale(pitch))
         ofSetColor(180, 80, 0);
      else
         ofSetColor(50, 50, 50);
   }
   else
   {
      int enableOffset = 0;
      if (!options.mEnabled)
         enableOffset = 80;

      ofColor color;
      if (options.mColorMode == ColorMode::BlackWhite && IsBlackKey(pitch))
         color.setHsb(240, 145, 120 - enableOffset);
      else
         color.setHsb(240, 145, 200 - enableOffset);
      ofSetColor(color);
   }
}

//static
void KeyboardDisplay::DrawKeyShape(const Key& key)
{
   const ofRectangle& r = key.mRect;
   if (key.mShape == KeyShape::Rect)
   {
      ofRect(r);
      return;
   }

   ofBeginShape();
   if (key.mShape == KeyShape::FlatHex)
   {
      ofVertex(r.x + r.width / 4, r.y);
      ofVertex(r.x + r.width * 3 / 4, r.y);
      ofVertex(r.getMaxX(), r.y + r.height / 2);
      ofVertex(r.x + r.width * 3 / 4, r.getMaxY());
      ofVertex(r.x + r.width / 4, r.getMaxY());
      ofVertex(r.x, r.y + r.height / 2);
      ofVertex(r.x + r.width / 4, r.y);
      ofEndShape();
      return;
   }
   ofVertex(r.x + r.width / 2, r.y);
   ofVertex(r.getMaxX(), r.y + r.height / 4);
   ofVertex(r.getMaxX(), r.y + r.height * 3 / 4);
   ofVertex(r.x + r.width / 2, r.getMaxY());
   ofVertex(r.x, r.y + r.height * 3 / 4);
   ofVertex(r.x, r.y + r.height / 4);
   ofVertex(r.x + r.width / 2, r.y);
   ofEndShape();
}

//static
void KeyboardDisplay::DrawKeyboard(int x, int y, const KeyboardDrawOptions& options, std::array<double, 128>* lastOnTimes, std::array<double, 128>* lastOffTimes)
{
   std::vector<Key> keys;
   GetKeys(options, keys);

   ofPushStyle();
   ofPushMatrix();
   ofTranslate(x, y);

   for (const auto& key : keys)
   {
      if (key.mPitch < 0 || key.mPitch > 127) //outside of midi's range, draw an empty key
         ofSetColor(30, 30, 30);
      else
         SetPitchColor(key.mPitch, options);
      ofFill();
      DrawKeyShape(key);
      ofSetColor(0, 0, 0);
      ofNoFill();
      DrawKeyShape(key);
   }

   if (options.mLabelMode != LabelMode::None)
   {
      for (const auto& key : keys)
      {
         if (key.mPitch < 0 || key.mPitch > 127 || key.mRect.height < 20)
            continue;

         std::string label = GetKeyLabel(key.mPitch, options.mLabelMode);
         if (label.empty())
            continue;

         float maxWidth = key.mRect.width - (key.mShape != KeyShape::Rect ? 4 : 2);
         float size = 12;
         float width = GetStringWidth(label, size);
         if (width > maxWidth) //shrink to fit narrow keys
         {
            size *= maxWidth / width;
            width = maxWidth; //text width scales with size
         }
         if (size < 6)
            continue;

         if (options.mColorMode == ColorMode::Scale)
         {
            ofSetColor(ofColor::black);
         }
         else
         {
            if (options.mColorMode == ColorMode::BlackWhite && IsBlackKey(key.mPitch))
               ofSetColor(220, 170, 190, 255);
            else
               ofSetColor(108, 37, 62, 255);
         }
         float textY = key.mShape != KeyShape::Rect ? key.mRect.getCenter().y + size / 3 : key.mRect.getMaxY() - 8;
         DrawTextNormal(label, key.mRect.x + (key.mRect.width - width) / 2, textY, size);
      }
   }

   ofPushStyle();
   ofFill();
   ofSetLineWidth(2);
   if (lastOnTimes != nullptr && lastOffTimes != nullptr)
   {
      std::array<double, 128>& _lastOnTimes = *lastOnTimes;
      std::array<double, 128>& _lastOffTimes = *lastOffTimes;
      for (const auto& key : keys)
      {
         int pitch = key.mPitch;
         if (pitch < 0 || pitch > 127)
            continue;
         if (gTime >= _lastOnTimes[pitch] && (gTime <= _lastOffTimes[pitch] || _lastOffTimes[pitch] < _lastOnTimes[pitch]))
         {
            ofSetColor(255, 255, 255, ofLerp(255, 150, ofClamp((gTime - _lastOnTimes[pitch]) / 150.0f, 0, 1)));
            DrawKeyShape(GetHighlight(key, options));
         }
      }
   }
   ofPopStyle();

   ofPopMatrix();
   ofPopStyle();
}

bool KeyboardDisplay::Key::Contains(float x, float y) const
{
   if (!mRect.contains(x, y))
      return false;
   if (mShape == KeyShape::Rect)
      return true;

   float dx = fabsf(x - mRect.getCenter().x);
   float dy = fabsf(y - mRect.getCenter().y);
   if (mShape == KeyShape::FlatHex) //inside the slanted left and right edges
      return dx <= mRect.width / 2 - dy * mRect.width / (2 * mRect.height);
   //below the slanted top and bottom edges
   return dy <= mRect.height / 2 - dx * mRect.height / (2 * mRect.width);
}

float KeyboardDisplay::Key::GetDistanceFromCenter(float x, float y) const
{
   float dx = fabsf(x - mRect.getCenter().x) * 2 / std::max(mRect.width, 1.0f); //1 at the left and right edges of the rect
   float dy = fabsf(y - mRect.getCenter().y) * 2 / std::max(mRect.height, 1.0f);
   switch (mShape)
   {
      case KeyShape::Rect: return std::max(dx, dy);
      case KeyShape::PointyHex: return std::max(dx, dy + dx / 2); //the slanted edges go from halfway up the sides to the top and bottom points
      case KeyShape::FlatHex: return std::max(dy, dx + dy / 2);
   }
   return 0;
}

//static
void KeyboardDisplay::GetKeys(const KeyboardDrawOptions& options, std::vector<Key>& keys)
{
   keys.clear();
   int pitchesPerOctave = TheScale->GetPitchesPerOctave();
   int rootKey = pitchesPerOctave * options.mRootOctave + options.mPitchOffset;
   int numTones = MAX(1, TheScale->NumTonesInScale());
   float width = options.mWidth;
   float height = options.mHeight;

   auto addRectKey = [&keys](int pitch, ofRectangle rect)
   {
      keys.push_back({ pitch, rect, KeyShape::Rect, rect.y, rect.y + rect.height * .9f });
   };

   switch (options.mLayout)
   {
      case Layout::Keyboard:
      {
         int numKeys = pitchesPerOctave * options.mNumOctaves + 1;
         for (int pass = 0; pass < 2; ++pass) //black keys on top
         {
            for (int i = 0; i < numKeys; ++i)
            {
               bool isBlackKey;
               ofRectangle rect = GetKeyboardKeyRect(rootKey + i, isBlackKey, options);
               if (isBlackKey != (pass == 1))
                  continue;
               if (isBlackKey) //the parts of the keys that can be clicked
                  keys.push_back({ rootKey + i, rect, KeyShape::Rect, 0, height / 2 * .9f });
               else
                  keys.push_back({ rootKey + i, rect, KeyShape::Rect, height / 2, height * .9f });
            }
         }
         break;
      }
      case Layout::Linear:
      {
         int numKeys = pitchesPerOctave * options.mNumOctaves + 1;
         float keyWidth = width / numKeys;
         for (int i = 0; i < numKeys; ++i)
            addRectKey(rootKey + i, ofRectangle(i * keyWidth, 0, keyWidth, height));
         break;
      }
      case Layout::Scale:
      {
         int startTone = GetScaleStartTone(options, rootKey);
         int numKeys = numTones * options.mNumOctaves + 1;
         float keyWidth = width / numKeys;
         for (int i = 0; i < numKeys; ++i)
            addRectKey(TheScale->GetPitchFromTone(startTone + i) + rootKey, ofRectangle(i * keyWidth, 0, keyWidth, height));
         break;
      }
      case Layout::ScaleGrid:
      {
         int startTone = GetScaleStartTone(options, rootKey);
         float keyWidth = width / numTones;
         float keyHeight = height / options.mNumOctaves;
         for (int row = 0; row < options.mNumOctaves; ++row)
         {
            for (int col = 0; col < numTones; ++col)
               addRectKey(TheScale->GetPitchFromTone(startTone + row * numTones + col) + rootKey, ofRectangle(col * keyWidth, height - (row + 1) * keyHeight, keyWidth, keyHeight));
         }
         break;
      }
      case Layout::FourthsGrid: GetGridKeys(options, 1, 5, KeyShape::Rect, false, keys); break;
      case Layout::FourthsScaleGrid: GetGridKeys(options, 1, 3, KeyShape::Rect, true, keys); break;
      case Layout::FifthsGrid: GetGridKeys(options, 1, 7, KeyShape::Rect, false, keys); break;
      case Layout::TritoneGrid: GetGridKeys(options, 1, 6, KeyShape::Rect, false, keys); break;
      case Layout::Harpejji:
         GetGridKeys(options, 2, 1, KeyShape::Rect, false, keys);
         break; //each column is a string

      //for the hex layouts, the row step is up and to the right
      case Layout::WickiHayden: GetGridKeys(options, 2, 7, KeyShape::PointyHex, false, keys); break; //up and to the left is a fourth
      case Layout::WickiHaydenScale: GetGridKeys(options, 1, 4, KeyShape::PointyHex, true, keys); break; //steps across, fifths up and to the right, fourths up and to the left
      case Layout::HarmonicTable: GetGridKeys(options, 4, 7, KeyShape::PointyHex, false, keys); break; //major thirds across, up and to the left is a minor third, so each triangle of keys is a triad
      case Layout::HarmonicTableScale: GetGridKeys(options, 2, 5, KeyShape::PointyHex, true, keys); break; //thirds across, sixths up and to the right, fourths up and to the left. each triangle is a triad in the scale, inverted. (thirds and fifths would only ever reach every other scale step)
      case Layout::Janko: GetGridKeys(options, 2, 1, KeyShape::PointyHex, false, keys); break; //rows of whole tones, the rows in between are a half step up
      case Layout::Accordion: GetGridKeys(options, 3, 1, KeyShape::PointyHex, false, keys); break; //c-system button accordion
      case Layout::GerhardVertical: GetGridKeys(options, 1, 4, KeyShape::PointyHex, false, keys); break; //semitones across, major thirds up and to the right, minor thirds up and to the left
      case Layout::GerhardVerticalScale: GetGridKeys(options, 1, 3, KeyShape::PointyHex, true, keys); break; //steps across, fourths up and to the right, thirds up and to the left
      case Layout::Beeboard: GetGridKeys(options, 5, 2, KeyShape::PointyHex, false, keys); break; //perfect fourths across, whole tones up and to the right
      case Layout::BeeboardScale:
         GetGridKeys(options, 3, 1, KeyShape::PointyHex, true, keys);
         break; //fourths across, steps up and to the right

      //for the flat hex layouts, the column step is up and the row step is up and to the right
      case Layout::Gerhard: GetGridKeys(options, 1, 4, KeyShape::FlatHex, false, keys); break; //semitones up, major thirds up and to the right, minor thirds down and to the right, fifths across
      case Layout::GerhardScale: GetGridKeys(options, 1, 3, KeyShape::FlatHex, true, keys); break; //steps up, fourths up and to the right, thirds down and to the right, sixths across. each up-then-down zigzag is a triad in the scale, inverted
   }
}

//the scale layouts only have keys for notes in the scale, so they start on the first scale note at or above the offset
//returns the tone to start from, and sets rootKey to the octave it's relative to
//static
int KeyboardDisplay::GetScaleStartTone(const KeyboardDrawOptions& options, int& rootKey)
{
   int pitchesPerOctave = TheScale->GetPitchesPerOctave();
   int numTones = MAX(1, TheScale->NumTonesInScale());
   int offsetOctaves = (int)floorf(options.mPitchOffset / (float)pitchesPerOctave);
   int offsetInOctave = options.mPitchOffset - offsetOctaves * pitchesPerOctave;
   rootKey = pitchesPerOctave * (options.mRootOctave + offsetOctaves);

   int startTone = 0;
   while (startTone < numTones && TheScale->GetPitchFromTone(startTone) - TheScale->GetPitchFromTone(0) < offsetInOctave)
      ++startTone;
   return startTone;
}

//a grid where each column steps up by columnStep and each row by rowStep (in semitones, or scale tones)
//picks the number of rows that gets the keys' range closest to the number of octaves, keeping keys roughly square
//flat hexes are the pointy hex grid mirrored across its diagonal: its columns run up, and its rows run to the right
//static
void KeyboardDisplay::GetGridKeys(const KeyboardDrawOptions& options, int columnStep, int rowStep, KeyShape shape, bool inScaleTones, std::vector<Key>& keys)
{
   int pitchesPerOctave = TheScale->GetPitchesPerOctave();
   int rootKey = pitchesPerOctave * options.mRootOctave + options.mPitchOffset;
   int startTone = inScaleTones ? GetScaleStartTone(options, rootKey) : 0;
   int numTones = MAX(1, TheScale->NumTonesInScale());
   bool hex = shape != KeyShape::Rect;
   bool flat = shape == KeyShape::FlatHex;
   float width = flat ? options.mHeight : options.mWidth; //laid out as pointy hexes, then mirrored
   float height = flat ? options.mWidth : options.mHeight;

   auto getStep = [&](int col, int row)
   {
      if (hex) //odd rows are offset half a key to the right, so the row step is up and to the right
         col -= row / 2;
      return col * columnStep + row * rowStep;
   };
   auto getKeyHeight = [&](int numRows)
   {
      return hex ? height / (.75f * (numRows - 1) + 1) : height / numRows; //hex rows overlap by a quarter
   };
   auto getNumColumns = [&](int numRows)
   {
      float keyHeight = getKeyHeight(numRows);
      float keyWidth = hex ? keyHeight * sqrtf(3) / 2 : keyHeight;
      float offset = (hex && numRows > 1) ? .5f : 0;
      return MAX(1, (int)roundf(width / keyWidth - offset));
   };

   int targetRange = (inScaleTones ? numTones : pitchesPerOctave) * options.mNumOctaves;
   int minRows = (hex && getKeyHeight(2) >= 12) ? 2 : 1; //a single row of hexes loses what makes them useful
   int numRows = minRows;
   int bestRangeError = INT_MAX;
   bool bestIsSingleColumn = true;
   for (int rows = minRows; rows <= 32 && getKeyHeight(rows) >= 12; ++rows)
   {
      int numColumns = getNumColumns(rows);
      int minStep = INT_MAX;
      int maxStep = INT_MIN;
      for (int row = 0; row < rows; ++row)
      {
         for (int col = 0; col < numColumns; ++col)
         {
            int step = getStep(col, row);
            minStep = MIN(minStep, step);
            maxStep = MAX(maxStep, step);
         }
      }
      int rangeError = abs(maxStep - minStep - targetRange);
      bool singleColumn = hex && numColumns < 2; //a single column of hexes is just a zigzag of the row steps, avoid it if anything else fits
      if ((bestIsSingleColumn && !singleColumn) || (singleColumn == bestIsSingleColumn && rangeError < bestRangeError)) //ties go to fewer, bigger keys
      {
         bestRangeError = rangeError;
         bestIsSingleColumn = singleColumn;
         numRows = rows;
      }
   }

   int numColumns = getNumColumns(numRows);
   float keyHeight = getKeyHeight(numRows);
   bool offsetRows = hex && numRows > 1;
   float keyWidth = width / (numColumns + (offsetRows ? .5f : 0)); //stretch to fill the width
   float rowSpacing = hex ? keyHeight * .75f : keyHeight;
   for (int row = 0; row < numRows; ++row)
   {
      float rowX = (offsetRows && row % 2 == 1) ? keyWidth / 2 : 0;
      float rowY = height - keyHeight - row * rowSpacing; //the lowest row is at the bottom
      for (int col = 0; col < numColumns; ++col)
      {
         int step = getStep(col, row);
         int pitch = inScaleTones ? TheScale->GetPitchFromTone(startTone + step) + rootKey : step + rootKey;
         ofRectangle rect(rowX + col * keyWidth, rowY, keyWidth, keyHeight);
         if (flat) //mirror: distance from the left becomes distance from the bottom, distance from the bottom becomes distance from the left
            rect.set(height - rect.getMaxY(), width - rect.getMaxX(), rect.height, rect.width);
         keys.push_back({ pitch, rect, shape, rect.y, rect.y + rect.height * .9f });
      }
   }
}

//static
std::string KeyboardDisplay::GetKeyLabel(int pitch, LabelMode mode)
{
   switch (mode)
   {
      case LabelMode::None:
         return "";
      case LabelMode::Octaves:
         return pitch % 12 == 0 ? NoteName(pitch, false, true) : "";
      case LabelMode::Roots:
         return TheScale->IsRoot(pitch) ? NoteName(pitch, false, true) : "";
      case LabelMode::All:
         return NoteName(pitch, false, true);
   }
   return "";
}

//static
ofRectangle KeyboardDisplay::GetKeyboardKeyRect(int pitch, bool& isBlackKey, const KeyboardDrawOptions& options)
{
   const float kBlackKeyWidth = .8f;

   //where a key sits, in white key widths from the C of the root octave. the pitch is relative to that C
   auto getKeyX = [](int relativePitch, bool& isBlack)
   {
      int pitchesPerOctave = TheScale->GetPitchesPerOctave();
      int octave = (int)floorf(relativePitch / (float)pitchesPerOctave);
      int key = ((relativePitch % 12) + 12) % 12;
      isBlack = IsBlackKey(key);
      if (isBlack)
         return octave * 7 + key / 2 + 7 / 16.0f + .1f;
      return octave * 7 + (key + 1) / 2 + 0.0f;
   };

   //stretch the keys to fill the width, from the left of the first key to the right of the last
   bool isFirstKeyBlack;
   float startX = getKeyX(options.mPitchOffset, isFirstKeyBlack);
   float whiteKeyWidth = options.mWidth / (options.mNumOctaves * 7 + (isFirstKeyBlack ? kBlackKeyWidth : 1));

   float x = (getKeyX(pitch - TheScale->GetPitchesPerOctave() * options.mRootOctave, isBlackKey) - startX) * whiteKeyWidth;
   if (isBlackKey)
      return ofRectangle(x, 0, whiteKeyWidth * kBlackKeyWidth, options.mHeight * .6f);
   return ofRectangle(x, 0, whiteKeyWidth, options.mHeight);
}

bool KeyboardDisplay::ShouldConsumeKey(int key)
{
   if (mEnabled && mAllowHoverTypingInput)
   {
      key = KeyToLower(key);
      QwertyToPitchResponse res = QwertyToPitchMapping::GetPitchForComputerKey(key);
      if (res.mOctaveShift != 0)
         return true;
      if (res.mPitch != -1)
         return true;
   }
   return false;
}

void KeyboardDisplay::OnKeyPressed(int key, bool isRepeat)
{
   if (mEnabled && !isRepeat && mAllowHoverTypingInput)
   {
      key = KeyToLower(key);
      QwertyToPitchResponse res = QwertyToPitchMapping::GetPitchForComputerKey(key);

      if (res.mOctaveShift != 0)
      {
         int newRootOctave = mRootOctave + res.mOctaveShift;
         if (newRootOctave >= 0 && newRootOctave < kMaxOctave)
            mRootOctave = newRootOctave;
      }
      if (res.mPitch != -1)
      {
         int pitch = res.mPitch + mRootOctave * 12;
         mKeyPressRegister[key] = pitch;
         OutputNote(NoteMessage(NextBufferTime(false), pitch, 127));
      }
   }
}

void KeyboardDisplay::KeyReleased(int key)
{
   IDrawableModule::KeyReleased(key);

   key = KeyToLower(key);
   auto it = mKeyPressRegister.find(key);
   if (it != mKeyPressRegister.end())
   {
      int pitch = it->second;

      mKeyPressRegister.erase(key);
      if (pitch != -1)
         OutputNote(NoteMessage(NextBufferTime(false), pitch, 0));
   }
}

void KeyboardDisplay::CheckboxUpdated(Checkbox* checkbox, double time)
{
   if (checkbox == mEnabledCheckbox)
   {
      if (!mEnabled)
      {
         mNoteOutput.Flush(NextBufferTime(false));
         mKeyPressRegister.clear();
         mHeldPitches.clear();
         mPendingPresses.clear();
         mPressVelocities.clear();
         mDrags.clear();
         mGlidePitches.clear();
         mLatchedPitches.fill(false);
         mPitchVoices.fill(-1);
         mInputModulation.fill(ModulationParameters());
         for (int i = 0; i < 128; ++i)
         {
            mLastOnTime[i] = 0;
            mLastOffTime[i] = 0;
         }
      }
   }
}

void KeyboardDisplay::DropdownUpdated(DropdownList* list, int oldVal, double time)
{
   if (list == mLatchModeSelector && mLatchMode == LatchMode::Off)
      ReleaseLatchedPitches();
   if (list == mDragModeSelector) //shows or hides glide time
      UpdateBehaviorControlsVisibility();
}

void KeyboardDisplay::ReleaseLatchedPitches()
{
   double time = NextBufferTime(false);
   for (int pitch = 0; pitch < (int)mLatchedPitches.size(); ++pitch)
   {
      if (mLatchedPitches[pitch])
      {
         mLatchedPitches[pitch] = false;
         if (!IsPitchHeld(pitch))
            SendKeyNote(time, pitch, 0, kMousePressId);
      }
   }
}

void KeyboardDisplay::LoadLayout(const ofxJSONElement& moduleInfo)
{
   mModuleSaveData.LoadString("target", moduleInfo);
   mModuleSaveData.LoadString("notedisplayfeedback", moduleInfo, "", FillDropdown<NoteDisplayFeedback*>);
   //"hide_labels" was replaced by "label_mode"
   LabelMode defaultLabelMode = LabelMode::All;
   if (!moduleInfo["hide_labels"].isNull() && moduleInfo["hide_labels"].asBool())
      defaultLabelMode = LabelMode::None;
   EnumMap labelModeMap;
   labelModeMap["none"] = (int)LabelMode::None;
   labelModeMap["octaves"] = (int)LabelMode::Octaves;
   labelModeMap["roots"] = (int)LabelMode::Roots;
   labelModeMap["all"] = (int)LabelMode::All;
   mModuleSaveData.LoadEnum<LabelMode>("label_mode", moduleInfo, (int)defaultLabelMode, nullptr, &labelModeMap);
   mModuleSaveData.LoadBool("allow_hover_typing_input", moduleInfo, true);
   mModuleSaveData.LoadBool("hide_controls", moduleInfo, false);
   mModuleSaveData.LoadFloat("pressure_smoothing", moduleInfo, 150, 0, 1000, K(isTextField));
   mModuleSaveData.LoadFloat("impact_min", moduleInfo, .05f, 0, 10, K(isTextField)); //the softest taps measured on an iPhone and iPad resting on a table
   mModuleSaveData.LoadFloat("impact_max", moduleInfo, .15f, 0, 10, K(isTextField)); //hard taps measured above .1

   //these used to be save data settings, before they were controls on the module
   if (!moduleInfo["latch"].isNull())
      mLatchMode = moduleInfo["latch"].asBool() ? LatchMode::Mono : LatchMode::Off;
   if (!moduleInfo["get_velocity_from_click_height"].isNull())
      mVelocityMode = moduleInfo["get_velocity_from_click_height"].asBool() ? VelocityMode::ClickHeight : VelocityMode::Fixed;

   SetUpFromSaveData();
}

void KeyboardDisplay::SaveLayout(ofxJSONElement& moduleInfo)
{
   moduleInfo["notedisplayfeedback"] = mNoteDisplayFeedback ? mNoteDisplayFeedback->Path() : "";
}

void KeyboardDisplay::SetUpFromSaveData()
{
   SetUpPatchCables(mModuleSaveData.GetString("target"));
   SetNoteDisplayFeedback(dynamic_cast<NoteDisplayFeedback*>(TheSynth->FindModule(mModuleSaveData.GetString("notedisplayfeedback"), false)));
   mLabelMode = mModuleSaveData.GetEnum<LabelMode>("label_mode");
   mAllowHoverTypingInput = mModuleSaveData.GetBool("allow_hover_typing_input");
   mHideControls = mModuleSaveData.GetBool("hide_controls");
   mPressureSmoothing = mModuleSaveData.GetFloat("pressure_smoothing");
   mImpactMin = mModuleSaveData.GetFloat("impact_min");
   mImpactMax = mModuleSaveData.GetFloat("impact_max");

   UpdateControlsVisibility();
}

void KeyboardDisplay::SaveState(FileStreamOut& out)
{
   out << GetModuleSaveStateRev();

   IDrawableModule::SaveState(out);
}

void KeyboardDisplay::LoadState(FileStreamIn& in, int rev)
{
   IDrawableModule::LoadState(in, rev);

   if (!ModuleContainer::DoesModuleHaveMoreSaveData(in))
      return; //this was saved before we added versioning, bail out

   if (ModularSynth::sLoadingFileSaveStateRev < 423)
      in >> rev;
   LoadStateValidate(rev <= GetModuleSaveStateRev());

   if (rev < 3)
   {
      in >> mWidth;
      in >> mHeight;
   }
   if (rev >= 2 && rev < 4) //these are dropdowns now, which load with the rest of the controls
   {
      in >> mNumOctaves;
      in >> mRootOctave;
      ClampOctaveRange();
   }
}