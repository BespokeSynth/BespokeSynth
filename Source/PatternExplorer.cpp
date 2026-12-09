/**
    bespoke synth, a software modular synthesizer
    Copyright (C) 2026 Ryan Challinor (contact: awwbees@gmail.com)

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
/*
  ==============================================================================

    PatternExplorer.cpp
    Created: 12 Oct 2026

  ==============================================================================
*/

#include "PatternExplorer.h"
#include "EurorackUtils.h"
#include "SynthGlobals.h"
#include "ModularSynth.h"
#include "PatchCableSource.h"
#include "UIControlMacros.h"

#include "grids/pattern_generator.h"

#include <algorithm>

namespace
{
   const float kGridX = 3;
   const float kGridHeight = 36;
   //bd, sd, hh
   const ofColor kPartColors[] = { kMutablePortMagenta, kMutablePortCyan, kMutablePortSilver };

   uint8_t ToByte(float value)
   {
      return (uint8_t)std::clamp((int)(value * 255), 0, 255);
   }
}

PatternExplorer::PatternExplorer()
{
   mGenerator = MakeEurorackObject<grids::PatternGenerator>();
   mGenerator->Init((uint16_t)(gRandom() % 65535 + 1));
}

PatternExplorer::~PatternExplorer()
{
   TheTransport->RemoveListener(this);
}

void PatternExplorer::Init()
{
   IDrawableModule::Init();
   mTransportListenerInfo = TheTransport->AddListener(this, mResolution == kResolution_32n ? kInterval_32n : kInterval_16n, OffsetInfo(0, true), true);
}

void PatternExplorer::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   float width, height;

   UIBLOCK(3, 3, 120);
   DROPDOWN(mModeSelector, "mode", &mMode, 70);
   UIBLOCK_SHIFTRIGHT();
   DROPDOWN(mResolutionSelector, "resolution", (int*)&mResolution, 40);
   UIBLOCK_NEWLINE();
   FLOATSLIDER(mXSlider, "x", &mX, 0, 1);
   FLOATSLIDER(mYSlider, "y", &mY, 0, 1);
   FLOATSLIDER(mChaosSlider, "chaos", &mChaos, 0, 1);
   INTSLIDER(mAccentVelocitySlider, "accent vel", &mAccentVelocity, 1, 127);
   INTSLIDER(mVelocitySlider, "vel", &mVelocity, 1, 127);
   ENDUIBLOCK(width, height);

   mWidth = width;
   mHeight = height;

   UIBLOCK(3, 20, 120);
   const char* kPartNames[kNumParts] = { "bd", "sd", "hh" };
   for (int row = 0; row < kNumParts; ++row)
   {
      int i = RowToPart(row);
      std::string name = kPartNames[i];
      INTSLIDER(mLengthSliders[i], (name + " len").c_str(), &mLength[i], 1, 32);
      UIBLOCK_SHIFTRIGHT();
      FLOATSLIDER(mDensitySliders[i], (name + " density").c_str(), &mDensity[i], 0, 1);
      UIBLOCK_SHIFTRIGHT();
      INTSLIDER(mPitchSliders[i], (name + " pitch").c_str(), &mPitch[i], 0, 127);
      UIBLOCK_POPSLIDERWIDTH();
      UIBLOCK_NEWLINE();
   }
   ENDUIBLOCK(width, height);

   mWidth = std::max(mWidth, width);
   mHeight = std::max(mHeight, height);

   mHeight += kGridHeight + 6;

   mModeSelector->AddLabel("drums", grids::OUTPUT_MODE_DRUMS);
   mModeSelector->AddLabel("euclidean", grids::OUTPUT_MODE_EUCLIDEAN);

   mResolutionSelector->AddLabel("16n", kResolution_16n);
   mResolutionSelector->AddLabel("32n", kResolution_32n);

   for (int i = 0; i < kNumParts; ++i)
   {
      mPartOutputCables[i] = new AdditionalNoteCable();
      mPartOutputCables[i]->SetPatchCableSource(new PatchCableSource(this, kConnectionType_Note));
      mPartOutputCables[i]->GetPatchCableSource()->SetOverrideCableDir(ofVec2f(1, 0), PatchCableSource::Side::kBottom);
      AddPatchCableSource(mPartOutputCables[i]->GetPatchCableSource());
      ofRectangle sliderRect = mPitchSliders[i]->GetRect();
      mPartOutputCables[i]->GetPatchCableSource()->SetManualPosition(sliderRect.getMaxX() + 5, sliderRect.getCenter().y);
   }

   GetPatchCableSource()->SetEnabled(false);
}

