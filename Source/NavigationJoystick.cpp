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

    NavigationJoystick.cpp
    Created: 19 Dec 2026
    Author:  Ryan Challinor

  ==============================================================================
*/

#include "NavigationJoystick.h"
#include "Minimap.h"
#include "ModularSynth.h"
#include "SynthGlobals.h"
#include "TitleBar.h"
#include "UserPrefs.h"

#include "juce_gui_basics/juce_gui_basics.h"

namespace
{
   //these get multiplied by the navigation_joystick_scale pref
   const float kSize = 110;
   const float kPanHandleSize = 46;
   const float kZoomHandleWidth = 100;
   const float kZoomHandleHeight = 22;
   const float kInset = 5; //gap between the fully pushed handle and the edge
   const float kSecondFingerMargin = 25; //the second finger can land a bit outside, since two fingers barely fit

   const float kScreenMargin = 10;
   const float kPanScreensPerSecond = 0.6f; //when fully pushed
   const float kZoomFactorPerSecond = 4;
   const float kDeadZone = .05f;

   const double kTapMaxMs = 250; //how long a tap can be held
   const double kDoubleTapMaxGapMs = 300; //between the first tap lifting and the second landing
   const float kTapMaxMovement = 10; //gets multiplied by the navigation_joystick_scale pref

   float TapMaxMovementSq()
   {
      const float movement = kTapMaxMovement * UserPrefs.navigation_joystick_scale.Get();
      return movement * movement;
   }

   //finer control near the center
   float ApplyResponse(float deflection)
   {
      float amount = ofClamp((fabsf(deflection) - kDeadZone) / (1 - kDeadZone), 0, 1);
      return copysignf(powf(amount, 1.5f), deflection);
   }
}

NavigationJoystick::NavigationJoystick()
{
   SetShouldDrawOutline(false);
   SetShowing(false);
   TheSynth->AddTouchListener(this);
}

NavigationJoystick::~NavigationJoystick()
{
   if (TheSynth != nullptr)
      TheSynth->RemoveTouchListener(this);
}

void NavigationJoystick::GetDimensions(float& width, float& height)
{
   width = kSize * UserPrefs.navigation_joystick_scale.Get();
   height = width;
}

