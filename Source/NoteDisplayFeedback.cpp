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
//  NoteDisplayFeedback.cpp
//  modularSynth
//
//  Created by Ryan Challinor on 4/16/13.
//
//

#include "NoteDisplayFeedback.h"
#include "OpenFrameworksPort.h"
#include "LaunchpadKeyboard.h"
#include "ModularSynth.h"

NoteDisplayFeedback::NoteDisplayFeedback()
{
}

void NoteDisplayFeedback::DrawModule()
{
}

void NoteDisplayFeedback::AddGridKeyboard(LaunchpadKeyboard* gridKeyboard)
{
   if (!VectorContains(gridKeyboard, mGridKeyboards))
      mGridKeyboards.push_back(gridKeyboard);
}

void NoteDisplayFeedback::RemoveGridKeyboard(LaunchpadKeyboard* gridKeyboard)
{
   RemoveFromVector(gridKeyboard, mGridKeyboards);
}

void NoteDisplayFeedback::PlayNote(NoteMessage note)
{
   PlayNoteOutput(note);

   if (note.pitch >= 0 && note.pitch < 128)
   {
      mVelocities[note.pitch] = note.velocity;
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

   for (auto* gridKeyboard : mGridKeyboards)
      gridKeyboard->UpdateLights();
}

void NoteDisplayFeedback::LoadLayout(const ofxJSONElement& moduleInfo)
{
   mModuleSaveData.LoadString("target", moduleInfo);
   if (!moduleInfo["gridkeyboard"].isNull())
      mLegacyGridKeyboardPath = moduleInfo["gridkeyboard"].asString();

   SetUpFromSaveData();
}

void NoteDisplayFeedback::SetUpFromSaveData()
{
   SetUpPatchCables(mModuleSaveData.GetString("target"));
}

void NoteDisplayFeedback::Init()
{
   IDrawableModule::Init();

   //after every module has set up, so this wins over the gridkeyboard's own (empty) setting
   if (!mLegacyGridKeyboardPath.empty())
   {
      auto* gridKeyboard = dynamic_cast<LaunchpadKeyboard*>(TheSynth->FindModule(mLegacyGridKeyboardPath, false));
      if (gridKeyboard)
         gridKeyboard->SetNoteDisplayFeedback(this);
      mLegacyGridKeyboardPath.clear();
   }
}