void PatternExplorer::ApplySettings()
{
   mGenerator->set_output_mode((grids::OutputMode)std::clamp(mMode, 0, 1));
   grids::PatternGeneratorSettings* settings = mGenerator->mutable_settings();
   settings->x = ToByte(mX);
   settings->y = ToByte(mY);
   settings->randomness = ToByte(mChaos);
   for (int i = 0; i < kNumParts; ++i)
   {
      settings->density[i] = ToByte(mDensity[i]);
      settings->euclidean_length[i] = (uint8_t)((std::clamp(mLength[i], 1, 32) - 1) << 3);
   }
}

void PatternExplorer::OnTimeEvent(double time)
{
   if (!mEnabled || mHasExternalPulseSource)
      return;

   //stay in sync with the transport, so that the pattern lines up with the measure
   int stepsPerMeasure = TheTransport->GetStepsPerMeasure(this);
   int step = TheTransport->GetSyncedStep(time, this, mTransportListenerInfo, stepsPerMeasure);
   if (mResolution == kResolution_16n)
      step *= 2;
   Step(time, step);
}

void PatternExplorer::OnPulse(double time, float velocity, int flags)
{
   if (!mEnabled)
      return;

   mHasExternalPulseSource = true;

   int step = mGenerator->step();
   if (flags & kPulseFlag_Reset)
   {
      mGenerator->Reset(); //also restarts the euclidean patterns, which otherwise run independently of the step
      step = 0;
   }
   Step(time, step);
}

void PatternExplorer::Step(double time, int step)
{
   ApplySettings();
   mGenerator->set_step((uint8_t)(step % grids::kStepsPerPattern));
   mStep = mGenerator->step();
   if (mStep % 2 == 0) //euclidean patterns only advance on sixteenth notes
   {
      for (int i = 0; i < kNumParts; ++i)
         mEuclideanStep[i] = mGenerator->euclidean_step((uint8_t)i);
   }
   uint8_t state = mGenerator->Tick();
   if (mResolution == kResolution_16n)
      mGenerator->Tick(); //skip the 32nd note in between

   double noteLength = TheTransport->GetDuration(kInterval_32n) * .5;
   for (int i = 0; i < kNumParts; ++i)
   {
      if (state & (1 << i))
      {
         //in drums mode, the upper bits are accents. in euclidean mode, they flag the start of a pattern.
         bool accent = mMode == grids::OUTPUT_MODE_DRUMS && (state & (1 << (i + 3)));
         int velocity = accent ? mAccentVelocity : mVelocity;
         mPartOutputCables[i]->PlayNoteOutput(NoteMessage(time, mPitch[i], velocity));
         mPartOutputCables[i]->PlayNoteOutput(NoteMessage(time + noteLength, mPitch[i], 0));
         mLastTriggerTime[i] = time;
      }
   }
}

void PatternExplorer::DropdownUpdated(DropdownList* list, int oldVal, double time)
{
   if (list == mResolutionSelector)
   {
      TransportListenerInfo* transportListenerInfo = TheTransport->GetListenerInfo(this);
      if (transportListenerInfo != nullptr)
         transportListenerInfo->mInterval = mResolution == kResolution_32n ? kInterval_32n : kInterval_16n;
   }
}