void NavigationJoystick::UpdatePosition()
{
   const auto corner = (NavigationJoystickCorner)UserPrefs.navigation_joystick_corner.GetIndex();
   const bool isTop = corner == NavigationJoystickCorner::TopRight || corner == NavigationJoystickCorner::TopLeft;
   const bool isLeft = corner == NavigationJoystickCorner::TopLeft || corner == NavigationJoystickCorner::BottomLeft;

   const float scale = GetOwningContainer()->GetDrawScale();
   float left = kScreenMargin;
   float right = ofGetWidth() / scale - kScreenMargin;
   float top = TheTitleBar->GetRect().height + kScreenMargin;
   float bottom = ofGetHeight() / scale - kScreenMargin;
#if BESPOKE_MOBILE
   if (auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
   {
      left += display->safeAreaInsets.getLeft() * UserPrefs.safe_area_margin.Get() / scale;
      right -= display->safeAreaInsets.getRight() * UserPrefs.safe_area_margin.Get() / scale;
      bottom -= display->safeAreaInsets.getBottom() * UserPrefs.safe_area_margin.Get() / scale;
   }
#endif

   //make room for the minimap if it's in the same corner
   Minimap* minimap = TheSynth->GetMinimap();
   if (minimap != nullptr)
   {
      const auto minimapCorner = (MinimapCorner)UserPrefs.minimap_corner.GetIndex();
      const ofRectangle minimapRect = minimap->GetRect();
      if ((corner == NavigationJoystickCorner::TopRight && minimapCorner == MinimapCorner::TopRight) ||
          (corner == NavigationJoystickCorner::TopLeft && minimapCorner == MinimapCorner::TopLeft))
         top = MAX(top, minimapRect.getMaxY() + kScreenMargin);
      if ((corner == NavigationJoystickCorner::BottomRight && minimapCorner == MinimapCorner::BottomRight) ||
          (corner == NavigationJoystickCorner::BottomLeft && minimapCorner == MinimapCorner::BottomLeft))
         bottom = MIN(bottom, minimapRect.y - kScreenMargin);
   }

   float w, h;
   GetDimensions(w, h);
   SetPosition(isLeft ? left : right - w, isTop ? top : bottom - h);
}

void NavigationJoystick::Poll()
{
   const double now = juce::Time::getMillisecondCounterHiRes();
   const float deltaSeconds = ofClamp((now - mLastPollTime) / 1000, 0, .1f);
   mLastPollTime = now;

   //the interface panel either covers the canvas, or keeps it focused on one module
   const bool show = UserPrefs.touch_input_mode.Get() && !TheSynth->IsTouchInterfacePanelShowing() && !TheSynth->IsTouchInterfacePanelZoomed();
   SetShowing(show);
   if (!show)
   {
      EndAllTouches();
      return;
   }

   UpdatePosition();

   mZoomBlend = ofClamp(mZoomBlend + (IsZooming() ? 1 : -1) * deltaSeconds * 10, 0, 1);

   ofVec2f deflection = GetDeflection();
   if (IsZooming())
   {
      float zoom = -ApplyResponse(deflection.y);
      if (zoom != 0)
         TheSynth->ZoomView(powf(kZoomFactorPerSecond, zoom * deltaSeconds) - 1, !K(fromMouse));
   }
   else
   {
      //the view moves in the direction of the joystick, so the canvas moves the opposite way
      ofVec2f pan(ApplyResponse(deflection.x), ApplyResponse(deflection.y));
      float speed = MAX(ofGetWidth(), ofGetHeight()) * kPanScreensPerSecond * deltaSeconds;
      if (pan.x != 0 || pan.y != 0)
      {
         TheSynth->GetLocationZoomer()->CancelMovement();
         TheSynth->PanView(-pan.x * speed, -pan.y * speed);
      }
   }
}

ofVec2f NavigationJoystick::GetHandleSize(bool zooming) const
{
   ofVec2f size = zooming ? ofVec2f(kZoomHandleWidth, kZoomHandleHeight) : ofVec2f(kPanHandleSize, kPanHandleSize);
   return size * UserPrefs.navigation_joystick_scale.Get();
}

ofVec2f NavigationJoystick::GetHandleTravel(bool zooming) const
{
   const float scale = UserPrefs.navigation_joystick_scale.Get();
   ofVec2f handleSize = GetHandleSize(zooming);
   float maxY = (kSize * scale - handleSize.y) / 2 - kInset * scale;
   return ofVec2f(zooming ? 0 : maxY, maxY);
}

ofVec2f NavigationJoystick::GetDeflection() const
{
   const int numTouches = GetNumTouches();
   if (numTouches == 0 || (mZoomMode == ZoomMode::TwoFinger && numTouches < 2))
      return ofVec2f(0, 0);

   ofVec2f moved(0, 0);
   for (const auto& touch : mTouches)
   {
      if (touch.mTouchId != kNoTouchId)
      {
         moved.x += (touch.mPos.x - touch.mStart.x) / numTouches;
         moved.y += (touch.mPos.y - touch.mStart.y) / numTouches;
      }
   }

   ofVec2f travel = GetHandleTravel(IsZooming());
   return ofVec2f(IsZooming() ? 0 : ofClamp(moved.x / travel.x, -1, 1), ofClamp(moved.y / travel.y, -1, 1));
}

//skips the usual module frame
void NavigationJoystick::Render()
{
   if (!IsShowing())
      return;

   ofPushMatrix();
   ofTranslate(mX, mY);
   DrawModule();
   ofPopMatrix();
}

void NavigationJoystick::DrawModule()
{
   const float scale = UserPrefs.navigation_joystick_scale.Get();
   const bool active = GetNumTouches() > 0;
   float w, h;
   GetDimensions(w, h);

   ofPushStyle();

   ofFill();
   ofSetColor(0, 0, 0, 140);
   ofRect(0, 0, w, h, 18 * scale);
   ofNoFill();
   ofSetLineWidth(1);
   ofSetColor(255, 255, 255, active ? 150 : 70);
   ofRect(0, 0, w, h, 18 * scale);

   ofVec2f size = GetHandleSize(false) * (1 - mZoomBlend) + GetHandleSize(true) * mZoomBlend;
   ofVec2f travel = GetHandleTravel(IsZooming());
   ofVec2f deflection = GetDeflection();
   ofFill();
   ofSetColor(255, 255, 255, active ? 200 : 110);
   ofRect(w / 2 + deflection.x * travel.x - size.x / 2, h / 2 + deflection.y * travel.y - size.y / 2, size.x, size.y, 10 * scale);

   ofPopStyle();
}

NavigationJoystick::Touch* NavigationJoystick::FindTouch(int touchId)
{
   for (auto& touch : mTouches)
   {
      if (touch.mTouchId == touchId)
         return &touch;
   }
   return nullptr;
}

int NavigationJoystick::GetNumTouches() const
{
   int count = 0;
   for (const auto& touch : mTouches)
   {
      if (touch.mTouchId != kNoTouchId)
         ++count;
   }
   return count;
}

void NavigationJoystick::EndAllTouches()
{
   for (auto& touch : mTouches)
      touch.mTouchId = kNoTouchId;
   mZoomMode = ZoomMode::None;
}

void NavigationJoystick::StartZoom(ZoomMode mode)
{
   mZoomMode = mode;
   for (auto& touch : mTouches) //zoom relative to where the fingers are now, rather than where a pan started
      touch.mStart = touch.mPos;
}

bool NavigationJoystick::WantsTouch(float x, float y)
{
   if (!IsShowing())
      return false;

   float w, h;
   GetDimensions(w, h);
   const float margin = GetNumTouches() == 1 ? kSecondFingerMargin * UserPrefs.navigation_joystick_scale.Get() : 0;
   return x >= -margin && y >= -margin && x <= w + margin && y <= h + margin;
}

void NavigationJoystick::TouchPressed(int touchId, float x, float y)
{
   Touch* touch = FindTouch(kNoTouchId);
   if (touch == nullptr) //already have two, so ignore this one
      return;

   const double now = juce::Time::getMillisecondCounterHiRes();
   touch->mStart.set(x, y);
   touch->mPos.set(x, y);
   touch->mTouchId = touchId;
   touch->mPressTime = now;

   if (GetNumTouches() == 2)
      StartZoom(ZoomMode::TwoFinger);
   else if (mLastTapTime >= 0 && now - mLastTapTime <= kDoubleTapMaxGapMs && mLastTapPos.distanceSquared(ofVec2f(x, y)) <= TapMaxMovementSq() * 4)
      StartZoom(ZoomMode::DoubleTap); //the second tap lands as a one-finger zoom, until it lifts
}

void NavigationJoystick::TouchMoved(int touchId, float x, float y)
{
   Touch* touch = FindTouch(touchId);
   if (touch != nullptr)
      touch->mPos.set(x, y);
}

void NavigationJoystick::TouchReleased(int touchId)
{
   Touch* touch = FindTouch(touchId);
   if (touch == nullptr)
      return;

   const double now = juce::Time::getMillisecondCounterHiRes();
   //any zoom (a second finger, or this being the second tap) rules out a tap, since it lasts until every finger lifts
   const bool isTap = !IsZooming() && now - touch->mPressTime <= kTapMaxMs && touch->mPos.distanceSquared(touch->mStart) <= TapMaxMovementSq();
   mLastTapTime = isTap ? now : -1;
   mLastTapPos = touch->mStart;

   touch->mTouchId = kNoTouchId;
   if (GetNumTouches() == 0)
      mZoomMode = ZoomMode::None;
}

void NavigationJoystick::OnClicked(float x, float y, bool right)
{
   if (!right)
   {
      TouchReleased(kMouseTouchId); //in case we missed the release
      TouchPressed(kMouseTouchId, x, y);
   }
}

bool NavigationJoystick::MouseMoved(float x, float y)
{
   TouchMoved(kMouseTouchId, x, y);
   return false;
}

void NavigationJoystick::MouseReleased()
{
   TouchReleased(kMouseTouchId);
}
