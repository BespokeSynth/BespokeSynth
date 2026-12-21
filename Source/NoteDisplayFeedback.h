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
//  NoteDisplayFeedback.h
//  modularSynth
//
//  Created by Ryan Challinor on 4/16/13.
//
//

#pragma once

#include <array>
#include <vector>

#include "NoteEffectBase.h"
#include "IDrawableModule.h"

class LaunchpadKeyboard;

//collects the notes passing through it, for gridkeyboards and keyboarddisplays that point at it to light up instead of their own presses
class NoteDisplayFeedback : public NoteEffectBase, public IDrawableModule
{
public:
   NoteDisplayFeedback();
   static IDrawableModule* Create() { return new NoteDisplayFeedback(); }
   static bool AcceptsAudio() { return false; }
   static bool AcceptsNotes() { return true; }
   static bool AcceptsPulses() { return false; }

   void AddGridKeyboard(LaunchpadKeyboard* gridKeyboard);
   void RemoveGridKeyboard(LaunchpadKeyboard* gridKeyboard);
   bool IsPitchOn(int pitch) const { return pitch >= 0 && pitch < 128 && mVelocities[pitch] > 0; }
   std::array<double, 128>* GetLastOnTimes() { return &mLastOnTime; }
   std::array<double, 128>* GetLastOffTimes() { return &mLastOffTime; }

   //INoteReceiver
   void PlayNote(NoteMessage note) override;

   void Init() override;
   void LoadLayout(const ofxJSONElement& moduleInfo) override;
   void SetUpFromSaveData() override;

   bool IsEnabled() const override { return true; }

private:
   //IDrawableModule
   void DrawModule() override;
   void GetModuleDimensions(float& width, float& height) override
   {
      width = 80;
      height = 0;
   }

   std::array<int, 128> mVelocities{};
   std::array<double, 128> mLastOnTime{};
   std::array<double, 128> mLastOffTime{};
   std::vector<LaunchpadKeyboard*> mGridKeyboards;
   std::string mLegacyGridKeyboardPath; //from saves where gridnotedisplayer pointed at its gridkeyboard
};
