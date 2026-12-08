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

package com.ryanchallinor.bespokesynth;

import android.app.Activity;
import android.content.Context;
import android.os.Build;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewTreeObserver;
import android.view.Window;
import android.view.WindowManager;

// makes bespoke cover the whole screen: status bar and navigation bar hidden (they slide in over bespoke while swiped
// in from the edge), and drawing under the display cutout (notch), where TitleBar keeps its contents clear using the
// safe area insets.
//
// JUCE draws in its own window, added through WindowManager on top of the activity's, so both need this: the
// activity's window because JUCE sizes its window to the activity's content view, and JUCE's window because it's the
// one in front, which decides whether the system bars show. android 15+ already lays apps out edge to edge, but older
// versions put a black status bar over the top of JUCE's window, and letterbox the activity away from the cutout.
// the OpenGL surface then ends up shorter than the component it draws, and since GL draws from the bottom, the top of
// bespoke gets cut off
public class BespokeFullScreen
{
    @SuppressWarnings ("deprecation") // setSystemUiVisibility. its replacement, WindowInsetsController, is android 11+
    private static final int kSystemUiFlags = View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                                              | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                                              | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                                              | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                                              | View.SYSTEM_UI_FLAG_FULLSCREEN
                                              | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY;

    // call from the activity's onCreate, and again from onWindowFocusChanged, since android can drop the hidden bars
    // while another window has focus
    public static void applyToActivity (Activity activity)
    {
        Window window = activity.getWindow();

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P)
        {
            WindowManager.LayoutParams params = window.getAttributes();

            if (params.layoutInDisplayCutoutMode != WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES)
            {
                params.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
                window.setAttributes (params);
            }
        }

        hideSystemBars (window.getDecorView());
    }

    // call with the view of JUCE's window (its peer's native handle), once it's on screen. JUCE replaces its window's
    // layout params whenever it moves or resizes it, without the cutout mode it started with, so this puts that back
    // each time
    public static void applyToJuceWindow (final View view)
    {
        hideSystemBars (view);
        fixCutoutMode (view);

        view.getViewTreeObserver().addOnPreDrawListener (new ViewTreeObserver.OnPreDrawListener()
        {
            @Override
            public boolean onPreDraw()
            {
                hideSystemBars (view);
                fixCutoutMode (view);
                return true;
            }
        });
    }

    @SuppressWarnings ("deprecation")
    private static void hideSystemBars (View view)
    {
        if (view.getSystemUiVisibility() != kSystemUiFlags)
            view.setSystemUiVisibility (kSystemUiFlags);
    }

    private static void fixCutoutMode (View view)
    {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.P)
            return;

        ViewGroup.LayoutParams layoutParams = view.getLayoutParams();

        if (! (layoutParams instanceof WindowManager.LayoutParams) || view.getWindowToken() == null)
            return; // not in a window of its own (yet)

        WindowManager.LayoutParams params = (WindowManager.LayoutParams) layoutParams;

        if (params.layoutInDisplayCutoutMode != WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_DEFAULT)
            return; // JUCE's own (ALWAYS), or already fixed

        params.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        WindowManager windowManager = (WindowManager) view.getContext().getSystemService (Context.WINDOW_SERVICE);
        windowManager.updateViewLayout (view, params);
    }
}
