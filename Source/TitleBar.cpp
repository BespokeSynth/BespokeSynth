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
//  TitleBar.cpp
//  Bespoke
//
//  Created by Ryan Challinor on 11/30/14.
//
//

#include "TitleBar.h"
#include "ModularSynth.h"
#include "SynthGlobals.h"
#include "Profiler.h"
#include "ModuleFactory.h"
#include "ModuleSaveDataPanel.h"
#include "HelpDisplay.h"
#include "Prefab.h"
#include "UserPrefsEditor.h"
#include "UIControlMacros.h"
#include "VSTPlugin.h"
#include "VSTScanner.h"
#include "MidiController.h"
#include "WelcomeScreen.h"
#include "QuickSpawnMenu.h"

#include "juce_audio_devices/juce_audio_devices.h"

TitleBar* TheTitleBar = nullptr;

//static
bool TitleBar::sShowInitialHelpOverlay = true;

namespace
{
   const std::string kManagePluginsLabel = "manage plugins...";
   const std::string kPluginsDropdownLabel = "plugins:";
   constexpr float kResizeHandleWidth = 100;
   constexpr float kResizeHandleHeight = 13;
   constexpr float kResizeHandleMarginY = 5;
}

SpawnList::SpawnList(IDropdownListener* owner, int x, int y, std::string label, ModuleCategory moduleCategory, bool showDecorators)
: mLabel(label)
, mOwner(owner)
, mPos(x, y)
, mModuleCategory(moduleCategory)
, mShowDecorators(showDecorators)
{
}

void SpawnList::SetList(std::vector<ModuleFactory::Spawnable> spawnables)
{
   if (mSpawnList == nullptr)
      mSpawnList = new DropdownList(mOwner, mLabel.c_str(), mPos.x, mPos.y, &mSpawnIndex);

   mSpawnList->Clear();
   mSpawnList->SetUnknownItemString(mLabel);
   mSpawnables = spawnables;
   for (int i = 0; i < mSpawnables.size(); ++i)
   {
      std::string name = mSpawnables[i].mLabel;
      if (mShowDecorators && !mSpawnables[i].mDecorator.empty())
         name += " " + mSpawnables[i].mDecorator;
      if (TheSynth->GetModuleFactory()->IsExperimental(name))
         name += " (exp.)";
      mSpawnList->AddLabel(name, i);
      if (mSpawnables[i].mSpawnMethod == ModuleFactory::SpawnMethod::Module && ModuleFactory::IsMutablePort(mSpawnables[i].mLabel))
         mSpawnList->SetShowMutablePortIcon(i, true);
   }
}

namespace
{
   ofVec2f kModuleGrabOffset(-40, 10);
}

void SpawnList::OnSelection(DropdownList* list)
{
   if (list == mSpawnList)
   {
      IDrawableModule* module = Spawn(mSpawnIndex);
      if (module != nullptr)
         TheSynth->SetMoveModule(module, kModuleGrabOffset.x, kModuleGrabOffset.y, true);
      mSpawnIndex = -1;
   }
}

IDrawableModule* SpawnList::Spawn(int index)
{
   if (mLabel == kPluginsDropdownLabel && index == 0)
   {
      TheTitleBar->ManagePlugins();
      return nullptr;
   }

   IDrawableModule* module = TheSynth->SpawnModuleOnTheFly(mSpawnables[index], TheSynth->GetMouseX(TheSynth->GetRootContainer()) + kModuleGrabOffset.x, TheSynth->GetMouseY(TheSynth->GetRootContainer()) + kModuleGrabOffset.y);

   return module;
}

void SpawnList::Draw()
{
   float x, y;
   mSpawnList->GetPosition(x, y, true);
   //DrawTextNormal(mLabel,x,y-2);
   mSpawnList->Draw();
}

void SpawnList::SetPosition(int x, int y)
{
   mSpawnList->SetPosition(x, y);
}

TitleBar::TitleBar()
: mSpawnLists(this)
{
   assert(TheTitleBar == nullptr);
   TheTitleBar = this;

   mHelpDisplay = dynamic_cast<HelpDisplay*>(HelpDisplay::Create());
   mHelpDisplay->SetTypeName("helpdisplay", kModuleCategory_Other);

   mMenuPopup.SetTypeName("menupopup", kModuleCategory_Other);
   mMenuPopup.SetName("menupopup");

   SetShouldDrawOutline(false);
}

