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
//  GroupControl.cpp
//  Bespoke
//
//  Created by Ryan Challinor on 2/7/16.
//
//

#include "GroupControl.h"
#include "ModularSynth.h"
#include "PatchCableSource.h"

GroupControl::GroupControl()
{
}

GroupControl::~GroupControl()
{
}

void GroupControl::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   mGroupCheckbox = new Checkbox(this, "group enabled", 3, 3, &mGroupEnabled);
}

void GroupControl::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   for (int i = 0; i < mControlCables.size(); ++i)
   {
      mControlCables[i]->SetManualPosition(10 + i * 12, 25);
   }

   mGroupCheckbox->Draw();
}

void GroupControl::PostRepatch(PatchCableSource* cableSource, bool fromUserClick)
{
   for (int i = 0; i < mControlCables.size(); ++i)
   {
      if (mControlCables[i] == cableSource)
      {
         if (i == mControlCables.size() - 1)
         {
            if (cableSource->GetTarget())
               AddControlCable();
         }
         else if (cableSource->GetTarget() == nullptr && fromUserClick)
         {
            RemoveFromVector(cableSource, mControlCables);
            RemovePatchCableSource(cableSource);
         }

         break;
      }
   }
}

void GroupControl::CheckboxUpdated(Checkbox* checkbox, double time)
{
   for (auto& mControlCable : mControlCables)
   {
      IUIControl* uicontrol = nullptr;
      for (auto& cable : mControlCable->GetPatchCables())
      {
         if (cable->GetTarget())
         {
            uicontrol = dynamic_cast<IUIControl*>(cable->GetTarget());
            if (uicontrol)
               uicontrol->SetValue(mGroupEnabled ? 1 : 0, time);
         }
      }
   }
}

namespace
{
   const float extraW = 20;
}

void GroupControl::GetModuleDimensions(float& width, float& height)
{
   width = mGroupCheckbox->GetRect().width + extraW;
   height = 38;
}

void GroupControl::SaveLayout(ofxJSONElement& moduleInfo)
{
   moduleInfo["uicontrols"].resize((unsigned int)mControlCables.size() - 1);
   for (int i = 0; i < mControlCables.size() - 1; ++i)
   {
      std::string controlName = "";
      if (mControlCables[i]->GetTarget())
         controlName = mControlCables[i]->GetTarget()->Path();
      moduleInfo["uicontrols"][i] = controlName;
   }
}

void GroupControl::LoadLayout(const ofxJSONElement& moduleInfo)
{
   const Json::Value& controls = moduleInfo["uicontrols"];

   for (int i = 0; i < controls.size(); ++i)
   {
      try
      {
         std::string controlPath = controls[i].asString();
         IUIControl* control = nullptr;
         if (TheSynth->IsDuplicatingModule())
            control = dynamic_cast<IUIControl*>(TheSynth->FindTargetInDuplicate(controlPath)); //only connect within the copies, so we don't take controls away from the original
         else if (!controlPath.empty())
            control = TheSynth->FindUIControl(controlPath);
         AddControlCable(control);
      }
      catch (Json::LogicError& e)
      {
         TheSynth->LogEvent(__PRETTY_FUNCTION__ + std::string(" json error: ") + e.what(), kLogEventType_Error);
      }
   }

   AddControlCable(); //add extra cable

   SetUpFromSaveData();
}

void GroupControl::SetUpFromSaveData()
{
}

PatchCableSource* GroupControl::AddControlCable(IUIControl* target /*= nullptr*/)
{
   PatchCableSource* cable = new PatchCableSource(this, kConnectionType_Modulator);
   AddPatchCableSource(cable);
   cable->SetTarget(target); //before adding to mControlCables, so PostRepatch() doesn't treat it as the free output getting connected and add another
   mControlCables.push_back(cable);
   return cable;
}

void GroupControl::LoadState(FileStreamIn& in, int rev)
{
   IDrawableModule::LoadState(in, rev);

   //drop outputs that ended up empty, leaving one free output at the end
   for (int i = (int)mControlCables.size() - 2; i >= 0; --i)
   {
      if (mControlCables[i]->GetTarget() == nullptr)
      {
         PatchCableSource* cable = mControlCables[i];
         RemoveFromVector(cable, mControlCables);
         RemovePatchCableSource(cable);
      }
   }
   if (mControlCables.empty() || mControlCables.back()->GetTarget() != nullptr)
      AddControlCable();
}
