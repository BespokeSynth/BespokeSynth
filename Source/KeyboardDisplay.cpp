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
#include "PatchCableSource.h"
#include "QuickSpawnMenu.h"
#include "UIControlMacros.h"

namespace
{
   const int kMaxOctave = 10; //octaves past this are above midi's range. the keyboard can extend past it, those keys draw empty
   const float kResizeHandleTouchSize = 20; //a bit bigger than the drawn handle, since fingers are less precise than the mouse
}

KeyboardDisplay::KeyboardDisplay()
: IDrawableModule(500, 110)
{
   for (int i = 0; i < 128; ++i)
   {
      mLastOnTime[i] = 0;
      mLastOffTime[i] = 0;
   }

   if (TheSynth != nullptr)
      TheSynth->AddTouchListener(this);
}

KeyboardDisplay::~KeyboardDisplay()
{
   if (TheSynth != nullptr)
      TheSynth->RemoveTouchListener(this);
}

void KeyboardDisplay::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK0();
   DROPDOWN(mRootOctaveSelector, "octave", &mRootOctave, 40);
   mRootOctaveSelector->DrawLabel(true);
   UIBLOCK_SHIFTRIGHT();
   DROPDOWN(mNumOctavesSelector, "range", &mNumOctaves, 30);
   mNumOctavesSelector->DrawLabel(true);
   UIBLOCK_SHIFTRIGHT();
   UIBLOCK_SHIFTX(5);
   DROPDOWN(mLatchModeSelector, "latch", (int*)&mLatchMode, 50);
   mLatchModeSelector->DrawLabel(true);
   UIBLOCK_SHIFTRIGHT();
   CHECKBOX(mSlideCheckbox, "slide", &mSlide);
   UIBLOCK_SHIFTRIGHT();
   CHECKBOX(mShowScaleCheckbox, "show scale", &mShowScale);
   UIBLOCK_SHIFTRIGHT();
   UIBLOCK_SHIFTX(5);
   DROPDOWN(mVelocityModeSelector, "velocity", (int*)&mVelocityMode, 80);
   mVelocityModeSelector->DrawLabel(true);
   ENDUIBLOCK1(mControlsHeight);

   for (int i = 0; i < kMaxOctave; ++i)
      mRootOctaveSelector->AddLabel(NoteName(i * 12, false, true), i);
   for (int i = 1; i <= kMaxOctave; ++i)
      mNumOctavesSelector->AddLabel(ofToString(i), i);
   mLatchModeSelector->AddLabel("off", (int)LatchMode::Off);
   mLatchModeSelector->AddLabel("mono", (int)LatchMode::Mono);
   mLatchModeSelector->AddLabel("poly", (int)LatchMode::Poly);
   mVelocityModeSelector->AddLabel("fixed", (int)VelocityMode::Fixed);
   mVelocityModeSelector->AddLabel("click height", (int)VelocityMode::ClickHeight);

   //start wide enough to fit the controls. saved patches restore their own size after this
   mWidth = MAX(mWidth, mVelocityModeSelector->GetRect(K(local)).getMaxX() + 3);
}

void KeyboardDisplay::UpdateControlsVisibility()
{
   mRootOctaveSelector->SetShowing(!mHideControls);
   mNumOctavesSelector->SetShowing(!mHideControls);
   mLatchModeSelector->SetShowing(!mHideControls);
   mSlideCheckbox->SetShowing(!mHideControls);
   mShowScaleCheckbox->SetShowing(!mHideControls);
   mVelocityModeSelector->SetShowing(!mHideControls);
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

   mRootOctaveSelector->Draw();
   mNumOctavesSelector->Draw();
   mLatchModeSelector->Draw();
   mSlideCheckbox->Draw();
   mShowScaleCheckbox->Draw();
   mVelocityModeSelector->Draw();

   UpdateDrawOptions();
   DrawKeyboard(0, GetKeyboardYOffset(), mDrawOptions, &mLastOnTime, &mLastOffTime);
}

void KeyboardDisplay::UpdateDrawOptions()
{
   mDrawOptions.mWidth = mWidth;
   mDrawOptions.mHeight = mHeight - GetKeyboardYOffset();
   mDrawOptions.mNumOctaves = mNumOctaves;
   mDrawOptions.mRootOctave = mRootOctave;
   mDrawOptions.mLabelMode = mLabelMode;
   mDrawOptions.mShowScale = mShowScale;
   mDrawOptions.mEnabled = IsEnabled();
}

void KeyboardDisplay::PlayNote(NoteMessage note)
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

