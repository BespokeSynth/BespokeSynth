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
//  IOSPointerInput.h
//  Bespoke
//
//  Tells mouse and trackpad clicks apart from finger touches on iOS.
//  JUCE reports all of them as touches, so this watches UIKit's touches directly (see IOSPointerInput.mm).
//  Also keeps mouse hover events from disturbing touches that are in progress, makes trackpad scrolling and
//  pinching behave as they do on a mac, and reports how big each finger's contact with the screen is.
//

#pragma once

#include <functional>

namespace IOSPointerInput
{
   //receives a trackpad pinch, as a position in the view and the scale change since the previous call
   using MagnifyHandler = std::function<void(float x, float y, float scaleFactor)>;

   //starts watching touches on the supplied UIView. safe to call repeatedly
   void Install(void* nativeView, MagnifyHandler onTrackpadMagnify);

   //whether the most recent press came from a mouse or trackpad. UIKit shows touches to gesture recognizers
   //before the view, so this is already up to date when juce delivers the corresponding mouseDown
   bool WasLastPressFromPointer();

   //pairs juce's touch index with the finger nearest to that position (in the view's points), for the size lookups.
   //call it when juce delivers the touch's mouseDown
   void AssociateTouch(int touchIndex, float viewX, float viewY);

   //the radius of a finger's contact with the screen in points, which grows as the finger presses harder and
   //flattens. UIKit reports it in coarse steps. -1 if the touch is unknown, or has ended
   float GetTouchRadius(int touchIndex);

   double GetTouchStartTime(int touchIndex); //when the touch began, in seconds since boot, also after it ends. -1 if unknown
}