void TitleBar::CreateUIControls()
{
   IDrawableModule::CreateUIControls();
   UIBLOCK(140, 1);
   BUTTON_SIZE(mMenuButton, "menu", 50, 32);
   ENDUIBLOCK0();

   mSpawnButton = new ClickButton(this, "spawn", 195, 1);
   mSpawnButton->SetDimensions(50, 32);
   mTouchModeSelector = new RadioButton(this, "touch mode", 250, 1, (int*)&mTouchMode, kRadioHorizontal);
   mTouchModeSelector->AddLabel("click", (int)TouchInteractionMode::Click);
   mTouchModeSelector->AddLabel("pan/zoom", (int)TouchInteractionMode::PanZoom);
   mTouchModeSelector->AddLabel("repatch", (int)TouchInteractionMode::Repatch);
   mTouchModeSelector->AddLabel("interface", (int)TouchInteractionMode::Interface);
   mTouchModeSelector->SetElementHeight(32);
   mDeleteButton = new ClickButton(this, "delete", 400, 1);
   mDeleteButton->SetDimensions(50, 32);

   mDisplayHelpButton = new ClickButton(this, " ? ", 380, 1);
   mPlayPauseButton = new ClickButton(this, "play/pause", 300, 1, ButtonDisplayStyle::kPause);
   mLoadLayoutDropdown = new DropdownList(this, "load layout", 140, 20, &mLoadLayoutIndex);
   mSaveLayoutButton = new ClickButton(this, "save layout", 280, 19);

   mLoadLayoutDropdown->SetShowing(false);
   mSaveLayoutButton->SetShowing(false);

   mHelpDisplay->CreateUIControls();

   ListLayouts();

   mMenuPopup.CreateUIControls();
}

TitleBar::~TitleBar()
{
   assert(TheTitleBar == this);
   TheTitleBar = nullptr;
}

void TitleBar::ManagePlugins()
{
   if (mPluginListWindow == nullptr)
      mPluginListWindow.reset(new PluginListWindow(TheSynth->GetAudioPluginFormatManager(), this));

   mPluginListWindow->toFront(true);
}

bool TitleBar::IsManagePluginsItem(const ModuleFactory::Spawnable& spawnable) const
{
   return spawnable.mSpawnMethod == ModuleFactory::SpawnMethod::Module && spawnable.mLabel == kManagePluginsLabel;
}

void TitleBar::OnWindowClosed()
{
   mPluginListWindow.reset(nullptr);

   TheSynth->GetKnownPluginList().createXml()->writeTo(juce::File(ofToDataPath("vst/found_vsts.xml")));
}

SpawnListManager::SpawnListManager(IDropdownListener* owner)
: mInstrumentModules(owner, 500, 16, "instruments:", kModuleCategory_Instrument, true)
, mNoteModules(owner, 0, 0, "note effects:", kModuleCategory_Note, true)
, mSynthModules(owner, 0, 0, "synths:", kModuleCategory_Synth, true)
, mAudioModules(owner, 0, 0, "audio effects:", kModuleCategory_Audio, true)
, mModulatorModules(owner, 0, 0, "modulators:", kModuleCategory_Modulator, true)
, mPulseModules(owner, 0, 0, "pulse:", kModuleCategory_Pulse, true)
, mPlugins(owner, 0, 0, kPluginsDropdownLabel, kModuleCategory_Synth, true)
, mOtherModules(owner, 0, 0, "other:", kModuleCategory_Other, true)
, mPrefabs(owner, 0, 0, "prefabs:", kModuleCategory_Other, false)
{
}

void SpawnListManager::SetModuleFactory(ModuleFactory* factory)
{
   mInstrumentModules.SetList(factory->GetSpawnableModules(kModuleCategory_Instrument));
   mNoteModules.SetList(factory->GetSpawnableModules(kModuleCategory_Note));
   mSynthModules.SetList(factory->GetSpawnableModules(kModuleCategory_Synth));
   mAudioModules.SetList(factory->GetSpawnableModules(kModuleCategory_Audio));
   mModulatorModules.SetList(factory->GetSpawnableModules(kModuleCategory_Modulator));
   mPulseModules.SetList(factory->GetSpawnableModules(kModuleCategory_Pulse));
   mOtherModules.SetList(factory->GetSpawnableModules(kModuleCategory_Other));

   SetUpPluginsDropdown();
   SetUpPrefabsDropdown();

   mDropdowns.push_back(&mInstrumentModules);
   mDropdowns.push_back(&mNoteModules);
   mDropdowns.push_back(&mSynthModules);
   mDropdowns.push_back(&mAudioModules);
   mDropdowns.push_back(&mModulatorModules);
   mDropdowns.push_back(&mPulseModules);
#if BESPOKE_PLUGIN_HOSTING_SUPPORT
   mDropdowns.push_back(&mPlugins);
#else
   mPlugins.GetList()->SetShowing(false); //nothing to list, and "manage plugins..." would open a scanner with no formats
#endif
   mDropdowns.push_back(&mOtherModules);
   mDropdowns.push_back(&mPrefabs);
}