int KeyboardDisplay::GetPitchAt(float x, float y, int& velocity)
{
   int numKeys = TheScale->GetPitchesPerOctave() * mNumOctaves + 1;
   int rootKey = TheScale->GetPitchesPerOctave() * mRootOctave;
   UpdateDrawOptions();
   float keyboardY = y - GetKeyboardYOffset();
   float keyboardHeight = mDrawOptions.mHeight;

   for (int pass = 0; pass < 2; ++pass)
   {
      for (int i = 0; i < numKeys; ++i)
      {
         int pitch = i + rootKey;
         if (pitch > 127)
            break;
         bool isBlackKey;
         if (GetKeyboardKeyRect(pitch, isBlackKey, mDrawOptions).contains(x, keyboardY))
         {
            if ((pass == 0 && isBlackKey) || (pass == 1 && !isBlackKey))
            {
               float minVelocityY;
               float maxVelocityY;

               if (isBlackKey)
               {
                  minVelocityY = 0;
                  maxVelocityY = (keyboardHeight / 2) * .9f;
               }
               else
               {
                  minVelocityY = keyboardHeight / 2;
                  maxVelocityY = keyboardHeight * .9f;
               }

               velocity = int(kVelocityNormal * 127);
               if (mVelocityMode == VelocityMode::ClickHeight)
                  velocity = (int)ofMap(keyboardY, minVelocityY, maxVelocityY, 20, 127, K(clamp));

               return pitch;
            }
         }
      }
   }

   return -1;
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

   int velocity = 127;
   int pitch = GetPitchAt(x, y, velocity);
   if (pitch == -1)
      return;

   double time = NextBufferTime(false);
   if (mLatchMode == LatchMode::Mono)
   {
      if (mHeldPitches.empty()) //the first key of a new chord replaces the latched chord, so the mouse latches one note at a time
      {
         int numLatched = 0;
         for (bool latched : mLatchedPitches)
            numLatched += latched ? 1 : 0;
         bool tappedLoneLatchedPitch = (numLatched == 1 && mLatchedPitches[pitch]);

         for (int i = 0; i < (int)mLatchedPitches.size(); ++i)
         {
            if (mLatchedPitches[i])
            {
               mLatchedPitches[i] = false;
               PlayNote(NoteMessage(time, i, 0));
            }
         }

         if (tappedLoneLatchedPitch) //tapping the only latched key turns it off
         {
            mHeldPitches[pressId] = -1;
            return;
         }
      }

      if (!mLatchedPitches[pitch])
      {
         mLatchedPitches[pitch] = true;
         if (!IsPitchHeld(pitch))
            PlayNote(NoteMessage(time, pitch, velocity));
      }
   }
   else if (mLatchMode == LatchMode::Poly) //each key toggles its own latch
   {
      if (mLatchedPitches[pitch])
      {
         mLatchedPitches[pitch] = false;
         if (!IsPitchHeld(pitch))
            PlayNote(NoteMessage(time, pitch, 0));
         mHeldPitches[pressId] = -1;
         return;
      }

      mLatchedPitches[pitch] = true;
      if (!IsPitchHeld(pitch))
         PlayNote(NoteMessage(time, pitch, velocity));
   }
   else
   {
      if (!IsPitchHeld(pitch) && !mLatchedPitches[pitch])
         PlayNote(NoteMessage(time, pitch, velocity));
   }

   mHeldPitches[pressId] = pitch;
}

//with slide enabled, moving a press onto another key moves its note there
void KeyboardDisplay::SlideKey(int pressId, float x, float y)
{
   if (!mSlide || !IsEnabled())
      return;

   auto it = mHeldPitches.find(pressId);
   if (it == mHeldPitches.end())
      return;

   int velocity = 127;
   int pitch = GetPitchAt(x, y, velocity);
   int oldPitch = it->second;
   if (oldPitch == -1) //this press turned a latched note off, so it has nothing to slide
      return;
   if (pitch == -1 || pitch == oldPitch) //off the keyboard, keep the last key
      return;

   double time = NextBufferTime(false);
   bool newPitchSounding = mLatchedPitches[pitch] || IsPitchHeld(pitch);
   if (!newPitchSounding)
      PlayNote(NoteMessage(time, pitch, velocity));
   if (mLatchMode != LatchMode::Off)
      mLatchedPitches[pitch] = true;

   it->second = pitch;

   if (mLatchMode != LatchMode::Off)
      mLatchedPitches[oldPitch] = false; //the latched note slides along with the press
   if (!mLatchedPitches[oldPitch] && !IsPitchHeld(oldPitch))
      PlayNote(NoteMessage(time, oldPitch, 0));
}

