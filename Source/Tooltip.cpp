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
//  Tooltip.cpp
//  Bespoke
//

#include "Tooltip.h"
#include "SynthGlobals.h"

Tooltip::Layout Tooltip::Measure(const std::string& text, const Style& style)
{
   const ofRectangle bounds = gFont.GetStringWrapBounds(text, style.mFontSize, style.mMaxWidth);

   Layout layout;
   layout.mSize.set(bounds.width + style.mPadding * 2, bounds.height + style.mPadding * 2);
   layout.mTextOffset.set(style.mPadding - bounds.x, style.mPadding - bounds.y);
   return layout;
}

void Tooltip::DrawBox(const std::string& text, ofVec2f boxPos, const Layout& layout, const Style& style)
{
   ofPushStyle();

   ofFill();
   ofSetColor(50, 50, 50, style.mBackgroundAlpha);
   ofRect(boxPos.x, boxPos.y, layout.mSize.x, layout.mSize.y, style.mCornerRadius);

   ofNoFill();
   ofSetLineWidth(1);
   ofSetColor(255, 255, 255, 180);
   ofRect(boxPos.x, boxPos.y, layout.mSize.x, layout.mSize.y, style.mCornerRadius);

   ofSetColor(255, 255, 255);
   gFont.DrawStringWrap(text, style.mFontSize, boxPos.x + layout.mTextOffset.x, boxPos.y + layout.mTextOffset.y, style.mMaxWidth);

   ofPopStyle();
}