void SpawnListManager::SetUpPrefabsDropdown()
{
   std::vector<ModuleFactory::Spawnable> prefabs;
   ModuleFactory::GetPrefabs(prefabs);
   mPrefabs.SetList(prefabs);
}

void SpawnListManager::SetUpPluginsDropdown()
{
   std::vector<ModuleFactory::Spawnable> list;

   ModuleFactory::Spawnable scanDummy;
   scanDummy.mLabel = kManagePluginsLabel;
   list.push_back(scanDummy);

   std::vector<juce::PluginDescription> recentPlugins;
   VSTLookup::GetRecentPlugins(recentPlugins, 8);
   for (auto& pluginDesc : recentPlugins)
   {
      ModuleFactory::Spawnable spawnable{};
      spawnable.mLabel = pluginDesc.name.toStdString();
      spawnable.mDecorator = "[" + ModuleFactory::Spawnable::GetPluginLabel(pluginDesc) + "]";
      spawnable.mPluginDesc = pluginDesc;
      spawnable.mSpawnMethod = ModuleFactory::SpawnMethod::Plugin;
      list.push_back(spawnable);
   }

   std::vector<juce::PluginDescription> vsts;
   VSTLookup::GetAvailableVSTs(vsts);
   for (auto& pluginDesc : vsts)
   {
      ModuleFactory::Spawnable spawnable{};
      spawnable.mLabel = pluginDesc.name.toStdString();
      spawnable.mDecorator = "[" + ModuleFactory::Spawnable::GetPluginLabel(pluginDesc) + "]";
      spawnable.mPluginDesc = pluginDesc;
      spawnable.mSpawnMethod = ModuleFactory::SpawnMethod::Plugin;
      list.push_back(spawnable);
   }

   mPlugins.SetList(list);
   mPlugins.GetList()->ClearSeparators();
   mPlugins.GetList()->AddSeparator(1);
   if (!recentPlugins.empty())
      mPlugins.GetList()->AddSeparator((int)recentPlugins.size() + 1);
}

void TitleBar::ListLayouts()
{
   mLoadLayoutDropdown->Clear();

   int layoutIdx = 0;
   for (const auto& entry : juce::RangedDirectoryIterator{ juce::File{ ofToDataPath("layouts") }, false, "*.json" })
   {
      const auto& file = entry.getFile();
      mLoadLayoutDropdown->AddLabel(file.getFileNameWithoutExtension().toRawUTF8(), layoutIdx);

      if (file.getRelativePathFrom(juce::File{ ofToDataPath("") }).toStdString() == TheSynth->GetLoadedLayout())
         mLoadLayoutIndex = layoutIdx;

      ++layoutIdx;
   }

   mSaveLayoutButton->PositionTo(mLoadLayoutDropdown, kAnchor_Right);
}

void TitleBar::Poll()
{
   UpdateSafeAreaInsets();
   mHelpDisplay->Poll();

   //the touch mode selector only exists in touch input mode, so don't leave a mode on that can't be switched off
   if (!UserPrefs.touch_input_mode.Get() && TheSynth->GetTouchInteractionMode() != TouchInteractionMode::Click)
      TheSynth->SetTouchInteractionMode(TouchInteractionMode::Click);
   mTouchMode = TheSynth->GetTouchInteractionMode();
}

void TitleBar::OnClicked(float x, float y, bool right)
{
   IDrawableModule::OnClicked(x, y, right);

   if (right)
      return;

   if (mLeftCornerHovered)
      TheSynth->GetLocationZoomer()->EnterVanityPanningMode();

   float w, h;
   GetModuleDimensions(w, h);
   if (x > w - GetSideMargin() - kResizeHandleWidth && y > h - kResizeHandleHeight)
   {
      mIsDraggingSize = true;
      mDragEdgeYOffset = h - y;
   }

   sShowInitialHelpOverlay = false;
}

void TitleBar::MouseReleased()
{
   mIsDraggingSize = false;
}