void KeyboardDisplay::ReleaseKey(int pressId)
{
   auto it = mHeldPitches.find(pressId);
   if (it == mHeldPitches.end())
      return;

   int pitch = it->second;
   mHeldPitches.erase(it);
   if (pitch != -1 && !mLatchedPitches[pitch] && !IsPitchHeld(pitch))
      PlayNote(NoteMessage(NextBufferTime(false), pitch, 0));
}

ofVec2f KeyboardDisplay::ScreenToLocal(float screenX, float screenY) const
{
   ModuleContainer* container = GetOwningContainer();
   return ofVec2f(TheSynth->GetMouseX(container, screenX), TheSynth->GetMouseY(container, screenY)) - GetPosition();
}

bool KeyboardDisplay::WantsTouch(float screenX, float screenY)
{
   if (IsDeleted() || !IsEnabled() || !IsShowing() || Minimized() || !IsVisible())
      return false;

   //the other interaction modes have their own uses for touches on modules
   if (TheSynth->GetTouchInteractionMode() != TouchInteractionMode::Click || TheQuickSpawnMenu->IsShowing() || TheSynth->ShouldTouchAlwaysClick(screenX, screenY))
      return false;

   ModuleContainer* container = GetOwningContainer();
   if (container == nullptr)
      return false;
   float containerX = TheSynth->GetMouseX(container, screenX);
   float containerY = TheSynth->GetMouseY(container, screenY);

   ofVec2f pos = ScreenToLocal(screenX, screenY);
   if (pos.x < 0 || pos.y < GetKeyboardYOffset() || pos.x > mWidth || pos.y > mHeight)
      return false;
   if (pos.x > mWidth - kResizeHandleTouchSize && pos.y > mHeight - kResizeHandleTouchSize) //leave the resize handle to the usual mouse handling
      return false;
   for (auto* source : GetPatchCableSources())
   {
      if (source->TestHover(containerX, containerY))
         return false;
   }

   return container->GetModuleAt(containerX, containerY) == this; //could be covered by another module
}

void KeyboardDisplay::TouchPressed(int touchId, float screenX, float screenY)
{
   ofVec2f pos = ScreenToLocal(screenX, screenY);
   PressKey(touchId, pos.x, pos.y);
}

void KeyboardDisplay::TouchMoved(int touchId, float screenX, float screenY)
{
   ofVec2f pos = ScreenToLocal(screenX, screenY);
   SlideKey(touchId, pos.x, pos.y);
}

void KeyboardDisplay::TouchReleased(int touchId)
{
   ReleaseKey(touchId);
}

//static
void KeyboardDisplay::SetPitchColor(int pitch, const KeyboardDrawOptions& options)
{
   if (options.mShowScale)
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

      pitch %= 12;
      ofColor color;
      if (pitch == 0 || pitch == 2 || pitch == 4 || pitch == 5 || pitch == 7 || pitch == 9 || pitch == 11)
         color.setHsb(240, 145, 200 - enableOffset);
      else
         color.setHsb(240, 145, 120 - enableOffset);
      ofSetColor(color);
   }
}

