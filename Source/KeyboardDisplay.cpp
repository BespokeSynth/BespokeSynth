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

namespace
{
   const float kKeyboardYOffset = 0;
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
}

void KeyboardDisplay::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   UpdateDrawOptions();
   DrawKeyboard(0, kKeyboardYOffset, mDrawOptions, &mLastOnTime, &mLastOffTime);
}

void KeyboardDisplay::UpdateDrawOptions()
{
   mDrawOptions.mWidth = mWidth;
   mDrawOptions.mHeight = mHeight - kKeyboardYOffset;
   mDrawOptions.mNumOctaves = mNumOctaves;
   mDrawOptions.mRootOctave = mRootOctave;
   mDrawOptions.mHideLabels = mHideLabels;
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

   for (int pass = 0; pass < 2; ++pass)
   {
      for (int i = 0; i < numKeys; ++i)
      {
         int pitch = i + rootKey;
         if (pitch > 127)
            break;
         bool isBlackKey;
         if (GetKeyboardKeyRect(pitch, isBlackKey, mDrawOptions).contains(x, y - kKeyboardYOffset))
         {
            if ((pass == 0 && isBlackKey) || (pass == 1 && !isBlackKey))
            {
               float minVelocityY;
               float maxVelocityY;

               if (isBlackKey)
               {
                  minVelocityY = 0;
                  maxVelocityY = (mHeight / 2) * .9f;
               }
               else
               {
                  minVelocityY = mHeight / 2;
                  maxVelocityY = mHeight * .9f;
               }

               velocity = 127;
               if (mGetVelocityFromClickHeight)
                  velocity = (int)ofMap(y, minVelocityY, maxVelocityY, 20, 127, K(clamp));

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
   if (mLatch)
   {
      if (mHeldPitches.empty()) //the first key of a new chord replaces the latched chord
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
   else
   {
      if (!IsPitchHeld(pitch) && !mLatchedPitches[pitch])
         PlayNote(NoteMessage(time, pitch, velocity));
   }

   mHeldPitches[pressId] = pitch;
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
   if (pos.x < 0 || pos.y < kKeyboardYOffset || pos.x > mWidth || pos.y > mHeight)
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

void KeyboardDisplay::Resize(float w, float h)
{
   mWidth = w;
   mHeight = h;

   RefreshOctaveCount();
}

void KeyboardDisplay::RefreshOctaveCount()
{
   if (mForceNumOctaves == 0)
   {
      float ratio = mWidth / mHeight;

      constexpr float baseRatioForOneElement = 250.0f / 180.0f;

      int elements = static_cast<int>(ratio / baseRatioForOneElement);

      elements = std::clamp(elements, 1, 11);

      if (mRootOctave + elements > 10) //Ensure that we can't go into octaves where it begins to break...
         mRootOctave = 11 - mNumOctaves;
      mNumOctaves = elements;
   }
   else
   {
      mNumOctaves = mForceNumOctaves;
      mRootOctave = 11 - mNumOctaves;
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
         if (i + rootKey > 127)
            break;
         bool isBlackKey;
         ofRectangle key = GetKeyboardKeyRect(i + rootKey, isBlackKey, options);

         if ((pass == 0 && !isBlackKey) || (pass == 1 && isBlackKey))
         {
            SetPitchColor(i, options);
            ofFill();
            ofRect(key);
            ofSetColor(0, 0, 0);
            ofNoFill();
            ofRect(key);
         }
      }
   }

   float keySpace = (float)options.mWidth / ((float)numKeys - options.mNumOctaves * 5);

   int oct = options.mRootOctave;
   if (keySpace > 16 && options.mHeight > 34 && !options.mHideLabels)
   {
      for (int i = 0; i < numKeys; i += 7)
      {
         ofSetColor(108, 37, 62, 255);
         DrawTextNormal(NoteName(oct * 12, false, true), keySpace * 0.5f - 6.5f + i * keySpace, options.mHeight - 8, 12);
         oct++;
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
         if (newRootOctave >= 0 && newRootOctave + mNumOctaves < 12)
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

void KeyboardDisplay::LoadLayout(const ofxJSONElement& moduleInfo)
{
   mModuleSaveData.LoadString("target", moduleInfo);
   mModuleSaveData.LoadInt("force_num_octaves", moduleInfo, 0, 0, 10, K(isTextField));
   mModuleSaveData.LoadBool("latch", moduleInfo, false);
   mModuleSaveData.LoadBool("show_scale", moduleInfo, false);
   mModuleSaveData.LoadBool("hide_labels", moduleInfo, false);
   mModuleSaveData.LoadBool("get_velocity_from_click_height", moduleInfo, true);
   mModuleSaveData.LoadBool("allow_hover_typing_input", moduleInfo, true);

   SetUpFromSaveData();
}

void KeyboardDisplay::SetUpFromSaveData()
{
   SetUpPatchCables(mModuleSaveData.GetString("target"));
   mForceNumOctaves = mModuleSaveData.GetInt("force_num_octaves");
   mLatch = mModuleSaveData.GetBool("latch");
   mShowScale = mModuleSaveData.GetBool("show_scale");
   mHideLabels = mModuleSaveData.GetBool("hide_labels");
   mGetVelocityFromClickHeight = mModuleSaveData.GetBool("get_velocity_from_click_height");
   mAllowHoverTypingInput = mModuleSaveData.GetBool("allow_hover_typing_input");

   if (!mLatch) //let go of anything that was latched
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

   if (mForceNumOctaves)
      RefreshOctaveCount();
}

void KeyboardDisplay::SaveState(FileStreamOut& out)
{
   out << GetModuleSaveStateRev();

   IDrawableModule::SaveState(out);

   out << mNumOctaves;
   out << mRootOctave;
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
   if (rev >= 2)
   {
      in >> mNumOctaves;
      in >> mRootOctave;
   }
}