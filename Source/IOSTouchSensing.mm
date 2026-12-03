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
//  IOSTouchSensing.mm
//  Bespoke
//

#include "TouchSensing.h"
#include "IOSPointerInput.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>

#import <CoreMotion/CoreMotion.h>
#import <UIKit/UIKit.h>

namespace
{
   struct AccelerometerReading
   {
      double mTime; //seconds since boot, the same clock as touch timestamps
      float mChange; //how far the acceleration moved since the previous reading, in g
   };

   const double kLookBehind = .01; //measured jolts peak 0-10ms after the touch, so this is a little slack. short, to avoid catching an earlier tap's jolt
   const double kLookAhead = .012; //wait for a reading this far past the touch, since the jolt might not have been read yet
   const double kTimeout = .05; //give up waiting for readings after this long
   const double kHistoryLength = .5;

   CMMotionManager* sMotionManager = nil;
   std::map<void*, std::function<void()>> sListeners;
   std::deque<AccelerometerReading> sReadings;
   bool sHasPrevious = false;
   CMAcceleration sPrevious{};

   void OnAccelerometerData(CMAccelerometerData* data)
   {
      if (data == nil)
         return;

      CMAcceleration acceleration = data.acceleration;
      if (sHasPrevious)
      {
         double dx = acceleration.x - sPrevious.x;
         double dy = acceleration.y - sPrevious.y;
         double dz = acceleration.z - sPrevious.z;
         sReadings.push_back({ data.timestamp, (float)std::sqrt(dx * dx + dy * dy + dz * dz) });
         while (sReadings.front().mTime < data.timestamp - kHistoryLength)
            sReadings.pop_front();
      }
      sPrevious = acceleration;
      sHasPrevious = true;

      auto listeners = sListeners; //in case a listener removes itself
      for (auto& listener : listeners)
         listener.second();
   }
}

namespace TouchSensing
{
   float GetPressAmount(int touchId, bool forVelocity)
   {
      float radius = IOSPointerInput::GetTouchRadius(touchId);
      if (radius < 0)
         return -1;

      //touch radii measured from a light touch to a very firm press. UIKit reports radius in steps of about 12 points
      //on an iPhone 16 Pro, and 10.4 on an iPad (A16)
      bool isPad = UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad;
      float light, firm;
      if (forVelocity)
      {
         light = isPad ? 20.9f : 12.1f;
         firm = isPad ? 41.8f : 36.4f;
      }
      else
      {
         light = isPad ? 31.3f : 24.3f;
         firm = isPad ? 73.1f : 60.1f;
      }
      return std::clamp((radius - light) / (firm - light), 0.0f, 1.0f);
   }

   void AddImpactListener(void* owner, std::function<void()> onReading)
   {
      sListeners[owner] = std::move(onReading);

      if (sMotionManager == nil)
         sMotionManager = [[CMMotionManager alloc] init];
      if (!sMotionManager.accelerometerAvailable || sMotionManager.accelerometerActive)
         return;
      sHasPrevious = false;
      sMotionManager.accelerometerUpdateInterval = 1.0 / 1000; //as fast as the hardware allows, which is usually 100 per second
      [sMotionManager startAccelerometerUpdatesToQueue:[NSOperationQueue mainQueue]
                                           withHandler:^(CMAccelerometerData* data, NSError* error) {
                                               OnAccelerometerData(data);
                                           }];
   }

   void RemoveImpactListener(void* owner)
   {
      sListeners.erase(owner);
      if (sListeners.empty())
      {
         [sMotionManager stopAccelerometerUpdates];
         sReadings.clear();
      }
   }

   ImpactState GetImpact(int touchId, bool force, float& impact)
   {
      double touchTime = IOSPointerInput::GetTouchStartTime(touchId);
      if (touchTime < 0 || sMotionManager == nil || !sMotionManager.accelerometerActive)
         return ImpactState::Unavailable;

      bool covered = !sReadings.empty() && sReadings.back().mTime >= touchTime + kLookAhead;
      bool timedOut = [NSProcessInfo processInfo].systemUptime >= touchTime + kTimeout;
      if (!covered && !timedOut && !force)
         return ImpactState::Waiting;

      impact = 0;
      for (const auto& reading : sReadings)
      {
         if (reading.mTime >= touchTime - kLookBehind && reading.mTime <= touchTime + kLookAhead)
            impact = std::max(impact, reading.mChange);
      }
      return ImpactState::Ready;
   }
}