//static
void KeyboardDisplay::DrawKeyboard(int x, int y, const KeyboardDrawOptions& options, std::array<double, 128>* lastOnTimes, std::array<double, 128>* lastOffTimes)
{
   int numKeys = TheScale->GetPitchesPerOctave() * options.mNumOctaves + 1;
   int rootKey = TheScale->GetPitchesPerOctave() * options.mRootOctave;

   ofPushStyle();
   ofPushMatrix();
   ofTranslate(x, y);

   for (int pass = 0; pass < 2; ++pass)
   {
      for (int i = 0; i < numKeys; ++i)
      {
         bool isBlackKey;
         ofRectangle key = GetKeyboardKeyRect(i + rootKey, isBlackKey, options);

         if ((pass == 0 && !isBlackKey) || (pass == 1 && isBlackKey))
         {
            if (i + rootKey > 127) //past the top of midi's range, draw an empty key
               ofSetColor(30, 30, 30);
            else
               SetPitchColor(i, options);
            ofFill();
            ofRect(key);
            ofSetColor(0, 0, 0);
            ofNoFill();
            ofRect(key);
         }
      }
   }

   if (options.mLabelMode != LabelMode::None && options.mHeight > 34)
   {
      for (int pitch = rootKey; pitch < rootKey + numKeys && pitch <= 127; ++pitch)
      {
         std::string label = GetKeyLabel(pitch, options.mLabelMode);
         if (label.empty())
            continue;

         bool isBlackKey;
         ofRectangle key = GetKeyboardKeyRect(pitch, isBlackKey, options);
         float size = 12;
         float width = GetStringWidth(label, size);
         if (width > key.width - 2) //shrink to fit narrow keys
         {
            size *= (key.width - 2) / width;
            width = GetStringWidth(label, size);
         }
         if (size < 6)
            continue;

         if (isBlackKey)
            ofSetColor(220, 170, 190, 255);
         else
            ofSetColor(108, 37, 62, 255);
         DrawTextNormal(label, key.x + (key.width - width) / 2, key.getMaxY() - 8, size);
      }
   }

   ofPushStyle();
   ofFill();
   ofSetLineWidth(2);
   if (lastOnTimes != nullptr && lastOffTimes != nullptr)
   {
      std::array<double, 128>& _lastOnTimes = *lastOnTimes;
      std::array<double, 128>& _lastOffTimes = *lastOffTimes;
      for (int pitch = rootKey; pitch < MIN(rootKey + numKeys, _lastOnTimes.size()); ++pitch)
      {
         if (gTime >= _lastOnTimes[pitch] && (gTime <= _lastOffTimes[pitch] || _lastOffTimes[pitch] < _lastOnTimes[pitch]))
         {
            bool isBlackKey;
            ofRectangle key = GetKeyboardKeyRect(pitch, isBlackKey, options);
            key.height /= 3;
            key.y += key.height * 2;
            ofSetColor(255, 255, 255, ofLerp(255, 150, ofClamp((gTime - _lastOnTimes[pitch]) / 150.0f, 0, 1)));
            ofRect(key);
         }
      }
   }
   ofPopStyle();

   ofPopMatrix();
   ofPopStyle();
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
         return NoteName(pitch, false, pitch % 12 == 0); //octave numbers only on the Cs, to keep labels short
   }
   return "";
}

//static
ofRectangle KeyboardDisplay::GetKeyboardKeyRect(int pitch, bool& isBlackKey, const KeyboardDrawOptions& options)
{
   float extraKeyWidth = options.mWidth / (options.mNumOctaves * 7 + 1);
   float octaveWidth = (options.mWidth - extraKeyWidth) / options.mNumOctaves;
   int rootKey = TheScale->GetPitchesPerOctave() * options.mRootOctave;

   pitch -= rootKey;

   float offset = pitch / TheScale->GetPitchesPerOctave() * (octaveWidth);
   pitch %= 12;

   if ((pitch <= 4 && pitch % 2 == 0) || (pitch >= 5 && pitch % 2 == 1)) //white key
   {
      int whiteKey = (pitch + 1) / 2;
      isBlackKey = false;
      return ofRectangle(offset + whiteKey * octaveWidth / 7, 0, octaveWidth / 7, options.mHeight);
   }
   else //black key
   {
      int blackKey = pitch / 2;
      isBlackKey = true;
      return ofRectangle(offset + blackKey * octaveWidth / 7 + octaveWidth / 16 + octaveWidth / 7 * .1f, 0, octaveWidth / 7 * .8f, options.mHeight * .6f);
   }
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
         PlayNote(NoteMessage(NextBufferTime(false), pitch, 127));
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
         PlayNote(NoteMessage(NextBufferTime(false), pitch, 0));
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
         mLatchedPitches.fill(false);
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
            PlayNote(NoteMessage(time, pitch, 0));
      }
   }
}

void KeyboardDisplay::LoadLayout(const ofxJSONElement& moduleInfo)
{
   mModuleSaveData.LoadString("target", moduleInfo);
   //"hide_labels" was replaced by "label_mode"
   LabelMode defaultLabelMode = LabelMode::Octaves;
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

   //these used to be save data settings, before they were controls on the module
   if (!moduleInfo["latch"].isNull())
      mLatchMode = moduleInfo["latch"].asBool() ? LatchMode::Mono : LatchMode::Off;
   if (!moduleInfo["show_scale"].isNull())
      mShowScale = moduleInfo["show_scale"].asBool();
   if (!moduleInfo["get_velocity_from_click_height"].isNull())
      mVelocityMode = moduleInfo["get_velocity_from_click_height"].asBool() ? VelocityMode::ClickHeight : VelocityMode::Fixed;

   SetUpFromSaveData();
}

void KeyboardDisplay::SetUpFromSaveData()
{
   SetUpPatchCables(mModuleSaveData.GetString("target"));
   mLabelMode = mModuleSaveData.GetEnum<LabelMode>("label_mode");
   mAllowHoverTypingInput = mModuleSaveData.GetBool("allow_hover_typing_input");
   mHideControls = mModuleSaveData.GetBool("hide_controls");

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