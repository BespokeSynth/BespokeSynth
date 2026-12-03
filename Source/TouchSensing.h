/**
    bespoke synth, a software modular synthesizer
    Copyright (C) 2022 Ryan Challinor (contact: awwbees@gmail.com)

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
//  TouchSensing.h
//  Bespoke
//
//  Estimates how hard fingers are pressing on a touchscreen, for velocity and pressure.
//  Only implemented on iOS (see IOSTouchSensing.mm). touchId is the touch index that touch listeners receive.
//

#pragma once

#include <functional>

namespace TouchSensing
{
   enum class ImpactState
   {
      Unavailable, //no accelerometer, nobody is listening, or the touch is unknown
      Waiting, //the readings that cover the touch haven't arrived yet
      Ready
   };

#if BESPOKE_IOS
   inline bool IsPressureSupported()
   {
      return true;
   }

   //how hard a touch is pressing, 0-1, from how much of the finger touches the screen. the screen reports that in
   //coarse steps, so this jumps between a few values. forVelocity uses the smaller range of sizes that fingers have as
   //they land, rather than the range while held. -1 if the touch is unknown
   float GetPressAmount(int touchId, bool forVelocity);

   //runs the accelerometer while anyone is listening, to sense how hard touches strike the screen. works best with the
   //device resting on a surface. onReading is called on the main thread for each new reading, which is when waiting
   //touches might become ready
   void AddImpactListener(void* owner, std::function<void()> onReading);
   void RemoveImpactListener(void* owner);

   //the jolt (in g) when the touch landed. force gives the best answer available now, rather than waiting for the
   //readings that cover the touch, which usually arrive within about 10ms
   ImpactState GetImpact(int touchId, bool force, float& impact);
#else
   inline bool IsPressureSupported()
   {
      return false;
   }
   inline float GetPressAmount(int touchId, bool forVelocity)
   {
      return -1;
   }
   inline void AddImpactListener(void* owner, std::function<void()> onReading) {}
   inline void RemoveImpactListener(void* owner) {}
   inline ImpactState GetImpact(int touchId, bool force, float& impact) { return ImpactState::Unavailable; }
#endif
}