void PatternExplorer::DrawModule()
{
   if (Minimized() || IsVisible() == false)
      return;

   mResolutionSelector->SetShowing(mMode == grids::OUTPUT_MODE_DRUMS);

   mModeSelector->Draw();
   mResolutionSelector->Draw();
   mXSlider->Draw();
   mYSlider->Draw();
   mChaosSlider->Draw();
   mAccentVelocitySlider->Draw();
   mVelocitySlider->Draw();
   for (int i = 0; i < kNumParts; ++i)
   {
      mDensitySliders[i]->Draw();
      mLengthSliders[i]->Draw();
      mPitchSliders[i]->Draw();
      mXSlider->SetShowing(mMode == grids::OUTPUT_MODE_DRUMS);
      mYSlider->SetShowing(mMode == grids::OUTPUT_MODE_DRUMS);
      mChaosSlider->SetShowing(mMode == grids::OUTPUT_MODE_DRUMS);
      mLengthSliders[i]->SetShowing(mMode == grids::OUTPUT_MODE_EUCLIDEAN);
   }

   //draw the current pattern of each part
   float gridY = mHeight - kGridHeight - 3;
   float gridWidth = mWidth - kGridX * 2;
   float stepWidth = gridWidth / grids::kStepsPerPattern;
   float rectWidth = mResolution == kResolution_16n ? stepWidth * 2 : stepWidth;
   float rowHeight = kGridHeight / kNumParts;
   ofPushStyle();
   ofFill();

   if (mMode == grids::OUTPUT_MODE_EUCLIDEAN)
   {
      //each part has its own length and position, so draw each row with its own playhead. cells are sixteenth notes, sized so that the rows line up rhythmically.
      int longestLength = 16;
      for (int part = 0; part < kNumParts; ++part)
         longestLength = std::max(longestLength, std::clamp(mLength[part], 1, 32));
      float cellWidth = gridWidth / longestLength;
      for (int part = 0; part < kNumParts; ++part)
      {
         int length = std::clamp(mLength[part], 1, 32);
         int currentStep = mEuclideanStep[part] % length;
         float y = gridY + PartToRow(part) * rowHeight;
         for (int step = 0; step < length; ++step)
         {
            float x = kGridX + step * cellWidth;
            if (mGenerator->ReadEuclidean((uint8_t)part, (uint8_t)step))
               ofSetColor(kPartColors[part], gModuleDrawAlpha);
            else
               ofSetColor(60, 60, 60, gModuleDrawAlpha);
            ofRect(x + .5f, y + .5f, cellWidth - 1, rowHeight - 1, 0);
         }
         float x = kGridX + currentStep * cellWidth;
         float flash = 1 - std::clamp((float)(gTime - mLastTriggerTime[part]) / 100.0f, 0.0f, 1.0f);
         if (flash > 0)
         {
            ofSetColor(255, 255, 255, gModuleDrawAlpha * flash);
            ofRect(x + .5f, y + .5f, cellWidth - 1, rowHeight - 1, 0);
         }
         ofNoFill();
         ofSetColor(255, 255, 255, gModuleDrawAlpha);
         ofRect(x, y, cellWidth, rowHeight, 0);
         ofFill();
      }
      ofPopStyle();
   }
   else
   {
      for (int part = 0; part < kNumParts; ++part)
      {
         uint8_t threshold = ~ToByte(mDensity[part]);
         for (int step = 0; step < grids::kStepsPerPattern; step += mResolution == kResolution_16n ? 2 : 1)
         {
            uint8_t value = grids::PatternGenerator::ReadDrumMap((uint8_t)step, (uint8_t)part, ToByte(mX), ToByte(mY));
            bool on = value > threshold;
            float level = value / 255.0f;
            float x = kGridX + step * stepWidth;
            float y = gridY + PartToRow(part) * rowHeight;
            if (on)
               ofSetColor(kPartColors[part], gModuleDrawAlpha * (.4f + .6f * level));
            else
               ofSetColor(60, 60, 60, gModuleDrawAlpha);
            ofRect(x + .5f, y + .5f, rectWidth - 1, rowHeight - 1, 0);
         }
         float flash = 1 - std::clamp((float)(gTime - mLastTriggerTime[part]) / 100.0f, 0.0f, 1.0f);
         if (flash > 0)
         {
            ofSetColor(255, 255, 255, gModuleDrawAlpha * flash);
            ofRect(kGridX + mStep * stepWidth + .5f, gridY + PartToRow(part) * rowHeight + .5f, rectWidth - 1, rowHeight - 1, 0);
         }
      }
      ofNoFill();
      ofSetColor(255, 255, 255, gModuleDrawAlpha);
      ofRect(kGridX + mStep * stepWidth, gridY, rectWidth, kGridHeight, 0);
      ofPopStyle();
   }
}

void PatternExplorer::SaveLayout(ofxJSONElement& moduleInfo)
{
}

void PatternExplorer::LoadLayout(const ofxJSONElement& moduleInfo)
{
   mModuleSaveData.LoadString("target", moduleInfo);

   SetUpFromSaveData();
}

void PatternExplorer::SetUpFromSaveData()
{
   SetUpPatchCables(mModuleSaveData.GetString("target"));
}
