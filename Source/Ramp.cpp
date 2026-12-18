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
//  Ramp.cpp
//  modularSynth
//
//  Created by Ryan Challinor on 11/26/12.
//
//

#include "Ramp.h"
#include "SynthGlobals.h"

void Ramp::Start(double curTime, float end, double endTime)
{
   float startValue = Value(curTime);
   Start(curTime, startValue, end, endTime);
}

void Ramp::Start(double curTime, float start, float end, double endTime)
{
   int newest = (mRampDataPointer + kNumRampDatas - 1) % kNumRampDatas;
   if (curTime >= mRampDatas[newest].mStartTime)
      mInOrderCount = std::min(mInOrderCount + 1, kNumRampDatas);
   else
      mInOrderCount = 1;

   mRampDatas[mRampDataPointer].mStartTime = curTime;
   mRampDatas[mRampDataPointer].mStartValue = start;
   mRampDatas[mRampDataPointer].mEndValue = end;
   mRampDatas[mRampDataPointer].mEndTime = endTime;
   mRampDataPointer = (mRampDataPointer + 1) % mRampDatas.size();
}

void Ramp::SetValue(float val)
{
   for (size_t i = 0; i < mRampDatas.size(); ++i)
   {
      mRampDatas[i].mStartValue = val;
      mRampDatas[i].mEndValue = val;
      mRampDatas[i].mStartTime = 0;
   }
   mInOrderCount = kNumRampDatas;
}

bool Ramp::HasValue(double time) const
{
   const RampData* rampData = GetCurrentRampData(time);
   if (rampData->mStartTime == -1)
      return false;
   return true;
}

float Ramp::Value(double time) const
{
   const RampData* rampData = GetCurrentRampData(time);
   if (rampData->mStartTime == -1 || time <= rampData->mStartTime)
      return rampData->mStartValue;
   if (time >= rampData->mEndTime)
      return rampData->mEndValue;

   double blend = (time - rampData->mStartTime) / (rampData->mEndTime - rampData->mStartTime);
   float retVal = rampData->mStartValue + blend * (rampData->mEndValue - rampData->mStartValue);
   if (fabsf(retVal) < FLT_EPSILON)
      return 0;
   return retVal;
}

const Ramp::RampData* Ramp::GetCurrentRampData(double time) const
{
   if (mInOrderCount == kNumRampDatas)
   {
      //ramps were all started in time order (the usual case), so the newest one that started before this time is the
      //latest-starting one, same as the full search below would find
      for (int offset = 1; offset <= kNumRampDatas; ++offset)
      {
         int i = mRampDataPointer - offset;
         if (i < 0)
            i += kNumRampDatas;
         if (mRampDatas[i].mStartTime < time)
            return mRampDatas[i].mStartTime >= -1 ? &(mRampDatas[i]) : &(mRampDatas[0]);
      }
      return &(mRampDatas[0]);
   }

   int ret = 0;
   double latestTime = -1;
   for (int offset = 0; offset < kNumRampDatas; ++offset) //oldest first, so a later ramp started at the same time wins
   {
      int i = (mRampDataPointer + offset) % kNumRampDatas;
      if (mRampDatas[i].mStartTime < time && mRampDatas[i].mStartTime >= latestTime)
      {
         ret = i;
         latestTime = mRampDatas[i].mStartTime;
      }
   }
   return &(mRampDatas[ret]);
}