bool TitleBar::MouseMoved(float x, float y)
{
   IDrawableModule::MouseMoved(x, y);

   if (x < 130 + GetSideMargin() && y < 36)
      mLeftCornerHovered = true;
   else
      mLeftCornerHovered = false;

   if (mIsDraggingSize)
   {
      if (mSpecifiedHeight == -1)
         mSpecifiedHeight = GetFullHeight();

      mSpecifiedHeight = y + mDragEdgeYOffset;

      if (mSpecifiedHeight > GetFullHeight()) //maxed out
         mSpecifiedHeight = -1;
   }

   return false;
}

float TitleBar::GetPixelWidth() const
{
   return ofGetWidth() / GetOwningContainer()->GetDrawScale();
}

//keeps the title bar's contents clear of screen areas that might be cut off, like the rounded corners of phone screens.
//iOS doesn't expose the corner radius, so this uses the screen's safe area insets, which cover the corners (and notches)
//for the full height of the screen. the title bar only spans the top of the corners, so by default it uses a fraction of them
float TitleBar::GetSideMargin() const
{
   return std::max(mLeftSafeAreaInset, mRightSafeAreaInset) * UserPrefs.safe_area_margin.Get() / GetOwningContainer()->GetDrawScale();
}

void TitleBar::UpdateSafeAreaInsets()
{
   if (auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
   {
      mLeftSafeAreaInset = display->safeAreaInsets.getLeft();
      mRightSafeAreaInset = display->safeAreaInsets.getRight();
   }
   else
   {
      mLeftSafeAreaInset = 0;
      mRightSafeAreaInset = 0;
   }
}

void TitleBar::DrawModule()
{
   ofSetColor(255, 255, 255);

   const float margin = GetSideMargin();
   bool hideElements = mSpecifiedHeight >= 0 && mSpecifiedHeight < 29;

   if (!hideElements)
   {
      ofPushStyle();
      if (gHoveredModule == this && mLeftCornerHovered)
         ofSetColor(ofColor::lerp(ofColor::black, ofColor::white, ofMap(sin(gTime / 1000 * PI * 2), -1, 1, .7f, .9f)));
      DrawTextBold("bespoke", 2 + margin, 28, 34);
#if BESPOKE_NIGHTLY && !BESPOKE_SUPPRESS_NIGHTLY_LABEL
      DrawTextNormal("nightly", 90 + margin, 35, 8);
#endif
#if DEBUG
      ofFill();
      ofSetColor(0, 0, 0, 180);
      ofRect(13 + margin, 12, 90, 17);
      ofSetColor(255, 0, 0);
      DrawTextBold("debug build", 17 + margin, 25, 17);
#endif
      ofPopStyle();
   }

   std::string info;
   if (TheSynth->GetMoveModule())
      info += " (moving module \"" + std::string(TheSynth->GetMoveModule()->Name()) + "\")";
   if (IKeyboardFocusListener::GetActiveKeyboardFocus())
      info += " (entering text)";

   float pixelWidth = GetPixelWidth() - margin; //the right edge to lay out against

   DrawTextRightJustify(info, pixelWidth - 140, 32);

   const bool touchInputMode = UserPrefs.touch_input_mode.Get();

   mMenuButton->SetShowing(!hideElements);
   mSpawnButton->SetShowing(!hideElements && touchInputMode);
   mTouchModeSelector->SetShowing(!hideElements && touchInputMode);
   mPlayPauseButton->SetShowing(!hideElements);
   mDisplayHelpButton->SetShowing(!hideElements);
   for (auto* spawnList : mSpawnLists.GetDropdowns())
      spawnList->GetList()->SetShowing(!hideElements && !touchInputMode);

   mMenuButton->SetPosition(140 + margin, 1);
   mLoadLayoutDropdown->SetPosition(140 + margin, 20);
   mSaveLayoutButton->SetPosition(280 + margin, 19);
   mMenuButton->Draw();
   mSpawnButton->SetPosition(195 + margin, 1);
   mSpawnButton->Draw();
   mTouchModeSelector->SetPosition(250 + margin, 1);
   mTouchModeSelector->Draw();
   mDeleteButton->SetShowing(!hideElements && touchInputMode && !TheSynth->GetGroupSelectedModules().empty());
   ofRectangle touchModeRect = mTouchModeSelector->GetRect(true);
   mDeleteButton->SetPosition(touchModeRect.getMaxX() + 5, 1);
   mDeleteButton->Draw();
   mSaveLayoutButton->Draw();
   mLoadLayoutDropdown->Draw();
   mPlayPauseButton->Draw();

   float startX = 200 + margin;
   float startY = 2;

   bool newline = true;
   mNumDropdownRows = 0;
   float x = startX;
   float y = startY;
   for (auto* spawnList : mSpawnLists.GetDropdowns())
   {
      if (touchInputMode)
         break;

      if (newline)
      {
         newline = false;
         ++mNumDropdownRows;
      }

      spawnList->SetPosition(x, y);
      float w, h;
      spawnList->GetList()->GetDimensions(w, h);
      x += w + 5;

      if (x >= pixelWidth - 260)
      {
         x = startX;
         y += 18;
         newline = true;
      }
   }

   //temporarily fake the module type to get the colors we want for each dropdown
   auto type = GetModuleCategory();
   for (auto* spawnList : mSpawnLists.GetDropdowns())
   {
      mModuleCategory = spawnList->GetCategory();
      spawnList->Draw();
   }
   mModuleCategory = type;

   mDisplayHelpButton->SetPosition(pixelWidth - 20, 4);
   mDisplayHelpButton->Draw();
   if (TheSynth->IsAudioPaused())
      mPlayPauseButton->SetDisplayStyle(ButtonDisplayStyle::kPlay);
   else
      mPlayPauseButton->SetDisplayStyle(ButtonDisplayStyle::kPause);
   mPlayPauseButton->SetPosition(mDisplayHelpButton->GetPosition(true).x - mPlayPauseButton->GetRect().width - 5, 4);
   mPlayPauseButton->Draw();

   if (!hideElements)
   {
      auto DrawReadout = [](std::string label, std::string value, std::string highWatermarkValue, float right, float y)
      {
         float highWatermarkValueWidth = gFontFixedWidth.GetStringWidth(highWatermarkValue, 13);
         float valueWidth = gFontFixedWidth.GetStringWidth(value, 13);
         DrawTextRightJustify(label, right - highWatermarkValueWidth - 3, y);
         gFontFixedWidth.DrawString(value, 13, right - valueWidth, y);
      };

      float usage = TheSynth->GetAudioDeviceManager().getCpuUsage();
      std::string fpsString = ofToString(ofGetFrameRate(), 0);
      std::string cpuString = ofToString(usage * 100, 1);

      static std::string sHighWatermarkFpsString = "";
      static std::string sHighWatermarkCpuString = "";
      static double sHighWatermarkFpsTime = 0.0;
      static double sHighWatermarkCpuTime = 0.0;

      if (fpsString.length() >= sHighWatermarkFpsString.length() || sHighWatermarkFpsTime + 1000 < gTime)
      {
         sHighWatermarkFpsString = fpsString;
         sHighWatermarkFpsTime = gTime;
      }

      if (cpuString.length() >= sHighWatermarkCpuString.length() || sHighWatermarkCpuTime + 1000 < gTime)
      {
         sHighWatermarkCpuString = cpuString;
         sHighWatermarkCpuTime = gTime;
      }

      ofSetColor(255, 255, 255);
      DrawReadout("fps:", fpsString, sHighWatermarkFpsString, mPlayPauseButton->GetRect(true).x - 3, 17);
      if (usage > 1)
         ofSetColor(255, 150, 150);
      DrawReadout("audio cpu:", cpuString, sHighWatermarkCpuString, pixelWidth - 5, 33);
   }

   if (mSpecifiedHeight != -1 || mNumDropdownRows >= 3)
   {
      ofPushStyle();
      ofSetColor(255, 255, 255, 64);
      ofFill();
      float w, h;
      GetDimensions(w, h);
      ofRect(w - kResizeHandleWidth - GetSideMargin(), h - kResizeHandleHeight + kResizeHandleMarginY, kResizeHandleWidth - 10, kResizeHandleHeight - kResizeHandleMarginY * 2, kResizeHandleHeight - kResizeHandleMarginY * 2 - 1);
      ofPopStyle();
   }
}

void TitleBar::DrawModuleUnclipped()
{
   if (mPluginListWindow != nullptr)
   {
      ofPushStyle();
      ofSetColor(255, 255, 255);
      float titleBarWidth, titleBarHeight;
      TheTitleBar->GetDimensions(titleBarWidth, titleBarHeight);
      float x = 100;
      float y = 50 + titleBarHeight;
      gFontBold.DrawString("please close plugin manager to continue", 48, x, y);
      ofPopStyle();
      return;
   }

   float displayMessageCooldown = 1 - ofClamp((gTime - mDisplayMessageTime) / 1000, 0, 1);
   if (displayMessageCooldown > 0)
   {
      ofPushStyle();
      ofSetColor(255, 255, 255, displayMessageCooldown * 255);
      float titleBarWidth, titleBarHeight;
      TheTitleBar->GetDimensions(titleBarWidth, titleBarHeight);
      float x = 100;
      float y = 40 + titleBarHeight;
      gFontBold.DrawString(mDisplayMessage, 48, x, y);
      ofPopStyle();
   }

   if (int deviceRate = TheSynth->GetResamplingDeviceSampleRate(); deviceRate > 0)
   {
      ofPushStyle();
      ofSetColor(ofColor::yellow);
      float titleBarWidth, titleBarHeight;
      TheTitleBar->GetDimensions(titleBarWidth, titleBarHeight);
      DrawTextNormal("warning: resampling " + ofToString(gSampleRate / UserPrefs.oversampling.Get()) + " to " + ofToString(deviceRate) + " for the audio device", 5 + GetSideMargin(), titleBarHeight + 14);
      ofPopStyle();
   }

   if (sShowInitialHelpOverlay)
   {
      ofPushStyle();
      ofSetColor(255, 255, 255);
      std::string text = "click ? to view help and toggle tooltips";
      float size = 26;
      float titleBarWidth, titleBarHeight;
      TheTitleBar->GetDimensions(titleBarWidth, titleBarHeight);
      ofRectangle helpButtonRect = mDisplayHelpButton->GetRect(true);
      float x = helpButtonRect.getCenter().x;
      float y = helpButtonRect.getCenter().y + 15 + titleBarHeight;
      gFontBold.DrawString(text, size, x - gFontBold.GetStringWidth(text, size) - 15 * GetOwningContainer()->GetDrawScale(), y);
      ofSetLineWidth(2);
      float scale = GetOwningContainer()->GetDrawScale();
      ofLine(x - 10, y - 6 * scale, x, y - 6 * scale);
      ofLine(x, y - 6 * scale, x, y - 18 * scale);
      ofLine(x - 3 * scale, y - 15 * scale, x, y - 18 * scale);
      ofLine(x + 3 * scale, y - 15 * scale, x, y - 18 * scale);
      ofPopStyle();
   }

   //midicontroller
   {
      const float kDisplayMs = 500;
      std::string displayString;

      IUIControl* drawControl = nullptr;
      if (gTime < MidiController::sLastBoundControlTime + kDisplayMs)
      {
         drawControl = MidiController::sLastBoundUIControl;
         if (drawControl != nullptr)
            displayString = drawControl->Path() + " bound!";
      }
      else if (gTime < MidiController::sLastConnectedActivityTime + kDisplayMs)
      {
         drawControl = MidiController::sLastActivityUIControl;
         if (drawControl != nullptr)
            displayString = drawControl->Path(false, true) + ": " + drawControl->GetDisplayValue(drawControl->GetValue());
      }

      if (!displayString.empty() && drawControl != nullptr)
      {
         ofPushStyle();
         ofFill();
         ofVec2f pos(50, ofGetHeight() / GetOwningContainer()->GetDrawScale() - 100);
         const float kWidth = 600;
         const float kHeight = 70;
         ofSetColor(80, 80, 80, 150);
         ofRect(pos.x, pos.y, kWidth, kHeight);
         ofSetColor(120, 120, 120, 150);
         ofRect(pos.x, pos.y, kWidth * drawControl->GetMidiValue(), kHeight);
         ofSetColor(255, 255, 255);
         DrawTextBold(displayString, pos.x + 20, pos.y + 50, 38);
         ofPopStyle();
      }
   }
}

void TitleBar::DisplayTemporaryMessage(std::string message)
{
   mDisplayMessage = message;
   mDisplayMessageTime = gTime;
}

float TitleBar::GetFullHeight() const
{
   return std::max(mNumDropdownRows, 2) * 18;
}

void TitleBar::GetModuleDimensions(float& width, float& height)
{
   width = ofGetWidth() / GetOwningContainer()->GetDrawScale() + 5;
   if (mSpecifiedHeight > 0)
      height = std::min(mSpecifiedHeight, GetFullHeight());
   else
      height = GetFullHeight();
}

void TitleBar::CheckboxUpdated(Checkbox* checkbox, double time)
{
}

void TitleBar::DropdownClicked(DropdownList* list)
{
   sShowInitialHelpOverlay = false;

   RefreshSpawnList(list);
}

void TitleBar::RefreshSpawnList(DropdownList* list)
{
   if (list == mSpawnLists.mPlugins.GetList())
      mSpawnLists.SetUpPluginsDropdown();

   if (list == mSpawnLists.mPrefabs.GetList())
      mSpawnLists.SetUpPrefabsDropdown();
}

void TitleBar::DropdownUpdated(DropdownList* list, int oldVal, double time)
{
   if (list == mLoadLayoutDropdown)
   {
      std::string layout = mLoadLayoutDropdown->GetLabel(mLoadLayoutIndex);
      TheSynth->LoadLayoutFromFile(ofToDataPath("layouts/" + layout + ".json"));
      return;
   }

   for (auto* spawnList : mSpawnLists.GetDropdowns())
      spawnList->OnSelection(list);
}

void TitleBar::ButtonClicked(ClickButton* button, double time)
{
   sShowInitialHelpOverlay = false;

   if (button == mSaveLayoutButton)
   {
      if (GetKeyModifiers() == kModifier_Shift)
         TheSynth->SaveLayoutAsPopup();
      else
         TheSynth->SaveLayout();
   }
   if (button == mDisplayHelpButton)
      ShowHelp();
   if (button == mMenuButton)
   {
      auto buttonRect = mMenuButton->GetRect();
      mMenuPopup.SetOwningContainer(GetOwningContainer());
      mMenuPopup.SetPosition(buttonRect.x, buttonRect.y + buttonRect.height + 2);
      mMenuPopup.UpdateLayout();
      TheSynth->PushModalFocusItem(&mMenuPopup);
   }
   if (button == mPlayPauseButton)
      TheSynth->SetAudioPaused(!TheSynth->IsAudioPaused());
   if (button == mDeleteButton)
      TheSynth->DeleteGroupSelectedModules();
   if (button == mSpawnButton)
   {
      if (TheQuickSpawnMenu->IsShowing())
      {
         TheQuickSpawnMenu->Hide();
      }
      else
      {
         float titleBarWidth, titleBarHeight;
         GetDimensions(titleBarWidth, titleBarHeight);
         TheQuickSpawnMenu->ShowSpawnCategoriesPopupAt(mSpawnButton->GetRect().x, titleBarHeight + 2);
      }
   }
}

void TitleBar::RadioButtonUpdated(RadioButton* radio, int oldVal, double time)
{
   sShowInitialHelpOverlay = false;

   if (radio == mTouchModeSelector)
      TheSynth->SetTouchInteractionMode(mTouchMode);
}

void TitleBar::ShowHelp()
{
   float x, y, w, h, butW, butH;
   mDisplayHelpButton->GetPosition(x, y);
   mDisplayHelpButton->GetDimensions(butW, butH);
   mHelpDisplay->GetDimensions(w, h);
   mHelpDisplay->SetPosition(x - w + butW, y + butH);
   mHelpDisplay->SetOwningContainer(GetOwningContainer());
   mHelpDisplay->Show();
   TheSynth->PushModalFocusItem(mHelpDisplay);
}

void NewPatchConfirmPopup::CreateUIControls()
{
   IDrawableModule::CreateUIControls();

   UIBLOCK(3, 20);
   BUTTON(mConfirmButton, "confirm");
   UIBLOCK_SHIFTRIGHT();
   UIBLOCK_SHIFTX(5);
   BUTTON(mCancelButton, "cancel");
   ENDUIBLOCK(mWidth, mHeight);
}

void NewPatchConfirmPopup::DrawModule()
{
   DrawTextNormal("clear this patch?", 3, 14);

   mConfirmButton->Draw();
   mCancelButton->Draw();
}

void NewPatchConfirmPopup::ButtonClicked(ClickButton* button, double time)
{
   if (button == mConfirmButton)
      TheSynth->ReloadInitialLayout();
   if (button == mCancelButton)
      TheSynth->PopModalFocusItem();
}

MenuPopup::MenuPopup()
{
   mNewPatchConfirmPopup.SetTypeName("newpatchconfirm", kModuleCategory_Other);
   mNewPatchConfirmPopup.SetName("newpatchconfirm");
}

void MenuPopup::CreateUIControls()
{
   const float kButtonWidth = 130;

   UIBLOCK0();
   BUTTON_SIZE(mWelcomeScreenButton, "recents", kButtonWidth, 32);
   BUTTON_SIZE(mResetLayoutButton, "new", kButtonWidth, 32);
   BUTTON_SIZE(mLoadStateButton, "load", kButtonWidth, 32);
   BUTTON_SIZE(mSaveStateButton, "save", kButtonWidth, 32);
   BUTTON_SIZE(mSaveStateAsButton, "save as", kButtonWidth, 32);
   BUTTON_SIZE(mWriteAudioButton, "write audio", kButtonWidth, 32);
   BUTTON_SIZE(mSettingsButton, "settings", kButtonWidth, 32);
   BUTTON_SIZE(mHomeButton, "move canvas home", kButtonWidth, 32);
   CHECKBOX(mEventLookaheadCheckbox, "lookahead (exp.)", &Transport::sDoEventLookahead);
   CHECKBOX(mShouldAutosaveCheckbox, "autosave", &ModularSynth::sShouldAutosave);
   CHECKBOX(mShowTooltipsCheckbox, "show tooltips", &HelpDisplay::sShowTooltips);
   ENDUIBLOCK(mWidth, mHeight);

   mControls = { mWelcomeScreenButton, mResetLayoutButton, mLoadStateButton, mSaveStateButton, mSaveStateAsButton, mWriteAudioButton, mSettingsButton, mHomeButton, mEventLookaheadCheckbox, mShouldAutosaveCheckbox, mShowTooltipsCheckbox };

   mNewPatchConfirmPopup.CreateUIControls();
}

//lay the controls out top-to-bottom, wrapping into additional columns when they would extend past the bottom of the window
void MenuPopup::UpdateLayout()
{
   const float kMargin = 3;
   const float kSpacingX = 3;
   const float kSpacingY = 2;
   const float kWindowBottomPadding = 5;

   float maxHeight = 0;
   if (GetOwningContainer() != nullptr)
      maxHeight = ofGetHeight() / GetOwningContainer()->GetDrawScale() - GetPosition(true).y - kWindowBottomPadding;

   float x = kMargin;
   float y = kMargin;
   float columnWidth = 0;
   float xMax = 0;
   float yMax = 0;
   for (auto* control : mControls)
   {
      ofVec2f dimensions = control->GetDimensions();
      //start a new column if this control would overflow, unless it's the first one in the column
      if (y > kMargin && y + dimensions.y + kSpacingY > maxHeight)
      {
         x += columnWidth + kSpacingX;
         y = kMargin;
         columnWidth = 0;
      }
      control->SetPosition(x, y);
      columnWidth = MAX(columnWidth, dimensions.x);
      xMax = MAX(xMax, x + dimensions.x);
      yMax = MAX(yMax, y + dimensions.y);
      y += dimensions.y + kSpacingY;
   }

   mWidth = xMax + kMargin;
   mHeight = yMax + kSpacingY;
}

void MenuPopup::DrawModule()
{
   UpdateLayout();

   mWelcomeScreenButton->Draw();
   mSaveStateButton->Draw();
   mSaveStateAsButton->Draw();
   mLoadStateButton->Draw();
   mResetLayoutButton->Draw();
   mWriteAudioButton->Draw();
   mSettingsButton->Draw();
   mHomeButton->Draw();
   mEventLookaheadCheckbox->Draw();
   mShouldAutosaveCheckbox->Draw();
   mShowTooltipsCheckbox->Draw();
}

void MenuPopup::ButtonClicked(ClickButton* button, double time)
{
   if (button == mSaveStateButton)
   {
      TheSynth->SaveCurrentState();
      TheSynth->PopModalFocusItem();
   }
   if (button == mSaveStateAsButton)
   {
      TheSynth->SaveStatePopup();
      TheSynth->PopModalFocusItem();
   }
   if (button == mLoadStateButton)
   {
      TheSynth->LoadStatePopup();
      TheSynth->PopModalFocusItem();
   }
   if (button == mWriteAudioButton)
   {
      TheSynth->SaveOutput();
      TheSynth->PopModalFocusItem();
   }
   if (button == mSettingsButton)
   {
      TheSynth->GetUserPrefsEditor()->Show();
      TheSynth->PopModalFocusItem();
   }
   if (button == mHomeButton)
   {
      TheSynth->GetLocationZoomer()->GoHome();
      TheSynth->PopModalFocusItem();
   }
   if (button == mResetLayoutButton)
   {
      auto buttonRect = mResetLayoutButton->GetRect();
      mNewPatchConfirmPopup.SetOwningContainer(GetOwningContainer());
      mNewPatchConfirmPopup.SetPosition(buttonRect.x, buttonRect.y + buttonRect.height + 2);
      TheSynth->PushModalFocusItem(&mNewPatchConfirmPopup);
      //TheSynth->ReloadInitialLayout();
   }
   if (button == mWelcomeScreenButton)
   {
      TheSynth->PopModalFocusItem();
      TheSynth->GetWelcomeScreen()->Show();
   }
}
