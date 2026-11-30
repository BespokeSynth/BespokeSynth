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
//  Tooltip.h
//  Bespoke
//
//  Shared tooltip box rendering. To show a tooltip, call TheSynth->SetNextDrawTooltip() while drawing,
//  rather than drawing one directly, so that it ends up on top of everything else.
//

#pragma once

#include <string>
#include "OpenFrameworksPort.h"

namespace Tooltip
{
   struct Style
   {
      float mFontSize{ 13 };
      float mMaxWidth{ 300 };
      float mPadding{ 3 };
      float mCornerRadius{ 3 };
      float mBackgroundAlpha{ 180 };
   };

   struct Layout
   {
      ofVec2f mSize; //of the box, including padding
      ofVec2f mTextOffset; //where the text origin sits relative to the box's top-left
   };

   Layout Measure(const std::string& text, const Style& style = Style());
   void DrawBox(const std::string& text, ofVec2f boxPos, const Layout& layout, const Style& style = Style());
}
