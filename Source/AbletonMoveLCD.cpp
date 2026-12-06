/**
    bespoke synth, a software modular synthesizer
    Copyright (C) 2025 Ryan Challinor (contact: awwbees@gmail.com)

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

    AbletonMoveLCD.cpp
    Created: 23 April 2025
    Author:  Ryan Challinor

  ==============================================================================
*/

#include "AbletonMoveLCD.h"
#include "ModularSynth.h"

#if BESPOKE_WINDOWS
#define _STRING_H_ 1
#define size_t uint32
#endif

#define SSFN_IMPLEMENTATION
#define SSFN_memcmp memcmp
#define SSFN_memset memset
#define SSFN_realloc realloc
#define SSFN_free free
#include "ssfn.h"

namespace
{
   ssfn_t ssfn_ctx;
   ssfn_buf_t ssfn_buf;
   ssfn_font_t* ssfn_font;
   bool ssfn_font_loaded = false; //if the font couldn't be loaded, LCDs still work, they just don't draw text

   void report_font_error(const std::string& message)
   {
      ofLog() << "lcd font: " << message;
      TheSynth->LogEvent("couldn't load the lcd font: " + message, kLogEventType_Error);
   }

   ssfn_font_t* load_file(const std::string& filename, int* size)
   {
      //read through juce rather than fopen(), which can't open non-ASCII UTF-8 paths on windows
      juce::MemoryBlock data;
      if (!juce::File(filename).loadFileAsData(data))
      {
         report_font_error("unable to open " + filename);
         return nullptr;
      }
      *size = (int)data.getSize();
      if (!*size)
      {
         report_font_error(filename + " is empty");
         return nullptr;
      }
      //ssfn_font is released with free(), so hand back a malloc'd copy
      char* fontdata = (char*)malloc(*size);
      if (!fontdata)
      {
         report_font_error("memory allocation error");
         return nullptr;
      }
      memcpy(fontdata, data.getData(), *size);
      return (ssfn_font_t*)fontdata;
   }

   //the font renderer is shared between all LCD instances, so it is loaded once and freed when the last instance goes away
   int ssfn_instance_count = 0;

   void set_up_ssfn_font()
   {
      int ret, size;

      /* initialize the normal renderer */
      memset(&ssfn_ctx, 0, sizeof(ssfn_t));
      ssfn_buf.fg = 0xFFFFFFFF;
      ssfn_buf.bg = 0;

      /* load and select a font */
      ssfn_font = load_file(ofToResourcePath("galmuri7.sfn.gz"), &size);
      if (ssfn_font == nullptr)
         return;
      ret = ssfn_load(&ssfn_ctx, ssfn_font);
      if (ret != SSFN_OK)
      {
         report_font_error(std::string("ssfn load error: ") + ssfn_error(ret));
         return;
      }
      ssfn_font_loaded = true;
   }

   void draw_ssfn_text(uint8_t* pixels, int width, int height, const char* text, int x, int y, int style = SSFN_STYLE_REGULAR, int fontSize = 12)
   {
      int ret;

      //point the shared renderer at the buffer of the LCD we're drawing to
      ssfn_buf.ptr = pixels;
      ssfn_buf.p = width * 4;
      ssfn_buf.w = width;
      ssfn_buf.h = height;

      if (!ssfn_font_loaded)
         return;

      ret = ssfn_select(&ssfn_ctx, SSFN_FAMILY_ANY, NULL, style | SSFN_STYLE_NOAA, fontSize);
      if (ret != SSFN_OK)
      {
         ofLog() << "lcd font: ssfn select error: " << ssfn_error(ret);
         return;
      }

      ssfn_buf.x = x;
      ssfn_buf.y = y;

      const char* str = text;
      while ((ret = ssfn_render(&ssfn_ctx, &ssfn_buf, str)) > 0)
         str += ret;
   }
}

AbletonMoveLCD::AbletonMoveLCD(int width, int height)
: mWidth(width)
, mHeight(height)
{
}

AbletonMoveLCD::~AbletonMoveLCD()
{
   if (mPixels != nullptr)
   {
      delete[] mPixels;

      --ssfn_instance_count;
      if (ssfn_instance_count == 0)
      {
         ssfn_free(&ssfn_ctx);
         free(ssfn_font);
         ssfn_font = nullptr;
         ssfn_font_loaded = false;
      }
   }
}

void AbletonMoveLCD::SetSize(int width, int height)
{
   assert(mPixels == nullptr); //the buffer is allocated at the size from Init()
   mWidth = width;
   mHeight = height;
}

void AbletonMoveLCD::Init()
{
   if (mPixels != nullptr)
      return; //already initialized

   mPixels = new uint8_t[GetNumDisplayPixels()];
   memset(mPixels, 0, sizeof(uint8_t) * GetNumDisplayPixels());

   if (ssfn_instance_count == 0)
      set_up_ssfn_font();
   ++ssfn_instance_count;
}

