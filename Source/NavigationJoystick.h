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

    NavigationJoystick.h
    Created: 19 Dec 2026
    Author:  Ryan Challinor

  ==============================================================================
*/

#pragma once

#include "IDrawableModule.h"
#include "ITouchListener.h"
#include <array>

//on-screen control in a corner of the screen, shown in touch input mode. sliding one finger on it pans the canvas, and
//sliding two fingers up and down zooms, as does double-tapping and dragging with one finger. it claims its own touches, so it works while other fingers do something else
enum class NavigationJoystickCorner
{
   TopRight,
   TopLeft,
   BottomRight,
   BottomLeft
};

class NavigationJoystick : public IDrawableModule, public ITouchListener
{
public:
   NavigationJoystick();
   ~NavigationJoystick();

   void Render() override;
   void DrawModule() override;
   void Poll() override;
   bool HasTitleBar() const override { return false; }
   bool CanMinimize() override { return false; }
   bool IsSaveable() override { return false; }
   bool IsSingleton() const override { return true; }
   bool IsEnabled() const override { return true; }
   void GetDimensions(float& width, float& height) override; //not GetModuleDimensions, which gets widened to fit the module name
   void MouseReleased() override;

   //ITouchListener
   bool WantsTouch(float x, float y) override;
   void TouchPressed(int touchId, float x, float y) override;
   void TouchMoved(int touchId, float x, float y) override;
   void TouchReleased(int touchId) override;

private:
   static constexpr int kNoTouchId = -2;
   static constexpr int kMouseTouchId = -1; //for input from the usual mouse handling

   struct Touch
   {
      int mTouchId{ kNoTouchId };
      ofVec2f mStart;
      ofVec2f mPos;
      double mPressTime{ 0 };
   };

   enum class ZoomMode
   {
      None,
      TwoFinger, //one finger left behind doesn't move it
      DoubleTap //one finger, from double-tapping and dragging
   };

   void OnClicked(float x, float y, bool right) override;
   bool MouseMoved(float x, float y) override;

   Touch* FindTouch(int touchId);
   int GetNumTouches() const;
   void EndAllTouches();
   void UpdatePosition();
   void StartZoom(ZoomMode mode);
   bool IsZooming() const { return mZoomMode != ZoomMode::None; }
   ofVec2f GetHandleSize(bool zooming) const;
   ofVec2f GetHandleTravel(bool zooming) const; //how far the handle can move from the center
   ofVec2f GetDeflection() const; //how far the handle is pushed, from -1 to 1 on each axis

   std::array<Touch, 2> mTouches;
   ZoomMode mZoomMode{ ZoomMode::None }; //stays on until every finger lifts, so that lifting two fingers doesn't end with a pan
   double mLastTapTime{ -1 };
   ofVec2f mLastTapPos;
   float mZoomBlend{ 0 }; //animates between the pan and zoom shapes
   double mLastPollTime{ 0 };
};