void AbletonMoveLCD::Clear()
{
   if (mPixels)
      memset(mPixels, 0, sizeof(uint8_t) * GetNumDisplayPixels());
}

void AbletonMoveLCD::DrawLCDText(const char* text, int x, int y, int style, int fontSize)
{
   if (mPixels != nullptr)
      draw_ssfn_text(mPixels, mWidth, mHeight, text, x, y, style, fontSize);
}

void AbletonMoveLCD::DrawRect(int x, int y, int width, int height, LCDDrawMode drawMode)
{
   for (int penX = x; penX < x + width && penX >= 0 && penX < mWidth; ++penX)
   {
      for (int penY = y; penY < y + height && penY >= 0 && penY < mHeight; ++penY)
      {
         if (IsFill(drawMode) || penX == x || penY == y || penX == x + width - 1 || penY == y + height - 1)
            DrawPixel(penX, penY, drawMode);
      }
   }
}

void AbletonMoveLCD::DrawArrow(int pointX, int pointY, int arrowSize, bool left, LCDDrawMode drawMode)
{
   for (int arrowX = 0; arrowX < arrowSize; ++arrowX)
   {
      for (int arrowY = 0; arrowY < arrowSize; ++arrowY)
      {
         if (arrowX == arrowY || (IsFill(drawMode) && arrowY < arrowX) || arrowX == arrowSize - 1)
         {
            DrawPixel(pointX + arrowX * (left ? 1 : -1), pointY - arrowY, drawMode);
            DrawPixel(pointX + arrowX * (left ? 1 : -1), pointY + arrowY, drawMode);
         }
      }
   }
}

void AbletonMoveLCD::DrawPixel(int x, int y, LCDDrawMode drawMode)
{
   if (x >= 0 && y >= 0 && x < mWidth && y < mHeight)
   {
      if (IsClear(drawMode))
         mPixels[(x + y * mWidth) * 4] = 0;
      else if (IsToggle(drawMode))
         mPixels[(x + y * mWidth) * 4] = mPixels[(x + y * mWidth) * 4] > 0 ? 0 : 255;
      else
         mPixels[(x + y * mWidth) * 4] = 255;
   }
}

uint8_t AbletonMoveLCD::GetPixel(int x, int y) const
{
   if (x >= 0 && y >= 0 && x < mWidth && y < mHeight)
      return mPixels[(x + y * mWidth) * 4];
   return 0;
}

int AbletonMoveLCD::GetNumDisplayPixels() const
{
   return mWidth * mHeight * 4;
}

void AbletonMoveLCD::DrawAudioBuffer(int x, int y, float width, float height, const float* buffer, float start, float end, float pos)
{
   static std::array<float, 10000> sAudioBufferMinValues;
   static std::array<float, 10000> sAudioBufferMaxValues;

   float length = end - 1 - start;

   if (length > 0)
   {
      const float kStepSize = 1;
      float samplesPerStep = length / abs(width) * kStepSize;
      start = start - (int(start) % MAX(1, int(samplesPerStep)));

      if (buffer && length > 0)
      {
         float step = width > 0 ? kStepSize : -kStepSize;
         samplesPerStep = length / width * step;

         float highestMagnitude = 0;
         for (float i = 0; abs(i) < abs(width); i += step)
         {
            float max = -999;
            float min = 999;
            int position = i / width * length + start;

            int j;
            int inc = 1 + samplesPerStep / 100;
            for (j = 0; j < samplesPerStep; j += inc)
            {
               int sampleIdx = position + j;
               max = std::max(max, buffer[sampleIdx]);
               min = std::min(min, buffer[sampleIdx]);
            }

            if (max > highestMagnitude)
               highestMagnitude = max;
            if (min < -highestMagnitude)
               highestMagnitude = -min;

            if (i < (int)sAudioBufferMinValues.size())
            {
               sAudioBufferMaxValues[i] = max;
               sAudioBufferMinValues[i] = min;
            }
         }

         float rescale = 1.0f;
         if (highestMagnitude != 0.0)
            rescale = std::clamp(1.0f / highestMagnitude, 1.0f, 10.0f);
         for (float i = 0; abs(i) < abs(width); i += step)
         {
            float max = sAudioBufferMaxValues[i];
            float min = sAudioBufferMinValues[i];

            min *= height / 2 * rescale;
            max *= height / 2 * rescale;

            if (fabsf(max - min) < .1f) //always draw something even if max == min
            {
               max += .05f;
               min -= .05f;
            }

            DrawRect(i + x, height / 2 - max + y, 1, max - min, LCDDrawMode::Toggle);
         }

         if (pos != -1)
         {
            int position = ofMap(pos, start, end, 0, width, true);
            DrawRect(position + x, y, 1, height, LCDDrawMode::Toggle);
         }
      }
   }
}
