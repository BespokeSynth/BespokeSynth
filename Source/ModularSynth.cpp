#include "ModularSynth.h"
#include "FileUtils.h"
#include "IAudioSource.h"
#include "OpenFrameworksPort.h"
#include "SynthGlobals.h"
#include "Scale.h"
#include "Transport.h"
#include "TextEntry.h"
#include "InputChannel.h"
#include "OutputChannel.h"
#include "TitleBar.h"
#include "LFOController.h"
#include "MidiController.h"
#include "ChaosEngine.h"
#include "ModuleSaveDataPanel.h"
#include "Profiler.h"
#include "Sample.h"
#include "FloatSliderLFOControl.h"
//#include <CoreServices/CoreServices.h>
#include "fenv.h"
#include <stdlib.h>
#include <numeric>
#include <thread>
#include "GridController.h"
#include "FileStream.h"
#include "PatchCable.h"
#include "ADSRDisplay.h"
#include "QuickSpawnMenu.h"
#include "TouchInterfacePanel.h"
#include "NavigationJoystick.h"
#include "ITouchListener.h"
#include "AudioToCV.h"
#include "ScriptModule.h"
#include "DrumPlayer.h"
#include "VSTPlugin.h"
#include "Prefab.h"
#include "HelpDisplay.h"
#include "UserPrefsEditor.h"
#include "Canvas.h"
#include "EffectChain.h"
#include "ClickButton.h"
#include "UserPrefs.h"
#include "NoteOutputQueue.h"
#include "WelcomeScreen.h"
#include "TrackOrganizer.h"

#include "juce_opengl/juce_opengl.h"
using namespace juce::gl;

#include "nanovg/nanovg.h"
#include "Tooltip.h"
#define NANOVG_GLES2_IMPLEMENTATION
#include "nanovg/nanovg_gl.h"
#include "nanovg/nanovg_gl_utils.h"

#include "juce_audio_processors/juce_audio_processors.h"
#include "juce_audio_formats/juce_audio_formats.h"

#if BESPOKE_WINDOWS
#include <windows.h>
#include <dbghelp.h>
#include <winbase.h>
#endif

ModularSynth* TheSynth = nullptr;
namespace
{
   juce::String TheClipboard;

   //developer benchmarking: with BESPOKE_BENCH_AUDIO set, see ModularSynth::RunAudioBenchmark()
   const bool kAudioBenchmarkMode = getenv("BESPOKE_BENCH_AUDIO") != nullptr;
   thread_local bool sIsBenchmarkThread = false;
}

//static
bool ModularSynth::sShouldAutosave = false;
float ModularSynth::sBackgroundLissajousR = 0.408f;
float ModularSynth::sBackgroundLissajousG = 0.245f;
float ModularSynth::sBackgroundLissajousB = 0.418f;
float ModularSynth::sBackgroundR = 0.09f;
float ModularSynth::sBackgroundG = 0.09f;
float ModularSynth::sBackgroundB = 0.09f;
float ModularSynth::sCableAlpha = 1.0f;
int ModularSynth::sLoadingFileSaveStateRev = ModularSynth::kSaveStateRev;
int ModularSynth::sLastLoadedFileSaveStateRev = ModularSynth::kSaveStateRev;
std::thread::id ModularSynth::sMainThreadId;
std::thread::id ModularSynth::sAudioThreadId;
std::thread::id ModularSynth::sRenderThreadId;

#if BESPOKE_WINDOWS
LONG WINAPI TopLevelExceptionHandler(PEXCEPTION_POINTERS pExceptionInfo);
#endif

using namespace juce;

void AtExit()
{
   TheSynth->Exit();
}

ModularSynth::ModularSynth()
{
   assert(TheSynth == nullptr);
   TheSynth = this;

#if BESPOKE_WINDOWS
   SetUnhandledExceptionFilter(TopLevelExceptionHandler);
#endif

   mAudioPluginFormatManager = std::make_unique<juce::AudioPluginFormatManager>();
   mKnownPluginList = std::make_unique<juce::KnownPluginList>();

#if JUCE_VERSION < ((8 << 16) + (0 << 8) + 11) // member-function replaced in 8.0.11
   mAudioPluginFormatManager->addDefaultFormats();
#else
   juce::addDefaultFormatsToManager(*mAudioPluginFormatManager);
#endif
}

ModularSynth::~ModularSynth()
{
   DeleteAllModules();

   delete mGlobalRecordBuffer;
   mAudioPluginFormatManager.reset();
   mKnownPluginList.reset();

   SetMemoryTrackingEnabled(false); //avoid crashes when the tracking lists themselves are deleted

   assert(TheSynth == this);
   TheSynth = nullptr;

   ScriptModule::UninitializePython();
}

void ModularSynth::CrashHandler(void*)
{
   DumpStats(true, nullptr);
}

#if BESPOKE_WINDOWS
LONG WINAPI TopLevelExceptionHandler(PEXCEPTION_POINTERS pExceptionInfo)
{
   ModularSynth::DumpStats(true, pExceptionInfo);

   return EXCEPTION_CONTINUE_SEARCH;
}
#endif

void ModularSynth::DumpStats(bool isCrash, void* crashContext)
{
   std::string filename;
   if (isCrash)
      filename = ofToDataPath(ofGetTimestampString("crash_%Y-%m-%d_%H-%M.txt"));
   else
      filename = ofToDataPath(ofGetTimestampString("stats_%Y-%m-%d_%H-%M.txt"));
   juce::File log(filename);

   if (isCrash)
   {
#if BESPOKE_WINDOWS
      if (crashContext != nullptr)
      {
         log.appendText("stack frame:\n");
         PEXCEPTION_POINTERS pExceptionInfo = (PEXCEPTION_POINTERS)crashContext;

         HANDLE process = GetCurrentProcess();
         SymInitialize(process, NULL, TRUE);

         // StackWalk64() may modify context record passed to it, so we will
         // use a copy.
         CONTEXT context_record = *pExceptionInfo->ContextRecord;
         // Initialize stack walking.
         STACKFRAME64 stack_frame;
         memset(&stack_frame, 0, sizeof(stack_frame));
#if defined(_WIN64)
         int machine_type = IMAGE_FILE_MACHINE_AMD64;
         stack_frame.AddrPC.Offset = context_record.Rip;
         stack_frame.AddrFrame.Offset = context_record.Rbp;
         stack_frame.AddrStack.Offset = context_record.Rsp;
#else
         int machine_type = IMAGE_FILE_MACHINE_I386;
         stack_frame.AddrPC.Offset = context_record.Eip;
         stack_frame.AddrFrame.Offset = context_record.Ebp;
         stack_frame.AddrStack.Offset = context_record.Esp;
#endif
         stack_frame.AddrPC.Mode = AddrModeFlat;
         stack_frame.AddrFrame.Mode = AddrModeFlat;
         stack_frame.AddrStack.Mode = AddrModeFlat;

         juce::HeapBlock<SYMBOL_INFO> symbol;
         symbol.calloc(sizeof(SYMBOL_INFO) + 256, 1);
         symbol->MaxNameLen = 255;
         symbol->SizeOfStruct = sizeof(SYMBOL_INFO);

         while (StackWalk64(machine_type,
                            GetCurrentProcess(),
                            GetCurrentThread(),
                            &stack_frame,
                            &context_record,
                            NULL,
                            &SymFunctionTableAccess64,
                            &SymGetModuleBase64,
                            NULL))
         {

            DWORD64 displacement = 0;

            if (SymFromAddr(process, (DWORD64)stack_frame.AddrPC.Offset, &displacement, symbol))
            {
               IMAGEHLP_MODULE64 moduleInfo;
               juce::zerostruct(moduleInfo);
               moduleInfo.SizeOfStruct = sizeof(moduleInfo);

               if (::SymGetModuleInfo64(process, symbol->ModBase, &moduleInfo))
                  log.appendText(String(moduleInfo.ModuleName) + String(": "));

               log.appendText(String(symbol->Name) + String(" + 0x") + String::toHexString((juce::int64)displacement) + "\n");
            }
         }
         log.appendText("\n\n\n");
      }
#endif

      log.appendText("backtrace:\n");
      log.appendText(juce::SystemStats::getStackBacktrace());
      log.appendText("\n\n\n");
   }

   log.appendText("OS: " + juce::SystemStats::getOperatingSystemName() + "\n");
   log.appendText("CPU vendor: " + juce::SystemStats::getCpuVendor() + "\n");
   log.appendText("CPU model: " + juce::SystemStats::getCpuModel() + "\n");
   log.appendText("CPU speed: " + ofToString(juce::SystemStats::getCpuSpeedInMegahertz()) + " MHz\n");
   log.appendText("num cores: " + ofToString(juce::SystemStats::getNumCpus()) + "\n");
   log.appendText("num CPUs: " + ofToString(juce::SystemStats::getNumPhysicalCpus()) + "\n");
   log.appendText("RAM: " + ofToString(juce::SystemStats::getMemorySizeInMegabytes()) + " MB\n");
   log.appendText("computer: " + juce::SystemStats::getComputerName() + "\n");
   log.appendText("language: " + juce::SystemStats::getUserLanguage() + "\n");
   log.appendText("region: " + juce::SystemStats::getUserRegion() + "\n");
   log.appendText("display language: " + juce::SystemStats::getDisplayLanguage() + "\n");
   log.appendText("description: " + juce::SystemStats::getDeviceDescription() + "\n");
   log.appendText("manufacturer: " + juce::SystemStats::getDeviceManufacturer() + "\n");
   log.appendText("build: bespoke " + GetBuildInfoString() + ")\n");
}

bool ModularSynth::IsReady()
{
   return gTime > 100;
}

void ModularSynth::Setup(juce::AudioDeviceManager* globalAudioDeviceManager, juce::AudioFormatManager* globalAudioFormatManager, juce::Component* mainComponent, juce::OpenGLContext* openGLContext)
{
   mGlobalAudioDeviceManager = globalAudioDeviceManager;
   mGlobalAudioFormatManager = globalAudioFormatManager;
   mMainComponent = mainComponent;
   mOpenGLContext = openGLContext;

   sShouldAutosave = UserPrefs.autosave.Get();

   mIOBufferSize = gBufferSize;

   mGlobalRecordBuffer = new RollingBuffer(UserPrefs.record_buffer_length_minutes.Get() * 60 * gSampleRate);
   mGlobalRecordBuffer->SetNumChannels(2);
   //channels are allocated (and zeroed) when they're first used, which would otherwise be in the first audio
   //callback. at the default length that's hundreds of MB, so do it now, before the audio device starts
   for (int ch = 0; ch < mGlobalRecordBuffer->GetRawBuffer()->NumActiveChannels(); ++ch)
      mGlobalRecordBuffer->GetRawBuffer()->GetChannel(ch);

   juce::File(ofToDataPath("savestate")).createDirectory();
   juce::File(ofToDataPath("savestate/autosave")).createDirectory();
   juce::File(ofToDataPath("recordings")).createDirectory();
   juce::File(ofToSamplePath("")).createDirectory();
   juce::File(ofToDataPath("scripts")).createDirectory();
   juce::File(ofToDataPath("internal")).createDirectory();
   juce::File(ofToDataPath("vst")).createDirectory();
   juce::File(ofToDataPath("trackorganizer")).createDirectory();

   SynthInit();

   new Transport();
   new Scale();
   TheScale->CreateUIControls();
   TheTransport->CreateUIControls();

   TheScale->Init();
   TheTransport->Init();

   if (juce::File(GetWorkspaceDataPath()).existsAsFile())
      mWorkspaceData.open(TheSynth->GetWorkspaceDataPath());

   DrumPlayer::SetUpHitDirectories();

   sBackgroundLissajousR = UserPrefs.lissajous_r.Get();
   sBackgroundLissajousG = UserPrefs.lissajous_g.Get();
   sBackgroundLissajousB = UserPrefs.lissajous_b.Get();
   sBackgroundR = UserPrefs.background_r.Get();
   sBackgroundG = UserPrefs.background_g.Get();
   sBackgroundB = UserPrefs.background_b.Get();
   sCableAlpha = UserPrefs.cable_alpha.Get();

   Time time = Time::getCurrentTime();
   if (fabsf(sBackgroundR - UserPrefs.background_r.GetDefault()) < .001f && fabsf(sBackgroundG - UserPrefs.background_g.GetDefault()) < .001f && fabsf(sBackgroundB - UserPrefs.background_b.GetDefault()) < .001f && time.getMonth() + 1 == 10 && time.getDayOfMonth() == 31)
   {
      sBackgroundLissajousR = 0.722f;
      sBackgroundLissajousG = 0.328f;
      sBackgroundLissajousB = 0.0f;
   }

   mConsoleListener = new ConsoleListener();
   mConsoleEntry = new TextEntry(mConsoleListener, "console", 0, 20, 50, mConsoleText);
   mConsoleEntry->SetRequireEnter(true);
}

void ModularSynth::LoadResources()
{
   LoadGlobalResources();

   if (!gFont.IsLoaded())
      mFatalError = "couldn't load font from " + gFont.GetFontPath() + "\nmaybe bespoke can't find your resources directory?";
}

//adds buffers up to the given counts. this can be called again if the device opens more channels later (on android,
//the input is opened once the user allows microphone access), but not while the audio callback is running
void ModularSynth::InitIOBuffers(int inputChannelCount, int outputChannelCount)
{
   while ((int)mInputBuffers.size() < inputChannelCount)
      mInputBuffers.push_back(new float[gBufferSize]);
   while ((int)mOutputBuffers.size() < outputChannelCount)
      mOutputBuffers.push_back(new float[gBufferSize]);
}

//static
std::string ModularSynth::GetUserPrefsPath()
{
   std::string filename = "userprefs.json";
   for (int i = 0; i < JUCEApplication::getCommandLineParameterArray().size(); ++i)
   {
      juce::String specified = JUCEApplication::getCommandLineParameterArray()[i];
      if (specified.endsWith(".json"))
      {
         filename = specified.toStdString();
         if (!juce::File(ofToDataPath(filename)).existsAsFile())
            TheSynth->SetFatalError("couldn't find command-line-specified userprefs file at " + ofToDataPath(filename));
         break;
      }
   }

   return ofToDataPath(filename);
}

//static
std::string ModularSynth::GetWorkspaceDataPath()
{
   std::string filename = "workspace.json";
   return ofToDataPath(filename);
}

static int sFrameCount = 0;
void ModularSynth::Poll()
{
   sMainThreadId = std::this_thread::get_id();

   if (mQueuedSaveStateInfo.mQueued && !mQueuedSaveStateInfo.mWaitingForScreenshot)
      CompleteQueuedSaveState();

   if (!HasFatalError())
   {
      if (!mInitialized && sFrameCount > 3) //let some frames render before blocking for a load
      {
         mUserPrefsEditor->CreatePrefsFileIfNonexistent();

         if (!mStartupSaveStateFile.empty())
         {
            //allow paths relative to the data folder, since its absolute path isn't easily known on iOS
            if (!juce::File::isAbsolutePath(mStartupSaveStateFile))
               mStartupSaveStateFile = ofToDataPath(mStartupSaveStateFile);
            LoadState(mStartupSaveStateFile);
            if (kAudioBenchmarkMode)
               RunAudioBenchmark();
         }
         else
            LoadLayoutFromFile(ofToDataPath(UserPrefs.layout.Get()));
         mInitialized = true;
      }

      if (mWantReloadInitialLayout)
      {
         LoadLayoutFromFile(ofToDataPath(UserPrefs.layout.Get()));
         mWantReloadInitialLayout = false;
      }
   }

   mZoomer.Update();

   if (!mIsLoadingState)
   {
      for (auto p : mExtraPollers)
         p->Poll();
      mUILayerModuleContainer.Poll();
      mModuleContainer.Poll();
   }

   if (mShowLoadStatePopup)
   {
      mShowLoadStatePopup = false;
      LoadStatePopupImp();
   }

   if (!mPendingSaveStateFile.empty())
   {
      std::string file = std::move(mPendingSaveStateFile);
      mPendingSaveStateFile.clear();
      LoadState(file);
   }

   if (mScheduledEnvelopeEditorSpawnDisplay != nullptr)
   {
      mScheduledEnvelopeEditorSpawnDisplay->SpawnEnvelopeEditor();
      mScheduledEnvelopeEditorSpawnDisplay = nullptr;
   }

   {
      static MouseCursor sCurrentCursor = MouseCursor::NormalCursor;
      MouseCursor desiredCursor;

      if (mIsLoadingState)
      {
         desiredCursor = MouseCursor::WaitCursor;
      }
      else if (gHoveredUIControl != nullptr && gHoveredUIControl->IsMouseDown())
      {
         if (IsKeyModifierComboHeld(KeyModifierCombo::FineTune))
            desiredCursor = MouseCursor::CrosshairCursor;
         else if (gHoveredUIControl->GetModulator() != nullptr && gHoveredUIControl->GetModulator()->Active())
            desiredCursor = MouseCursor::UpDownLeftRightResizeCursor;
         else
            desiredCursor = MouseCursor::LeftRightResizeCursor;
      }
      else if (gHoveredUIControl != nullptr && gHoveredUIControl->IsTextEntry())
      {
         desiredCursor = MouseCursor::IBeamCursor;
      }
      else if (gHoveredUIControl != nullptr && dynamic_cast<Canvas*>(gHoveredUIControl) != nullptr)
      {
         desiredCursor = dynamic_cast<Canvas*>(gHoveredUIControl)->GetMouseCursorType();
      }
      else if (mIsMousePanning)
      {
         desiredCursor = MouseCursor::DraggingHandCursor;
      }
      else if (IsKeyModifierComboHeld(KeyModifierCombo::FineTune))
      {
         desiredCursor = MouseCursor::PointingHandCursor;
      }
      else
      {
         desiredCursor = MouseCursor::NormalCursor;
      }

      if (desiredCursor != sCurrentCursor)
      {
         sCurrentCursor = desiredCursor;
         mMainComponent->setMouseCursor(desiredCursor);
      }
   }

   bool shiftPressed = (GetKeyModifiers() == kModifier_Shift);
   if (shiftPressed && !mIsShiftPressed && IKeyboardFocusListener::GetActiveKeyboardFocus() == nullptr)
   {
      double timeBetweenPresses = gTime - mLastShiftPressTime;
      float mouseMoveBetweenPressesSq = (mMousePos - mLastShiftPressMousePos).distanceSquared();
      if (timeBetweenPresses < 400 && mouseMoveBetweenPressesSq < 3 * 3)
      {
         ToggleQuickSpawn();
         mLastShiftPressTime = -9999; //clear timer
      }
      else
      {
         mLastShiftPressTime = gTime;
         mLastShiftPressMousePos = mMousePos;
      }
   }
   mIsShiftPressed = shiftPressed;

   if (mArrangeDependenciesWhenLoadCompletes && !mIsLoadingState)
   {
      ArrangeAudioSourceDependencies();
      mArrangeDependenciesWhenLoadCompletes = false;
   }

   LogEventItem logEvent;
   while (mMultithreadEventQueue.consume(logEvent))
      LogEvent(logEvent.text, logEvent.type);

   if (gHoveredUIControl != nullptr && gHoveredUIControl->IsShowing() == false)
      gHoveredUIControl = nullptr;

   ++sFrameCount;
}

void ModularSynth::DeleteAllModules()
{
   mModuleContainer.Clear();

   for (int i = 0; i < mDeletedModules.size(); ++i)
      delete mDeletedModules[i];
   mDeletedModules.clear();

   delete TheScale;
   TheScale = nullptr;
   delete TheTransport;
   TheTransport = nullptr;
   delete mConsoleListener;
   mConsoleListener = nullptr;
}

bool SortPointsByY(ofVec2f a, ofVec2f b)
{
   return a.y < b.y;
}

// how this function's math works: https://www.desmos.com/calculator/nnoypjy1wk
void ModularSynth::ZoomView(float zoomAmount, bool fromMouse)
{
   if (IsTouchInterfacePanelZoomed()) //stay focused on the module
      return;

   // pick a point and scale the four corners of the screen relative to it by moving DrawOffset and scaling
   float oldDrawScale = gDrawScale;

   // The upper-left corner of the screen in canvas space
   ofVec2f screenOrigin_CanvasSpace_OldScale = -GetDrawOffset();

   // screen-space vector from (0,0) to the center of the zoom (in the old scale)
   ofVec2f zoomCenter_Vec;
   if (fromMouse)
   {
      // mouse position in canvas space
      //
      // mouse position (on screen)
      // -> scaled by zoom (/ oldDrawScale)
      ofVec2f mousePositionScreenSpace_Vec = ofVec2f(GetScreenSpaceMouseX(&mModuleContainer), GetScreenSpaceMouseY(&mModuleContainer));
      zoomCenter_Vec = mousePositionScreenSpace_Vec / oldDrawScale;
   }
   else
      // center of the screen in canvas space
      //
      // screenspace w/h (ofGetWidth, ofGetHeight)
      // -> scaled by zoom (/ oldDrawScale)
      // -> center point (* 0.5f)
      zoomCenter_Vec = ofVec2f(ofGetWidth(), ofGetHeight()) / oldDrawScale * .5f;

   // scale
   {
      // change to new zoom amount
      gDrawScale *= 1 + zoomAmount;
      float minZoom = .1f;
      float maxZoom = 8;
      gDrawScale = ofClamp(gDrawScale, minZoom, maxZoom);
   }

   // move draw offset by the amount the vector changed after scaling so the zoom center stays in the same place
   { // (zc * (os/ns)) - (zc + so)
      // convert vector from old scale to new scale
      ofVec2f zoomCenter_Vec_NewScale = zoomCenter_Vec * (oldDrawScale / gDrawScale);

      // offset the canvas by the difference between the vectors so that the point stays in the same place
      GetDrawOffset() = zoomCenter_Vec_NewScale - (zoomCenter_Vec + screenOrigin_CanvasSpace_OldScale);
   }

   mZoomer.CancelMovement();
   mHideTooltipsUntilMouseMove = true;
}

void ModularSynth::SetZoomLevel(float zoomLevel)
{
   if (IsTouchInterfacePanelZoomed()) //stay focused on the module
      return;

   float oldDrawScale = gDrawScale;
   gDrawScale = zoomLevel;
   float zoomAmount = (gDrawScale - oldDrawScale) / oldDrawScale;
   ofVec2f zoomCenter = ofVec2f(ofGetWidth() / gDrawScale * .5f, ofGetHeight() / gDrawScale * .5f);
   GetDrawOffset() -= zoomCenter * zoomAmount;
   mZoomer.CancelMovement();
   mHideTooltipsUntilMouseMove = true;
}

void ModularSynth::PanView(float x, float y)
{
   if (IsTouchInterfacePanelZoomed()) //stay focused on the module
      return;

   GetDrawOffset() += ofVec2f(x, y) / gDrawScale;
   mHideTooltipsUntilMouseMove = true;
}

void ModularSynth::PanTo(float x, float y)
{
   if (IsTouchInterfacePanelZoomed()) //stay focused on the module
      return;

   SetDrawOffset(ofVec2f(ofGetWidth() / gDrawScale / 2 - x, ofGetHeight() / gDrawScale / 2 - y));
   mHideTooltipsUntilMouseMove = true;
}

void ModularSynth::Draw()
{
   sRenderThreadId = std::this_thread::get_id();

   ofNoFill();

   //DrawTextNormal("fps: "+ofToString(ofGetFrameRate(),4)+" "+ofToString(ofGetWidth()*ofGetHeight()), 100, 100,50);
   //return;

   mModuleContainer.SetDrawScale(gDrawScale);
   mDrawRect.set(-GetDrawOffset().x, -GetDrawOffset().y, ofGetWidth() / gDrawScale, ofGetHeight() / gDrawScale);

   if (HasFatalError())
   {
      ofSetColor(255, 255, 255, 255);
      DrawFallbackText(("bespoke " + GetBuildInfoString()).c_str(), 100, 50);

      if (gFont.IsLoaded())
         DrawTextNormal(mFatalError, 100, 100, 18);
      else
         DrawFallbackText(mFatalError.c_str(), 100, 100);
   }

   if (ScriptModule::sBackgroundTextString != "")
   {
      ofPushStyle();
      ofSetColor(ScriptModule::sBackgroundTextColor);
      DrawTextBold(ScriptModule::sBackgroundTextString, ScriptModule::sBackgroundTextPos.x, ScriptModule::sBackgroundTextPos.y + ScriptModule::sBackgroundTextSize, ScriptModule::sBackgroundTextSize);
      ofPopStyle();
   }

   if (UserPrefs.draw_background_lissajous.Get())
      DrawLissajous(mGlobalRecordBuffer, 0, 0, ofGetWidth(), ofGetHeight(), sBackgroundLissajousR, sBackgroundLissajousG, sBackgroundLissajousB, UserPrefs.background_lissajous_autocorrelate.Get());

   if (gTime == 1 && !HasFatalError())
   {
      std::string loading("Bespoke is initializing audio...");
      DrawTextNormal(loading, ofGetWidth() / 2 - GetStringWidth(loading, 28) / 2, ofGetHeight() / 2 - 6, 28);
      return;
   }

   if (!mInitialized && !HasFatalError())
   {
      std::string loading("Bespoke is loading...");
      DrawTextNormal(loading, ofGetWidth() / 2 - GetStringWidth(loading, 28) / 2, ofGetHeight() / 2 - 6, 28);
      return;
   }

   ofPushMatrix();

   ofScale(gDrawScale, gDrawScale, gDrawScale);

   ofPushMatrix();

   ofTranslate(GetDrawOffset().x, GetDrawOffset().y);

   if (ShouldShowGridSnap())
   {
      ofPushStyle();
      ofSetLineWidth(.5f);
      ofSetColor(255, 255, 255, 40);
      float gridSnapSize = UserPrefs.grid_snap_size.Get();
      int gridLinesVertical = (int)ceil((ofGetWidth() / gDrawScale) / gridSnapSize);
      for (int i = 0; i < gridLinesVertical; ++i)
      {
         float x = i * gridSnapSize - floor(GetDrawOffset().x / gridSnapSize) * gridSnapSize;
         ofLine(x, -GetDrawOffset().y, x, -GetDrawOffset().y + ofGetHeight() / gDrawScale);
      }
      int gridLinesHorizontal = (int)ceil((ofGetHeight() / gDrawScale) / gridSnapSize);
      for (int i = 0; i < gridLinesHorizontal; ++i)
      {
         float y = i * gridSnapSize - floor(GetDrawOffset().y / gridSnapSize) * gridSnapSize;
         ofLine(-GetDrawOffset().x, y, -GetDrawOffset().x + ofGetWidth() / gDrawScale, y);
      }
      ofPopStyle();
   }

   ofNoFill();

   TheSaveDataPanel->SetShowing(TheSaveDataPanel->GetModule());
   TheSaveDataPanel->UpdatePosition();

   IDrawableModule::sCullOffscreen = true;
   mModuleContainer.DrawContents();
   IDrawableModule::sCullOffscreen = false;

   if (mTouchInterfacePanel != nullptr)
      mTouchInterfacePanel->DrawModuleHighlight();

   IClickable* dropTarget = nullptr;
   if (PatchCable::sActivePatchCable != nullptr)
      dropTarget = PatchCable::sActivePatchCable->GetDropTarget();
   if (dropTarget)
   {
      ofPushStyle();

      ofSetColor(255, 255, 255, 100);
      ofSetLineWidth(.5f);
      ofFill();
      ofRectangle rect = dropTarget->GetRect();

      IDrawableModule* dropTargetModule = dynamic_cast<IDrawableModule*>(dropTarget);
      if (dropTargetModule && dropTargetModule->HasTitleBar())
      {
         rect.y -= IDrawableModule::TitleBarHeight();
         rect.height += IDrawableModule::TitleBarHeight();
      }

      ofRect(rect);

      ofPopStyle();
   }

   for (int i = 0; i < mLissajousDrawers.size(); ++i)
   {
      float moduleX, moduleY;
      mLissajousDrawers[i]->GetPosition(moduleX, moduleY);
      IAudioSource* source = dynamic_cast<IAudioSource*>(mLissajousDrawers[i]);
      DrawLissajous(source->GetVizBuffer(), moduleX, moduleY - 240, 240, 240);
   }

   if (mGroupSelectContext != nullptr)
   {
      ofPushStyle();
      ofSetColor(255, 255, 255);
      ofRect(mClickStartX, mClickStartY, GetMouseX(&mModuleContainer) - mClickStartX, GetMouseY(&mModuleContainer) - mClickStartY);
      ofPopStyle();
   }

   const bool kDrawCursorDot = false;
   if (kDrawCursorDot)
   {
      ofPushStyle();
      ofSetColor(255, 255, 255);
      ofCircle(GetMouseX(&mModuleContainer), GetMouseY(&mModuleContainer), 1);
      ofPopStyle();
   }

   /*TODO_PORT(Ryan)
   const int starvationDisplayTicks = 500;
   if (mSoundStream.getTickCount() - mSoundStream.GetLastStarvationTick() < starvationDisplayTicks)
   {
      ofPushStyle();
      ofSetColor(255,255,255, (1.0f-(float(mSoundStream.getTickCount() - mSoundStream.GetLastStarvationTick())/starvationDisplayTicks))*255);
      DrawTextNormal("X", 5, 15);
      ofPopStyle();
   }*/

   if (mHeldSample)
   {
      ofPushMatrix();
      ofPushStyle();
      ofTranslate(GetMouseX(&mModuleContainer), GetMouseY(&mModuleContainer));
      ofClipWindow(0, 0, 120, 70, true);
      DrawAudioBuffer(120, 70, mHeldSample->Data(), 0, mHeldSample->LengthInSamples(), -1);
      ofSetColor(255, 255, 255);
      DrawTextNormal(mHeldSample->Name(), 0, 13);
      ofPopStyle();
      ofPopMatrix();
   }

   /*ofPushStyle();
   ofNoFill();
   ofSetLineWidth(3);
   ofSetColor(0,255,0,100);
   ofSetCircleResolution(100);
   ofCircle(GetMouseX(&mModuleContainer), GetMouseY(&mModuleContainer), 30 + (TheTransport->GetMeasurePos() * 20));
   ofPopStyle();*/

   ofPopMatrix();

   if (gTime - mLastClapboardTime < 100)
   {
      ofSetColor(255, 255, 255, (1 - (gTime - mLastClapboardTime) / 100) * 255);
      ofFill();
      ofRect(0, 0, ofGetWidth() / gDrawScale, ofGetHeight() / gDrawScale);
   }

   ofPopMatrix();

   ofPushMatrix();
   {
      float uiScale = mUILayerModuleContainer.GetDrawScale();
      if (uiScale < .01f)
      {
         //safety check in case anything ever makes the UI inaccessible
         LogEvent("correcting UI scale", kLogEventType_Error);
         mUILayerModuleContainer.SetDrawScale(1);
         uiScale = mUILayerModuleContainer.GetDrawScale();
      }
      ofScale(uiScale, uiScale, uiScale);
      ofTranslate(mUILayerModuleContainer.GetDrawOffset().x, mUILayerModuleContainer.GetDrawOffset().y);

      mUILayerModuleContainer.DrawContents();

      Profiler::Draw();
      DrawConsole();
   }
   ofPopMatrix();

   for (auto* modal : mModalFocusItemStack)
   {
      ofPushMatrix();
      float scale = modal->GetOwningContainer()->GetDrawScale();
      ofVec2f offset = modal->GetOwningContainer()->GetDrawOffset();
      ofScale(scale, scale, scale);
      ofTranslate(offset.x, offset.y);
      modal->Draw();
      ofPopMatrix();
   }

   std::string tooltip;
   ModuleContainer* tooltipContainer = nullptr;
   ofVec2f tooltipTextPos; //where the text starts, unless tooltipBoxPos is set
   ofVec2f tooltipBoxPos(FLT_MAX, FLT_MAX); //top-left of the box
   if (!mNextDrawTooltip.mText.empty())
   {
      tooltip = std::move(mNextDrawTooltip.mText);
      tooltipContainer = mNextDrawTooltip.mContainer;
      tooltipBoxPos = mNextDrawTooltip.mBoxPos;
      tooltipTextPos.set(GetMouseX(tooltipContainer) + 25, GetMouseY(tooltipContainer) + 30); //used if no box position was requested
   }
   else if (HelpDisplay::sShowTooltips &&
#if BESPOKE_MOBILE
            mShowTouchTooltips &&
#endif
            !mHideTooltipsUntilMouseMove &&
            !IsTouchInterfacePanelZoomed() &&
            !IUIControl::WasLastHoverSetManually() &&
            mGroupSelectContext == nullptr &&
            PatchCable::sActivePatchCable == nullptr &&
            mGroupSelectedModules.empty() &&
            mHeldSample == nullptr)
   {
      HelpDisplay* helpDisplay = TheTitleBar->GetHelpDisplay();

      bool hasValidHoveredControl = gHoveredUIControl && gHoveredUIControl->GetModuleParent() && !gHoveredUIControl->GetModuleParent()->IsDeleted() && std::string(gHoveredUIControl->Name()) != "enabled";

      if (gHoveredModule && (!hasValidHoveredControl || (gHoveredUIControl != nullptr && gHoveredUIControl->GetModuleParent() != gHoveredModule->GetControlsOwner())))
      {
         if (gHoveredModule == mQuickSpawn)
         {
            std::string name = mQuickSpawn->GetHoveredModuleTypeName();
            ofStringReplace(name, " " + std::string(ModuleFactory::kEffectChainSuffix), ""); //strip this suffix if it's there
            tooltip = helpDisplay->GetModuleTooltipFromName(name);
            tooltipContainer = mQuickSpawn->GetOwningContainer();
         }
         else if (gHoveredModule == GetTopModalFocusItem() && dynamic_cast<DropdownListModal*>(gHoveredModule))
         {
            DropdownListModal* list = dynamic_cast<DropdownListModal*>(gHoveredModule);
            if (list->GetOwner()->GetModuleParent() == TheTitleBar)
            {
               std::string moduleTypeName = dynamic_cast<DropdownListModal*>(gHoveredModule)->GetHoveredLabel();
               ofStringReplace(moduleTypeName, " (exp.)", "");
               tooltip = helpDisplay->GetModuleTooltipFromName(moduleTypeName);
               tooltipContainer = &mUILayerModuleContainer;
            }
            else if (dynamic_cast<EffectChain*>(list->GetOwner()->GetParent()) != nullptr)
            {
               std::string effectName = dynamic_cast<DropdownListModal*>(gHoveredModule)->GetHoveredLabel();
               tooltip = helpDisplay->GetModuleTooltipFromName(effectName);
               tooltipContainer = list->GetModuleParent()->GetOwningContainer();
            }
         }
         else if (GetMouseY(&mModuleContainer) < gHoveredModule->GetPosition().y && gHoveredModule->HasTitleBar()) //this means we're hovering over the module's title bar
         {
            tooltip = helpDisplay->GetModuleTooltip(gHoveredModule);
            tooltipContainer = gHoveredModule->GetOwningContainer();
         }

         if (tooltipContainer != nullptr)
         {
            tooltipTextPos.x = gHoveredModule->GetRect().getMaxX() + 10;
            tooltipTextPos.y = GetMouseY(tooltipContainer) + 7;
         }
      }
      else if (hasValidHoveredControl && !gHoveredUIControl->IsMouseDown())
      {
         tooltip = helpDisplay->GetUIControlTooltip(gHoveredUIControl);
         tooltipContainer = gHoveredUIControl->GetModuleParent()->GetOwningContainer();
         tooltipTextPos.x = gHoveredUIControl->GetRect().getMaxX() + 10;
         tooltipTextPos.y = GetMouseY(tooltipContainer) + 18;
      }
   }

   mNextDrawTooltip.mText.clear();

   if (tooltip != "" && tooltipContainer != nullptr)
   {
      ofPushMatrix();
      float scale = tooltipContainer->GetDrawScale();
      ofVec2f offset = tooltipContainer->GetDrawOffset();
      ofScale(scale, scale, scale);
      ofTranslate(offset.x, offset.y);

      const Tooltip::Layout layout = Tooltip::Measure(tooltip);

      if (tooltipBoxPos.x == FLT_MAX)
         tooltipBoxPos = tooltipTextPos - layout.mTextOffset;

      float minX = 5 - offset.x;
      float maxX = ofGetWidth() / scale - layout.mSize.x - 5 - offset.x;
      float minY = 5 - offset.y;
      float maxY = ofGetHeight() / scale - layout.mSize.y - 5 - offset.y;

      float onscreenX = ofClamp(tooltipBoxPos.x, minX, maxX);
      if (onscreenX < tooltipBoxPos.x) //pushed left, so move it down to get out from under the mouse
         tooltipBoxPos.y += 20;
      tooltipBoxPos.x = onscreenX;
      tooltipBoxPos.y = ofClamp(tooltipBoxPos.y, minY, maxY);

      Tooltip::DrawBox(tooltip, tooltipBoxPos, layout);

      ofPopMatrix();
   }

   ofPushStyle();
   ofNoFill();
   float centerX = ofGetWidth() * .5f;
   float centerY = ofGetHeight() * .5f;
   if (mSpaceMouseInfo.mTwist != 0)
   {
      if (mSpaceMouseInfo.mUsingTwist)
         ofSetColor(0, 255, 255, 100);
      else
         ofSetColor(0, 100, 255, 100);
      ofSetLineWidth(1.5f);
      ofCircle(centerX + sin(mSpaceMouseInfo.mTwist * M_PI) * 20, centerY + cos(mSpaceMouseInfo.mTwist * M_PI) * 20, 3);
      ofCircle(centerX + sin(mSpaceMouseInfo.mTwist * M_PI + M_PI) * 20, centerY + cos(mSpaceMouseInfo.mTwist * M_PI + M_PI) * 20, 3);
   }
   ofSetLineWidth(3);
   if (mSpaceMouseInfo.mZoom != 0)
   {
      if (mSpaceMouseInfo.mUsingZoom)
         ofSetColor(0, 255, 255, 100);
      else
         ofSetColor(0, 100, 255, 100);
      ofCircle(centerX, centerY, 15 - (mSpaceMouseInfo.mZoom * 15));
   }
   if (mSpaceMouseInfo.mPan.x != 0 || mSpaceMouseInfo.mPan.y != 0)
   {
      if (mSpaceMouseInfo.mUsingPan)
         ofSetColor(0, 255, 255, 100);
      else
         ofSetColor(0, 100, 255, 100);
      ofLine(centerX, centerY, centerX + mSpaceMouseInfo.mPan.x * 40, centerY + mSpaceMouseInfo.mPan.y * 40);
   }
   ofPopStyle();

   /*if (mScreenshotPixels)
   {
      ofPushMatrix();
      // get to screen space
      //ofTranslate(-GetPosition().x, -GetPosition().y);
      //ofTranslate(-TheSynth->GetDrawOffset().x, -TheSynth->GetDrawOffset().y);
      //ofScale(1 / gDrawScale, 1 / gDrawScale, 1 / gDrawScale);

      ofPushStyle();
      ofFill();
      const float kScreenshotPreviewX = 30;
      const float kScreenshotPreviewY = 500;
      const float kScreenshotPreviewPixelW = 1;
      const float kScreenshotPreviewPixelH = 1;
      const float kPixelSpacing = 0;
      ofSetColor(255, 255, 255);
      ofRect(kScreenshotPreviewX - 1, kScreenshotPreviewY - WelcomeScreen::kScreenshotHeight * kScreenshotPreviewPixelH, WelcomeScreen::kScreenshotWidth * kScreenshotPreviewPixelW + 2, WelcomeScreen::kScreenshotHeight * kScreenshotPreviewPixelH + 2, 0);
      for (int col = 0; col < WelcomeScreen::kScreenshotWidth; ++col)
      {
         for (int row = 0; row < WelcomeScreen::kScreenshotHeight; ++row)
         {
            int index = (col + row * WelcomeScreen::kScreenshotWidth) * 3;
            ofSetColor(mScreenshotPixels[index + 0], mScreenshotPixels[index + 1], mScreenshotPixels[index + 2], 255);
            ofRect(kScreenshotPreviewX + kScreenshotPreviewPixelW * col, kScreenshotPreviewY - kScreenshotPreviewPixelH * row, kScreenshotPreviewPixelW - kPixelSpacing, kScreenshotPreviewPixelH - kPixelSpacing, 0);
         }
      }
      ofPopStyle();

      ofPopMatrix();
   }*/

   ++mFrameCount;
}

void ModularSynth::PostRender()
{
   mModuleContainer.PostRender();
   mUILayerModuleContainer.PostRender();

   if (mQueuedSaveStateInfo.mQueued && mQueuedSaveStateInfo.mWaitingForScreenshot)
   {
      if (mScreenshotFrameBuffer != nullptr && mScreenshotFrameBufferContextGeneration != gNanoVGContextGeneration)
      {
         //its GL objects went away with the old context, so just free the struct
         free(mScreenshotFrameBuffer);
         mScreenshotFrameBuffer = nullptr;
      }

      if (mScreenshotFrameBuffer == nullptr)
      {
         mScreenshotFrameBuffer = nvgluCreateFramebuffer(gNanoVGRenderContexts[(int)NanoVGRenderContext::Screenshot], WelcomeScreen::kScreenshotWidth, WelcomeScreen::kScreenshotHeight, 0);
         assert(mScreenshotFrameBuffer);
         mScreenshotFrameBufferContextGeneration = gNanoVGContextGeneration;

         if (mScreenshotPixels == nullptr)
            mScreenshotPixels = new unsigned char[WelcomeScreen::kScreenshotWidth * WelcomeScreen::kScreenshotHeight * 3];
      }

      if (mScreenshotFrameBuffer != nullptr)
      {
         gNanoVG = gNanoVGRenderContexts[(int)NanoVGRenderContext::Screenshot];

         int fboWidth, fboHeight;
         nvgImageSize(gNanoVG, mScreenshotFrameBuffer->image, &fboWidth, &fboHeight);
         int winWidth = (int)(fboWidth / 1);
         int winHeight = (int)(fboHeight / 1);

         nvgluBindFramebuffer(mScreenshotFrameBuffer);
         glViewport(0, 0, fboWidth, fboHeight);
         glClearColor(sBackgroundR, sBackgroundG, sBackgroundB, 0);
         glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
         nvgBeginFrame(gNanoVG, winWidth, winHeight, 1);

         ofPushStyle();
         ofPushMatrix();

         ofRectangle allModulesRect = TheTransport->GetRect(); // just picking a random module
         std::vector<IDrawableModule*> allModules;
         TheSynth->GetRootContainer()->GetAllModules(allModules);
         for (auto* module : allModules)
         {
            if (module != nullptr && !module->IsDeleted() &&
                module->GetOwningContainer() != nullptr && module->IsShowing())
            {
               ofRectangle rect = module->GetRect();

               if (module->HasTitleBar())
               {
                  rect.y -= IDrawableModule::TitleBarHeight();
                  rect.height += IDrawableModule::TitleBarHeight();
               }

               allModulesRect = ofRectangle::include(allModulesRect, rect);
            }
         }

         allModulesRect.grow(15);

         float screenScale = MIN(WelcomeScreen::kScreenshotWidth / allModulesRect.width, WelcomeScreen::kScreenshotHeight / allModulesRect.height);
         ofScale(screenScale, screenScale, screenScale);
         float xShift = allModulesRect.width / 2 + MAX(0, (allModulesRect.height - allModulesRect.width) * screenScale * 2);
         float yShift = allModulesRect.height / 2 + MAX(0, (allModulesRect.width - allModulesRect.height) * screenScale * 2);
         ofTranslate(-allModulesRect.getCenter().x + xShift, -allModulesRect.getCenter().y + yShift);

         TheSynth->GetRootContainer()->DrawContents();

         ofPopMatrix();
         ofPopStyle();

         nvgEndFrame(gNanoVG);

         glFinish();
         glReadBuffer(GL_COLOR_ATTACHMENT0);
         //GLES only guarantees that reading RGBA works, so read that and drop the alpha
         std::vector<unsigned char> rgbaPixels(winWidth * winHeight * 4);
         glReadPixels(0, 0, winWidth, winHeight, GL_RGBA, GL_UNSIGNED_BYTE, rgbaPixels.data());
         for (int i = 0; i < winWidth * winHeight; ++i)
         {
            for (int channel = 0; channel < 3; ++channel)
               mScreenshotPixels[i * 3 + channel] = rgbaPixels[i * 4 + channel];
         }

         nvgluBindFramebuffer(nullptr);

         gNanoVG = gNanoVGRenderContexts[(int)NanoVGRenderContext::Main];
      }

      mQueuedSaveStateInfo.mWaitingForScreenshot = false;
   }
}

void ModularSynth::DrawConsole()
{
   /*if (!mErrors.empty())
   {
      ofPushStyle();
      ofFill();
      ofSetColor(255,0,0,128);
      ofBeginShape();
      ofVertex(0,0);
      ofVertex(20,0);
      ofVertex(0,20);
      ofEndShape();
      ofPopStyle();
   }*/

   float consoleY = TheTitleBar->GetRect().height + 15;

   if (IKeyboardFocusListener::GetActiveKeyboardFocus() == mConsoleEntry)
   {
      mConsoleEntry->SetPosition(0, consoleY - 15);
      mConsoleEntry->Draw();
      consoleY += 17;
   }
   else
   {
      if (gHoveredUIControl != nullptr)
      {
         ofPushStyle();
         ofSetColor(0, 255, 255);
         DrawTextNormal(gHoveredUIControl->Path(), 0, consoleY - 4);
         ofPopStyle();
      }
   }

   if (mHasCircularDependency)
   {
      ofPushStyle();
      float pulse = ofMap(sin(gTime / 500 * PI * 2), -1, 1, .5f, 1);
      ofSetColor(255 * pulse, 255 * pulse, 0);
      DrawTextNormal("circular dependency detected", 0, consoleY + 20);
      ofPopStyle();
   }

   if (IKeyboardFocusListener::GetActiveKeyboardFocus() == mConsoleEntry)
   {
      int outputLines = (int)mEvents.size();
      if (IKeyboardFocusListener::GetActiveKeyboardFocus() == mConsoleEntry)
         outputLines += mErrors.size();
      if (outputLines > 0)
      {
         ofPushStyle();
         ofSetColor(0, 0, 0, 150);
         ofFill();
         float titleBarW, titleBarH;
         TheTitleBar->GetDimensions(titleBarW, titleBarH);
         ofRect(0, consoleY - 16, titleBarW, outputLines * 15 + 3);
         ofPopStyle();
      }

      for (auto it = mEvents.begin(); it != mEvents.end(); ++it)
      {
         ofPushStyle();
         if (it->type == kLogEventType_Error)
            ofSetColor(255, 0, 0);
         else if (it->type == kLogEventType_Warning)
            ofSetColor(255, 255, 0);
         else
            ofSetColor(255, 255, 255);
         gFontFixedWidth.DrawString(it->text, 13, 10, consoleY);
         std::vector<std::string> lines = ofSplitString(it->text, "\n");
         ofPopStyle();
         consoleY += 15 * lines.size();
      }

      if (!mErrors.empty())
      {
         consoleY = 0;
         ofPushStyle();
         ofSetColor(255, 0, 0);
         for (auto it = mErrors.begin(); it != mErrors.end(); ++it)
         {
            gFontFixedWidth.DrawString(*it, 13, 600, consoleY);
            std::vector<std::string> lines = ofSplitString(*it, "\n");
            consoleY += 15 * lines.size();
         }
         ofPopStyle();
      }
   }
}

void ModularSynth::Exit()
{
   mAudioThreadMutex.Lock("exiting");
   mAudioPaused = true;
   mAudioThreadMutex.Unlock();
   mModuleContainer.Exit();
   DeleteAllModules();
   ofExit();
}

void ModularSynth::Focus()
{
#if !BESPOKE_MOBILE //iOS shows a permission prompt when an app reads the clipboard, so there it waits for an actual paste
   ReadClipboardTextFromSystem();
#endif
}

IDrawableModule* ModularSynth::GetLastClickedModule() const
{
   return mLastClickedModule;
}

void ModularSynth::KeyPressed(int key, bool isRepeat)
{
   mLastShiftPressTime = -9999; //reset timer for detecing double-shift press, so it doens't happen while typing

   if (!isRepeat)
      mHideTooltipsUntilMouseMove = true;

   if (gHoveredUIControl &&
       IKeyboardFocusListener::GetActiveKeyboardFocus() == nullptr &&
       !isRepeat)
   {
      if (key == OF_KEY_DOWN || key == OF_KEY_UP || key == OF_KEY_LEFT || key == OF_KEY_RIGHT)
      {
         if (!IsKeyModifierComboHeld(KeyModifierCombo::AdjustControlFocus))
         {
            float inc;
            if (key == OF_KEY_LEFT)
               inc = -1;
            else if (key == OF_KEY_RIGHT)
               inc = 1;
            else if ((key == OF_KEY_DOWN && gHoveredUIControl->InvertScrollDirection() == false) ||
                     (key == OF_KEY_UP && gHoveredUIControl->InvertScrollDirection() == true))
               inc = -1;
            else
               inc = 1;
            if (IsKeyModifierComboHeld(KeyModifierCombo::FineTune))
               inc *= .01f;
            gHoveredUIControl->Increment(inc);
         }
      }
      else if (key == '[')
      {
         gHoveredUIControl->Halve();
      }
      else if (key == ']')
      {
         gHoveredUIControl->Double();
      }
      else if (key == '\\')
      {
         gHoveredUIControl->ResetToDefault();
      }
      else if ((KeyToUpper(key) == 'C' || KeyToUpper(key) == 'X') && GetKeyModifiers() == kModifier_Command)
      {
         TheSynth->CopyTextToClipboard(ofToString(gHoveredUIControl->GetValue()));
      }
      else if (key != ' ' && key != OF_KEY_TAB && key != '`' && key < CHAR_MAX && juce::CharacterFunctions::isPrintable((char)key) && (GetKeyModifiers() & kModifier_Alt) == false)
      {
         gHoveredUIControl->AttemptTextInput();
      }
   }

   if (key == OF_KEY_ESC && PatchCable::sActivePatchCable != nullptr)
   {
      PatchCable::sActivePatchCable->Release();
      return;
   }

   if (IKeyboardFocusListener::GetActiveKeyboardFocus() != nullptr &&
       IKeyboardFocusListener::GetActiveKeyboardFocus()->ShouldConsumeKey(key)) //active text entry captures all input
   {
      IKeyboardFocusListener::GetActiveKeyboardFocus()->OnKeyPressed(key, isRepeat);
      return;
   }

   if (gHoveredModule != nullptr)
   {
      IKeyboardFocusListener* focus = dynamic_cast<IKeyboardFocusListener*>(gHoveredModule);
      if (focus && focus->ShouldConsumeKey(key))
      {
         focus->OnKeyPressed(key, isRepeat);
         return;
      }
   }

   key = KeyToLower(key); //now convert to lowercase because everything else just cares about keys as buttons (unmodified by shift)

   if ((key == juce::KeyPress::backspaceKey || key == juce::KeyPress::deleteKey) && !isRepeat)
      DeleteGroupSelectedModules();

   if (key == KeyPress::F2Key && !isRepeat)
   {
      ADSRDisplay::ToggleDisplayMode();
   }

   if (key == KeyPress::F3Key && !isRepeat)
   {
      if (gHoveredModule && mGroupSelectedModules.empty())
         gHoveredModule->TogglePinned();
   }

   if (key == '`' && !isRepeat)
   {
      if (GetKeyModifiers() == kModifier_Shift)
      {
         TriggerClapboard();
      }
      else
      {
         std::memset(mConsoleText, 0, MAX_TEXTENTRY_LENGTH);
         mConsoleEntry->MakeActiveTextEntry(true);
      }
   }

   if (key == KeyPress::F1Key && !isRepeat)
   {
      HelpDisplay::sShowTooltips = !HelpDisplay::sShowTooltips;
   }

   if (key == OF_KEY_TAB)
   {
      if (GetKeyModifiers() == kModifier_Shift)
         IUIControl::SetNewManualHoverViaTab(-1);
      else
         IUIControl::SetNewManualHoverViaTab(1);
   }

   if (key == OF_KEY_LEFT || key == OF_KEY_RIGHT || key == OF_KEY_UP || key == OF_KEY_DOWN)
   {
      if (IsKeyModifierComboHeld(KeyModifierCombo::AdjustControlFocus))
      {
         ofVec2f dir;
         if (key == OF_KEY_LEFT)
            dir = ofVec2f(-1, 0);
         if (key == OF_KEY_RIGHT)
            dir = ofVec2f(1, 0);
         if (key == OF_KEY_UP)
            dir = ofVec2f(0, -1);
         if (key == OF_KEY_DOWN)
            dir = ofVec2f(0, 1);
         IUIControl::SetNewManualHoverViaArrow(dir);
      }
   }

   if (key == OF_KEY_RETURN)
   {
      if (mMoveModule)
         mMoveModule = nullptr; //drop module

      if (IUIControl::WasLastHoverSetManually())
      {
         TextEntry* textEntry = dynamic_cast<TextEntry*>(gHoveredUIControl);
         if (textEntry != nullptr)
            textEntry->MakeActiveTextEntry(true);
      }
   }

   mZoomer.OnKeyPressed(key);

   if (CharacterFunctions::isDigit((char)key) && (GetKeyModifiers() & kModifier_Alt))
   {
      int num = key - '0';
      assert(num >= 0 && num <= 9);
      gHotBindUIControl[num] = gHoveredUIControl;
   }

   mUILayerModuleContainer.KeyPressed(key, isRepeat);
   mModuleContainer.KeyPressed(key, isRepeat);

   //if (key == '/' && !isRepeat)
   //   ofToggleFullscreen();

   if (key == 'p' && GetKeyModifiers() == kModifier_Shift && !isRepeat)
      mAudioPaused = !mAudioPaused;

   if (key == 's' && GetKeyModifiers() == kModifier_Command && !isRepeat)
      SaveCurrentState();

   if (key == 's' && GetKeyModifiers() == (kModifier_Command | kModifier_Shift) && !isRepeat)
      SaveStatePopup();

   if (key == 'l' && GetKeyModifiers() == kModifier_Command && !isRepeat)
      LoadStatePopup();

   //if (key == 'c' && !isRepeat)
   //   mousePressed(GetMouseX(&mModuleContainer), GetMouseY(&mModuleContainer), 0);

   //if (key == '=' && !isRepeat)
   //   ZoomView(.1f);
   //if (key == '-' && !isRepeat)
   //   ZoomView(-.1f);
}

void ModularSynth::KeyReleased(int key)
{
   key = KeyToLower(key);

   //if (key == 'c')
   //   mouseReleased(GetMouseX(&mModuleContainer), GetMouseY(&mModuleContainer), 0);

   mUILayerModuleContainer.KeyReleased(key);
   mModuleContainer.KeyReleased(key);
}

float ModularSynth::GetScreenSpaceMouseX(ModuleContainer* context, float rawX /*= FLT_MAX*/)
{
   return ((rawX == FLT_MAX ? mMousePos.x : rawX) + UserPrefs.mouse_offset_x.Get());
}

float ModularSynth::GetScreenSpaceMouseY(ModuleContainer* context, float rawY /*= FLT_MAX*/)
{
   return ((rawY == FLT_MAX ? mMousePos.y : rawY) + UserPrefs.mouse_offset_y.Get());
}

float ModularSynth::GetMouseX(ModuleContainer* context, float rawX /*= FLT_MAX*/)
{
   return GetScreenSpaceMouseX(context, rawX) / context->GetDrawScale() - context->GetDrawOffset().x;
}

float ModularSynth::GetMouseY(ModuleContainer* context, float rawY /*= FLT_MAX*/)
{
   return GetScreenSpaceMouseY(context, rawY) / context->GetDrawScale() - context->GetDrawOffset().y;
}

void ModularSynth::SetNextDrawTooltip(std::string tooltip, ModuleContainer* container, ofVec2f boxPos)
{
   if (tooltip.empty())
      return;
   mNextDrawTooltip.mText = std::move(tooltip);
   mNextDrawTooltip.mContainer = container != nullptr ? container : &mModuleContainer;
   mNextDrawTooltip.mBoxPos = boxPos;
}

void ModularSynth::SetNextDrawTooltip(std::string tooltip, IDrawableModule* module, ofVec2f localBoxPos)
{
   SetNextDrawTooltip(std::move(tooltip), module->GetOwningContainer(), module->GetPosition() + localBoxPos);
}

void ModularSynth::SetMousePosition(ModuleContainer* context, float x, float y)
{
   x = (x + context->GetDrawOffset().x) * context->GetDrawScale() - UserPrefs.mouse_offset_x.Get() + mMainComponent->getScreenX();
   y = (y + context->GetDrawOffset().y) * context->GetDrawScale() - UserPrefs.mouse_offset_y.Get() + mMainComponent->getScreenY();
   Desktop::setMousePosition(juce::Point<int>(x, y));
}

bool ModularSynth::IsMouseButtonHeld(int button) const
{
   if (button >= 0 && button < (int)mIsMouseButtonHeld.size())
      return mIsMouseButtonHeld[button];

   return false;
}

bool ModularSynth::ShouldShowGridSnap() const
{
   return (mMoveModule || (!mGroupSelectedModules.empty() && IsMouseButtonHeld(1))) && (IsKeyModifierComboHeld(KeyModifierCombo::GridSnap) || IsKeyModifierComboHeld(KeyModifierCombo::GridSnapCenter));
}

bool ModularSynth::IsKeyModifierComboHeld(KeyModifierCombo combo) const
{
   if (combo == KeyModifierCombo::FineTune)
      return GetKeyModifiers() == kModifier_Shift;
   if (combo == KeyModifierCombo::GridSnap)
      return GetKeyModifiers() == kModifier_Command;
   if (combo == KeyModifierCombo::GridSnapCenter)
      return GetKeyModifiers() == (kModifier_Command | kModifier_Alt);
   if (combo == KeyModifierCombo::AdjustMinMax)
      return GetKeyModifiers() == kModifier_Command;
   if (combo == KeyModifierCombo::AdjustControlFocus)
      return GetKeyModifiers() == kModifier_Command;
   if (combo == KeyModifierCombo::AdjustSmooth)
      return GetKeyModifiers() == kModifier_Alt;
   if (combo == KeyModifierCombo::Randomize)
      return GetKeyModifiers() == (kModifier_Shift | kModifier_Command);
   return false;
}

IDrawableModule* ModularSynth::GetHoveredRandomizeModule() const
{
   if (IsKeyModifierComboHeld(KeyModifierCombo::Randomize))
   {
      if (gHoveredModule && gHoveredUIControl == nullptr)
         return gHoveredModule;
   }
   return nullptr;
}

void ModularSynth::SetGroupSelectedModules(std::list<IDrawableModule*> modules)
{
   mGroupSelectedModules.clear();
   for (auto* module : modules)
      mGroupSelectedModules.push_back(module);
}

void ModularSynth::MouseMoved(int intX, int intY)
{
   bool changed = (mMousePos.x != intX || mMousePos.y != intY);

   mMousePos.x = intX;
   mMousePos.y = intY;

   if ((IsKeyHeld(' ') || mIsMousePanning) && !IsTouchInterfacePanelZoomed())
   {
      GetDrawOffset() += (ofVec2f(intX, intY) - mLastMoveMouseScreenPos) / gDrawScale;
      mZoomer.CancelMovement();

      if (UserPrefs.wrap_mouse_on_pan.Get() &&
          (intX <= 0 || intY <= 0 || intX >= ofGetWidth() || intY >= ofGetHeight()))
      {
         int wrappedX = (intX + (int)ofGetWidth()) % (int)ofGetWidth();
         int wrappedY = (intY + (int)ofGetHeight()) % (int)ofGetHeight();

         if (intX == 0 && wrappedX == 0)
            wrappedX = ofGetWidth() - 1;
         if (intY == 0 && wrappedY == 0)
            wrappedY = ofGetHeight() - 1;

         Desktop::setMousePosition(juce::Point<int>(wrappedX + mMainComponent->getScreenX(),
                                                    wrappedY + mMainComponent->getScreenY()));

         intX = wrappedX;
         intY = wrappedY;
      }
   }

   mLastMoveMouseScreenPos = ofVec2f(intX, intY);

   if (changed)
   {
      for (auto* modal : mModalFocusItemStack)
      {
         float x = GetMouseX(modal->GetOwningContainer());
         float y = GetMouseY(modal->GetOwningContainer());
         modal->NotifyMouseMoved(x, y);
      }

      mHideTooltipsUntilMouseMove = false;
   }

   if (mMoveModule)
   {
      float x = GetMouseX(&mModuleContainer);
      float y = GetMouseY(&mModuleContainer);

      float oldX, oldY;
      mMoveModule->GetPosition(oldX, oldY);
      float newX = x + mMoveModuleOffsetX;
      float newY = y + mMoveModuleOffsetY;

      if (ShouldShowGridSnap())
      {
         newX = round(newX / UserPrefs.grid_snap_size.Get()) * UserPrefs.grid_snap_size.Get();
         newY = round((newY - mMoveModule->TitleBarHeight()) / UserPrefs.grid_snap_size.Get()) * UserPrefs.grid_snap_size.Get() + mMoveModule->TitleBarHeight();
         if (IsKeyModifierComboHeld(KeyModifierCombo::GridSnapCenter)) // Snap to center of the module
         {
            newX -= std::fmod(mMoveModule->GetRect().width / 2, UserPrefs.grid_snap_size.Get());
            newY -= std::fmod(mMoveModule->GetRect().height / 2, UserPrefs.grid_snap_size.Get());
         }
      }

      mMoveModule->Move(newX - oldX, newY - oldY);

      if (GetKeyModifiers() == kModifier_Shift)
      {
         for (auto* module : mModuleContainer.GetModules())
         {
            if (module == mMoveModule)
               continue;
            for (auto* patchCableSource : module->GetPatchCableSources())
            {
               if (patchCableSource->TestHover(x, y))
               {
                  patchCableSource->FindValidTargets();
                  if (!patchCableSource->IsValidTarget(mMoveModule))
                     continue;

                  if (patchCableSource->GetPatchCables().size() == 0)
                  {
                     PatchCableSource::sAllowInsert = false;
                     patchCableSource->SetTarget(mMoveModule);
                     PatchCableSource::sAllowInsert = true;
                     break;
                  }
                  else if (patchCableSource->GetPatchCables().size() == 1 && patchCableSource->GetTarget() != mMoveModule &&
                           mMoveModule->GetPatchCableSource()) //insert
                  {
                     mMoveModule->GetPatchCableSource()->FindValidTargets();
                     if (mMoveModule->GetPatchCableSource()->IsValidTarget(patchCableSource->GetTarget()))
                     {
                        PatchCableSource::sAllowInsert = false;
                        mMoveModule->SetTarget(patchCableSource->GetTarget());
                        patchCableSource->SetTarget(mMoveModule);
                        PatchCableSource::sAllowInsert = true;
                        break;
                     }
                  }
               }
            }

            if (!mHasAutopatchedToTargetDuringDrag)
            {
               const auto patchCableSources = mMoveModule->GetPatchCableSources();
               for (auto* patchCableSource : patchCableSources)
               {
                  if (patchCableSource && patchCableSource->GetTarget() == nullptr && module->HasTitleBar())
                  {
                     ofRectangle titleBarRect(module->GetPosition().x, module->GetPosition().y - IDrawableModule::TitleBarHeight(), module->IClickable::GetDimensions().x, IDrawableModule::TitleBarHeight());
                     if (titleBarRect.contains(patchCableSource->GetPosition().x, patchCableSource->GetPosition().y))
                     {
                        patchCableSource->FindValidTargets();
                        if (patchCableSource->IsValidTarget(module))
                        {
                           PatchCableSource::sAllowInsert = false;
                           patchCableSource->SetTarget(module);
                           mHasAutopatchedToTargetDuringDrag = true;
                           PatchCableSource::sAllowInsert = true;
                           break;
                        }
                     }
                  }
               }
            }
         }
      }
      else
      {
         mHasAutopatchedToTargetDuringDrag = false;
      }

      return;
   }

   if (changed)
   {
      float x = GetMouseX(&mUILayerModuleContainer);
      float y = GetMouseY(&mUILayerModuleContainer);
      mUILayerModuleContainer.MouseMoved(x, y);

      x = GetMouseX(&mModuleContainer);
      y = GetMouseY(&mModuleContainer);
      mModuleContainer.MouseMoved(x, y);
   }

   if (gHoveredUIControl && changed)
   {
      if (!gHoveredUIControl->IsMouseDown())
      {
         float x = GetMouseX(gHoveredUIControl->GetModuleParent()->GetOwningContainer());
         float y = GetMouseY(gHoveredUIControl->GetModuleParent()->GetOwningContainer());

         float uiX, uiY;
         gHoveredUIControl->GetPosition(uiX, uiY);
         float w, h;
         gHoveredUIControl->GetDimensions(w, h);
         const float kHoverBreakDistance = 5;
         if (x < uiX - kHoverBreakDistance || y < uiY - kHoverBreakDistance || x > uiX + w + kHoverBreakDistance || y > uiY + h + kHoverBreakDistance || //moved far enough away from ui control
             (y < gHoveredUIControl->GetModuleParent()->GetPosition().y && uiY > gHoveredUIControl->GetModuleParent()->GetPosition().y)) //hovering over title bar (and it's not the enable/disable checkbox)
            gHoveredUIControl = nullptr;
      }
   }

   gHoveredModule = GetModuleAtCursor();
}

void ModularSynth::MouseDragged(int intX, int intY, int button, const juce::MouseInputSource& source)
{
   float x = GetMouseX(&mModuleContainer);
   float y = GetMouseY(&mModuleContainer);

   mLastMouseDragPos = ofVec2f(x, y);

   if (button == 3)
      return;

   if ((GetKeyModifiers() & kModifier_Alt) && !mHasDuplicatedDuringDrag)
   {
      std::vector<IDrawableModule*> toDuplicate;
      for (auto module : mGroupSelectedModules)
      {
         if (!module->IsSingleton())
            toDuplicate.push_back(module);
      }
      std::vector<IDrawableModule*> newGroupSelectedModules = DuplicateModules(toDuplicate);
      for (size_t i = 0; i < toDuplicate.size(); ++i)
      {
         if (toDuplicate[i] == mLastClickedModule)
            mLastClickedModule = newGroupSelectedModules[i];
      }
      mGroupSelectedModules = newGroupSelectedModules;

      if (mMoveModule && !mMoveModule->IsSingleton())
         mMoveModule = DuplicateModules({ mMoveModule })[0];

      mHasDuplicatedDuringDrag = true;
   }

   if (mGroupSelectContext != nullptr)
   {
      const float gx = GetMouseX(mGroupSelectContext);
      const float gy = GetMouseY(mGroupSelectContext);
      ofRectangle rect = ofRectangle(ofPoint(MIN(mClickStartX, gx), MIN(mClickStartY, gy)), ofPoint(MAX(mClickStartX, gx), MAX(mClickStartY, gy)));
      if (rect.width > 10 || rect.height > 10)
      {
         mGroupSelectContext->GetModulesWithinRect(rect, mGroupSelectedModules, true);
         if (mGroupSelectedModules.size() > 0)
         {
            for (int i = (int)mGroupSelectedModules.size() - 1; i >= 0; --i) //do this backwards to preserve existing order
               MoveToFront(mGroupSelectedModules[i]);
         }
      }
      else
      {
         mGroupSelectedModules.clear();
      }
   }
   else if (mLastClickedModule)
   {
      float oldX, oldY;
      mLastClickedModule->GetPosition(oldX, oldY);
      float newX = x + mMoveModuleOffsetX;
      float newY = y + mMoveModuleOffsetY;

      if (ShouldShowGridSnap())
      {
         newX = round(newX / UserPrefs.grid_snap_size.Get()) * UserPrefs.grid_snap_size.Get();
         newY = round((newY - mLastClickedModule->TitleBarHeight()) / UserPrefs.grid_snap_size.Get()) * UserPrefs.grid_snap_size.Get() + mLastClickedModule->TitleBarHeight();
         if (IsKeyModifierComboHeld(KeyModifierCombo::GridSnapCenter)) // Snap to center of the module
         {
            newX -= std::fmod(mLastClickedModule->GetRect().width / 2, UserPrefs.grid_snap_size.Get());
            newY -= std::fmod(mLastClickedModule->GetRect().height / 2, UserPrefs.grid_snap_size.Get());
         }
      }

      float adjustedDragX = newX - oldX;
      float adjustedDragY = newY - oldY;

      for (auto module : mGroupSelectedModules)
         module->Move(adjustedDragX, adjustedDragY);
   }

   if (mMoveModule)
   {
      float oldX, oldY;
      mMoveModule->GetPosition(oldX, oldY);
      float newX = x + mMoveModuleOffsetX;
      float newY = y + mMoveModuleOffsetY;

      if (ShouldShowGridSnap())
      {
         newX = round(newX / UserPrefs.grid_snap_size.Get()) * UserPrefs.grid_snap_size.Get();
         newY = round((newY - mMoveModule->TitleBarHeight()) / UserPrefs.grid_snap_size.Get()) * UserPrefs.grid_snap_size.Get() + mMoveModule->TitleBarHeight();
         if (IsKeyModifierComboHeld(KeyModifierCombo::GridSnapCenter)) // Snap to center of the module
         {
            newX -= std::fmod(mMoveModule->GetRect().width / 2, UserPrefs.grid_snap_size.Get());
            newY -= std::fmod(mMoveModule->GetRect().height / 2, UserPrefs.grid_snap_size.Get());
         }
      }

      mMoveModule->Move(newX - oldX, newY - oldY);
   }

   if (mResizeModule)
   {
      float moduleX, moduleY;
      mResizeModule->GetPosition(moduleX, moduleY);
      float newWidth = x - moduleX;
      float newHeight = y - moduleY;
      ofVec2f minimumDimensions = mResizeModule->GetMinimumDimensions();
      newWidth = MAX(newWidth, minimumDimensions.x);
      newHeight = MAX(newHeight, minimumDimensions.y);
      mResizeModule->Resize(newWidth, newHeight);
   }
}

void ModularSynth::MousePressed(int intX, int intY, int button, const juce::MouseInputSource& source)
{
   bool rightButton = button == 2;

   mZoomer.ExitVanityPanningMode();

   MouseMoved(intX, intY);
   mLastClickWasEmptySpace = false;

   if (button >= 0 && button < (int)mIsMouseButtonHeld.size())
      mIsMouseButtonHeld[button] = true;

   float x = GetMouseX(&mModuleContainer);
   float y = GetMouseY(&mModuleContainer);

   mLastMouseDragPos = ofVec2f(x, y);
   mGroupSelectContext = nullptr;

   IKeyboardFocusListener::sKeyboardFocusBeforeClick = IKeyboardFocusListener::GetActiveKeyboardFocus();
   IKeyboardFocusListener::ClearActiveKeyboardFocus(K(notifyListeners));

   if (button == 3)
   {
      mClickStartX = x;
      mClickStartY = y;
      mIsMousePanning = true;
      return;
   }

   if (PatchCable::sActivePatchCable != nullptr)
   {
      if (rightButton)
         PatchCable::sActivePatchCable->Destroy(true);
      return;
   }

   if (mMoveModule)
   {
      mMoveModule = nullptr;
      return;
   }

   if (InMidiMapMode())
   {
      if (gBindToUIControl == gHoveredUIControl) //if it's the same, clear it
         gBindToUIControl = nullptr;
      else
         gBindToUIControl = gHoveredUIControl;
      return;
   }

   //in interface mode, tapping a module opens its panel, and dragging pans the canvas
   mInterfaceTapModule = nullptr;
   if (IsInterfaceMode() && !rightButton && GetTopModalFocusItem() == nullptr && mGroupSelectedModules.empty() && !mQuickSpawn->IsShowing())
   {
      IDrawableModule* module = GetModuleAtCursor();
      bool isUI = module != nullptr && (module->GetOwningContainer() == &mUILayerModuleContainer || module == TheSaveDataPanel || module == mUserPrefsEditor);
      if (!isUI)
      {
         mInterfaceTapModule = module;
         mInterfaceTapPos.set(intX, intY);
         mIsMousePanning = true;
         return;
      }
   }

   if (gHoveredUIControl != nullptr && IsKeyModifierComboHeld(KeyModifierCombo::Randomize))
   {
      gHoveredUIControl->Randomize();
      return;
   }

   if (IDrawableModule* randomizeModule = GetHoveredRandomizeModule())
   {
      randomizeModule->RandomizeModule();
      return;
   }

   IDrawableModule* hoveredUIControlModuleParent = nullptr;
   if (gHoveredUIControl != nullptr)
      hoveredUIControlModuleParent = gHoveredUIControl->GetModuleParent();

   //in repatch mode, the enlarged cable sources overlap UI controls, and should take priority over them
   bool hoveringRepatchCableSource = false;
   if (IsRepatchMode() && hoveredUIControlModuleParent != nullptr)
   {
      for (auto* source : hoveredUIControlModuleParent->GetPatchCableSources())
      {
         if (source->IsHovered())
            hoveringRepatchCableSource = true;
      }
   }

   if (hoveredUIControlModuleParent != nullptr && !hoveredUIControlModuleParent->IsDeleted() && !hoveredUIControlModuleParent->IsHoveringOverResizeHandle() &&
       !IUIControl::WasLastHoverSetManually() && !hoveringRepatchCableSource &&
       mGroupSelectedModules.empty() &&
       mQuickSpawn->IsShowing() == false &&
       (GetTopModalFocusItem() == nullptr || hoveredUIControlModuleParent == GetTopModalFocusItem()))
   {
      //if we have a hovered UI control, clamp clicks within its rect and direct them straight to it
      ofVec2f controlClickPos(GetMouseX(hoveredUIControlModuleParent->GetOwningContainer()), GetMouseY(hoveredUIControlModuleParent->GetOwningContainer()));
      controlClickPos -= gHoveredUIControl->GetParent()->GetPosition();

      ofRectangle controlRect = gHoveredUIControl->GetRect(K(local));
      controlClickPos.x = std::clamp(controlClickPos.x, controlRect.getMinX(), controlRect.getMaxX());
      controlClickPos.y = std::clamp(controlClickPos.y, controlRect.getMinY(), controlRect.getMaxY());

      if (hoveredUIControlModuleParent != TheTitleBar)
         mLastClickedModule = hoveredUIControlModuleParent;

      gHoveredUIControl->TestClick(controlClickPos.x, controlClickPos.y, rightButton);
   }
   else
   {
      if (GetTopModalFocusItem())
      {
         float modalX = GetMouseX(GetTopModalFocusItem()->GetOwningContainer());
         float modalY = GetMouseY(GetTopModalFocusItem()->GetOwningContainer());
         bool clicked = GetTopModalFocusItem()->TestClick(modalX, modalY, rightButton);
         if (!clicked)
         {
            FloatSliderLFOControl* lfo = dynamic_cast<FloatSliderLFOControl*>(GetTopModalFocusItem());
            if (lfo) //if it's an LFO, don't dismiss it if you're adjusting the slider
            {
               FloatSlider* slider = lfo->GetOwner();
               float uiX, uiY;
               slider->GetPosition(uiX, uiY);
               float w, h;
               slider->GetDimensions(w, h);

               if (x < uiX || y < uiY || x > uiX + w || y > uiY + h)
                  PopModalFocusItem();
            }
            else //otherwise, always dismiss if you click outside it
            {
               PopModalFocusItem();
            }
         }
         else
         {
            return;
         }
      }

      IDrawableModule* clickedModule = GetModuleAtCursor();

      for (auto cable : mPatchCables)
      {
         if (!IsCableCoveredBy(cable, clickedModule) && cable->TestClick(x, y, rightButton))
            return;
      }

      mClickStartX = x;
      mClickStartY = y;
      if (clickedModule == nullptr)
      {
         if (rightButton)
         {
            mIsMousePanning = true;
         }
         else
         {
            bool beginGroupSelect = true;

            //only start lassoing if we have a bit of space from a module, to avoid a common issue I'm seeing where people lasso accidentally
            if (GetModuleAtCursor(7, 7) || GetModuleAtCursor(-7, 7) || GetModuleAtCursor(7, -7) || GetModuleAtCursor(-7, -7))
               beginGroupSelect = false;

            if (beginGroupSelect)
            {
               SetGroupSelectContext(&mModuleContainer);
               gHoveredUIControl = nullptr;
            }
         }
      }
      if (clickedModule != nullptr && clickedModule != TheTitleBar)
      {
         mLastClickedModule = clickedModule;
         mMoveModuleOffsetX = clickedModule->GetPosition().x - x;
         mMoveModuleOffsetY = clickedModule->GetPosition().y - y;
      }
      else
      {
         mLastClickedModule = nullptr;
      }
      mHasDuplicatedDuringDrag = false;

      if (mGroupSelectedModules.empty() == false && clickedModule != TheTitleBar) //let title bar clicks through, so the touch mode delete button can act on the selection
      {
         if (!VectorContains(clickedModule, mGroupSelectedModules))
            mGroupSelectedModules.clear();
         return;
      }

      bool quickSpawnWasShowing = mQuickSpawn != nullptr && mQuickSpawn->IsShowing(); //so a click that opens it (e.g. the title bar's spawn button) doesn't immediately close it
      if (clickedModule)
      {
         x = GetMouseX(clickedModule->GetModuleParent()->GetOwningContainer());
         y = GetMouseY(clickedModule->GetModuleParent()->GetOwningContainer());
         CheckClick(clickedModule, x, y, rightButton);
      }
      else if (TheSaveDataPanel != nullptr)
      {
         TheSaveDataPanel->SetModule(nullptr);
      }

      if (clickedModule == nullptr)
         mLastClickWasEmptySpace = true;

      if (quickSpawnWasShowing && mQuickSpawn->IsShowing() && clickedModule != mQuickSpawn)
         mQuickSpawn->Hide();
   }
}

bool ModularSynth::IsTouchInterfacePanelShowing() const
{
   return mTouchInterfacePanel != nullptr && mTouchInterfacePanel->IsShowing() && !mTouchInterfacePanel->IsZoomed();
}

bool ModularSynth::IsTouchInterfacePanelZoomed() const
{
   return mTouchInterfacePanel != nullptr && mTouchInterfacePanel->IsShowing() && mTouchInterfacePanel->IsZoomed();
}

IUIControl* ModularSynth::GetTouchInterfaceHeldControl() const
{
   if (!IsTouchInterfacePanelShowing())
      return nullptr;
   return mTouchInterfacePanel->GetHeldLabelControl();
}

void ModularSynth::AddTouchListener(ITouchListener* listener)
{
   if (!VectorContains(listener, mTouchListeners))
      mTouchListeners.push_back(listener);
}

void ModularSynth::RemoveTouchListener(ITouchListener* listener)
{
   RemoveFromVector(listener, mTouchListeners);
   for (auto& touch : mClaimedTouches)
   {
      if (touch.second == listener)
         touch.second = nullptr; //keep it claimed until it lifts, so that it doesn't start doing something else
   }
}

bool ModularSynth::TouchPressed(int touchId, float screenX, float screenY)
{
   TouchReleased(touchId); //in case we missed the release

   if (JoystickTouchPressed(touchId, screenX, screenY))
      return true;

   if (GetTopModalFocusItem() != nullptr || mMoveModule != nullptr) //leave these to the usual mouse handling
      return false;

   if (!mGroupSelectedModules.empty()) //so that touches can drag the selection around, or tap away to deselect it
      return false;

   if (mQuickSpawn->IsShowing()) //tapping away dismisses it
      return false;

   IDrawableModule* module = GetModuleAtScreenPos(screenX, screenY); //only the topmost module gets a chance at it
   ITouchListener* listener = dynamic_cast<ITouchListener*>(module);
   if (listener == nullptr || !VectorContains(listener, mTouchListeners))
      return false;

   for (auto* cable : mPatchCables) //cables drawn over the module get grabbed instead, like they would with the mouse
   {
      ModuleContainer* cableContainer = cable->GetOwningModule()->GetOwningContainer();
      if (!IsCableCoveredBy(cable, module) && cable->IsNear(GetMouseX(cableContainer, screenX), GetMouseY(cableContainer, screenY)))
         return false;
   }

   ModuleContainer* container = module->GetOwningContainer();
   float containerX = GetMouseX(container, screenX);
   float containerY = GetMouseY(container, screenY);
   for (auto* source : module->GetPatchCableSources())
   {
      if (source->TestHover(containerX, containerY))
         return false;
   }

   ofVec2f pos = ofVec2f(containerX, containerY) - module->GetPosition();
   if (!listener->WantsTouch(pos.x, pos.y))
      return false;

   mClaimedTouches[touchId] = listener;
   IKeyboardFocusListener::ClearActiveKeyboardFocus(K(notifyListeners));
   listener->TouchPressed(touchId, pos.x, pos.y);
   return true;
}

//the navigation joystick stays usable while other touches are dragging modules, cables, etc
bool ModularSynth::JoystickTouchPressed(int touchId, float screenX, float screenY)
{
   if (mNavigationJoystick == nullptr)
      return false;

   IDrawableModule* module = GetModuleAtScreenPos(screenX, screenY);
   if (module != mNavigationJoystick && module != nullptr && module->GetOwningContainer() == &mUILayerModuleContainer) //something is on top of it
      return false;

   ofVec2f pos = ScreenToModuleLocal(mNavigationJoystick, screenX, screenY);
   if (!mNavigationJoystick->WantsTouch(pos.x, pos.y))
      return false;

   mClaimedTouches[touchId] = mNavigationJoystick;
   mNavigationJoystick->TouchPressed(touchId, pos.x, pos.y);
   return true;
}

bool ModularSynth::TouchMoved(int touchId, float screenX, float screenY)
{
   auto it = mClaimedTouches.find(touchId);
   if (it == mClaimedTouches.end())
      return false;

   if (it->second != nullptr)
   {
      ofVec2f pos = ScreenToModuleLocal(dynamic_cast<IDrawableModule*>(it->second), screenX, screenY);
      it->second->TouchMoved(touchId, pos.x, pos.y);
   }
   return true;
}

ofVec2f ModularSynth::ScreenToModuleLocal(IDrawableModule* module, float screenX, float screenY)
{
   ModuleContainer* container = module->GetOwningContainer();
   return ofVec2f(GetMouseX(container, screenX), GetMouseY(container, screenY)) - module->GetPosition();
}

//whether a press on module should go to it rather than to cable, because the module is drawn above the cable
bool ModularSynth::IsCableCoveredBy(PatchCable* cable, IDrawableModule* module)
{
   if (module == nullptr)
      return false;

   IDrawableModule* targetedModule = (cable->GetTarget() != nullptr) ? cable->GetTarget()->GetModuleParent() : nullptr;
   if (targetedModule != nullptr && (module == targetedModule || module == targetedModule->GetParent())) //cables are drawn over the modules they connect to
      return false;

   return module == GetTopModalFocusItem() || module == mNavigationJoystick || module->AlwaysOnTop() || mModuleContainer.IsHigherThan(module, cable->GetOwningModule());
}

bool ModularSynth::TouchReleased(int touchId)
{
   auto it = mClaimedTouches.find(touchId);
   if (it == mClaimedTouches.end())
      return false;

   ITouchListener* listener = it->second;
   mClaimedTouches.erase(it);
   if (listener != nullptr)
      listener->TouchReleased(touchId);
   return true;
}

void ModularSynth::DeleteGroupSelectedModules()
{
   for (auto module : mGroupSelectedModules)
      module->GetOwningContainer()->DeleteModule(module);
   mGroupSelectedModules.clear();
}

void ModularSynth::ToggleQuickSpawn()
{
   if (mQuickSpawn != nullptr && mQuickSpawn->IsShowing())
   {
      mQuickSpawn->Hide();
   }
   else
   {
      mQuickSpawn->ShowSpawnCategoriesPopup();
   }
}

void ModularSynth::MouseScrolled(float xScroll, float yScroll, bool isSmoothScroll, bool isInvertedScroll, bool canZoomCanvas)
{
   xScroll *= UserPrefs.scroll_multiplier_horizontal.Get();
   yScroll *= UserPrefs.scroll_multiplier_vertical.Get();

   if (IsKeyHeld(' ') || (GetModuleAtCursor() == nullptr && gHoveredUIControl == nullptr) || (dynamic_cast<Prefab*>(GetModuleAtCursor()) != nullptr && gHoveredUIControl == nullptr))
   {
      if (canZoomCanvas)
         ZoomView(yScroll / 50, true);
   }
   else if (gHoveredUIControl && dynamic_cast<ClickButton*>(gHoveredUIControl) == nullptr)
   {
      //if the hovered dropdown's popup is open, the popup gets the scroll and pages; the value stays put.
      //(the hover-break check in MouseMoved only runs when the mouse moves, so click-to-open then
      // scroll-without-moving leaves this dropdown hovered.)
      if (auto* hoveredDropdown = dynamic_cast<DropdownList*>(gHoveredUIControl))
      {
         IDrawableModule* popup = hoveredDropdown->GetModalDropdown();
         if (GetTopModalFocusItem() == popup)
         {
            popup->NotifyMouseScrolled(GetMouseX(popup->GetOwningContainer()), GetMouseY(popup->GetOwningContainer()), xScroll, yScroll, isSmoothScroll, isInvertedScroll);
            return;
         }
      }

#if JUCE_WINDOWS
      yScroll += xScroll / 4; //taking advantage of logitech horizontal scroll wheel
#endif

      TextEntry* textEntry = dynamic_cast<TextEntry*>(gHoveredUIControl);
      if (textEntry)
      {
         if (isSmoothScroll) //slow this down into steps if you're using a smooth trackpad
         {
            if (fabs(yScroll) < .1f) //need more than a miniscule change
               return;
            static float sLastSmoothScrollTimeMs = -999;
            if (sLastSmoothScrollTimeMs + 100 > gTime)
               return;
            sLastSmoothScrollTimeMs = gTime;
         }
         float val = textEntry->GetValue();
         float change = yScroll > 0 ? 1 : -1;
         if (IsKeyModifierComboHeld(KeyModifierCombo::FineTune))
            change *= .01f;
         float min, max;
         textEntry->GetRange(min, max);
         textEntry->SetValue(std::clamp(val + change, min, max), NextBufferTime(false));
         return;
      }

      float val = gHoveredUIControl->GetMidiValue();
      float movementScale = 3;
      const auto floatSlider = dynamic_cast<FloatSlider*>(gHoveredUIControl);
      const auto intSlider = dynamic_cast<IntSlider*>(gHoveredUIControl);
      const auto clickButton = dynamic_cast<ClickButton*>(gHoveredUIControl);
      const auto dropDownList = dynamic_cast<DropdownList*>(gHoveredUIControl);

      if (dropDownList)
      {
         auto increment = (yScroll > 0 ? 1. : -1.) / dropDownList->GetNumValues();
         if (IsKeyModifierComboHeld(KeyModifierCombo::FineTune))
            increment *= 3 * UserPrefs.scroll_multiplier_vertical.Get();
         if (gHoveredUIControl->InvertScrollDirection())
            increment *= -1;
         auto value = dropDownList->GetMidiValue();
         value += increment;
         dropDownList->SetFromMidiCC(value, NextBufferTime(false), SetValueMethod::Increment);
         return;
      }

      if (floatSlider || intSlider)
      {
         float w, h;
         gHoveredUIControl->GetDimensions(w, h);
         movementScale = 200.0f / w;
      }

      if (IsKeyModifierComboHeld(KeyModifierCombo::FineTune))
         movementScale *= .01f;

      if (clickButton)
         return;

      float change = yScroll / 100 * movementScale;

      if (floatSlider && floatSlider->GetModulator() && floatSlider->GetModulator()->Active() && floatSlider->GetModulator()->CanAdjustRange())
      {
         IModulator* modulator = floatSlider->GetModulator();
         float min = floatSlider->GetMin();
         float max = floatSlider->GetMax();
         float modMin = ofMap(modulator->GetMin(), min, max, 0, 1);
         float modMax = ofMap(modulator->GetMax(), min, max, 0, 1);

         modulator->GetMin() = ofMap(modMin - change, 0, 1, min, max, K(clamp));
         modulator->GetMax() = ofMap(modMax + change, 0, 1, min, max, K(clamp));

         return;
      }

      if (gHoveredUIControl->InvertScrollDirection())
         val -= change;
      else
         val += change;
      val = ofClamp(val, 0, 1);
      gHoveredUIControl->SetFromMidiCC(val, NextBufferTime(false), SetValueMethod::Increment);

      gHoveredUIControl->NotifyMouseScrolled(GetMouseX(&mModuleContainer), GetMouseY(&mModuleContainer), xScroll, yScroll, isSmoothScroll, isInvertedScroll);
   }
   else
   {
      IDrawableModule* module = GetModuleAtCursor();
      if (module)
         module->NotifyMouseScrolled(GetMouseX(module->GetOwningContainer()), GetMouseY(module->GetOwningContainer()), xScroll, yScroll, isSmoothScroll, isInvertedScroll);
   }
}

void ModularSynth::MouseMagnify(int intX, int intY, float scaleFactor, const juce::MouseInputSource& source)
{
   mMousePos.x = intX;
   mMousePos.y = intY;
   ZoomView(scaleFactor - 1, true);
}

//in touch navigation mode, touches on the canvas pan/zoom, but some places still need regular clicks
bool ModularSynth::ShouldTouchAlwaysClick(int x, int y)
{
   if (IsTouchInterfacePanelZoomed()) //don't let a second finger interrupt the click to start a pan/zoom that isn't allowed
      return true;

   if (!mModalFocusItemStack.empty()) //popup menus (e.g. the title bar's main menu) need to be tappable and dismissable
      return true;

   if (mMoveModule != nullptr) //a freshly spawned module stuck to the cursor gets placed with a tap
      return true;

   //the title bar and other UI-layer elements
   float uiX = GetMouseX(&mUILayerModuleContainer, x);
   float uiY = GetMouseY(&mUILayerModuleContainer, y);
   return mUILayerModuleContainer.GetModuleAt(uiX, uiY) != nullptr;
}

bool ModularSynth::InMidiMapMode()
{
   return IsKeyHeld('m', kModifier_Shift);
}

bool ModularSynth::ShouldAccentuateActiveModules() const
{
   return IsKeyHeld('s', kModifier_Shift);
}

bool ModularSynth::ShouldDimModule(IDrawableModule* module)
{
   if (TheSynth->GetGroupSelectedModules().empty() == false)
   {
      if (!VectorContains(module->GetModuleParent(), TheSynth->GetGroupSelectedModules()))
         return true;
   }

   if (PatchCable::sActivePatchCable &&
       (PatchCable::sActivePatchCable->GetConnectionType() != kConnectionType_Modulator && PatchCable::sActivePatchCable->GetConnectionType() != kConnectionType_UIControl && PatchCable::sActivePatchCable->GetConnectionType() != kConnectionType_ValueSetter) &&
       !PatchCable::sActivePatchCable->IsValidTarget(module))
   {
      return true;
   }

   if (TheSynth->GetHeldSample() != nullptr && !module->CanDropSample())
      return true;

   if (ScriptModule::sHasLoadedUntrustedScript &&
       dynamic_cast<ScriptModule*>(module) == nullptr &&
       dynamic_cast<ScriptWarningPopup*>(module) == nullptr)
      return true;

   return false;
}

void ModularSynth::RegisterPatchCable(PatchCable* cable)
{
   mPatchCables.push_back(cable);
}

void ModularSynth::UnregisterPatchCable(PatchCable* cable)
{
   RemoveFromVector(cable, mPatchCables);
}

void ModularSynth::PushModalFocusItem(IDrawableModule* item)
{
   mModalFocusItemStack.push_back(item);
}

void ModularSynth::PopModalFocusItem()
{
   if (mModalFocusItemStack.empty() == false)
      mModalFocusItemStack.pop_back();
}

IDrawableModule* ModularSynth::GetTopModalFocusItem() const
{
   if (mModalFocusItemStack.empty())
      return nullptr;
   return mModalFocusItemStack.back();
}

bool ModularSynth::IsModalFocusItem(IDrawableModule* item) const
{
   return std::find(mModalFocusItemStack.begin(), mModalFocusItemStack.end(), item) != mModalFocusItemStack.end();
}

IDrawableModule* ModularSynth::GetModuleAtScreenPos(float screenX, float screenY)
{
   IDrawableModule* uiLayerModule = mUILayerModuleContainer.GetModuleAt(GetMouseX(&mUILayerModuleContainer, screenX), GetMouseY(&mUILayerModuleContainer, screenY));
   if (uiLayerModule)
      return uiLayerModule;

   return mModuleContainer.GetModuleAt(GetMouseX(&mModuleContainer, screenX), GetMouseY(&mModuleContainer, screenY));
}

IDrawableModule* ModularSynth::GetModuleAtCursor(int offsetX /*=0*/, int offsetY /*=0*/)
{
   float x = GetMouseX(&mUILayerModuleContainer) + offsetX;
   float y = GetMouseY(&mUILayerModuleContainer) + offsetY;
   IDrawableModule* uiLayerModule = mUILayerModuleContainer.GetModuleAt(x, y);
   if (uiLayerModule)
      return uiLayerModule;

   x = GetMouseX(&mModuleContainer) + offsetX;
   y = GetMouseY(&mModuleContainer) + offsetY;
   return mModuleContainer.GetModuleAt(x, y);
}

void ModularSynth::CheckClick(IDrawableModule* clickedModule, float x, float y, bool rightButton)
{
   if (clickedModule != TheTitleBar && clickedModule != mNavigationJoystick) //the joystick stays behind the rest of the UI layer
      MoveToFront(clickedModule);

   //check to see if we clicked in the move area
   ofRectangle moduleRect = clickedModule->GetRect();
   float modulePosX = x - moduleRect.x;
   float modulePosY = y - moduleRect.y;

   if (modulePosY < 0 &&
       clickedModule->GetOwningContainer() != &mUILayerModuleContainer && //UI layer modules (title bar, settings, etc) are fixed in place
       (!clickedModule->HasEnabledCheckbox() || modulePosX > 20) && modulePosX < moduleRect.width - 15)
      SetMoveModule(clickedModule, moduleRect.x - x, moduleRect.y - y, false);

   float parentX = 0;
   float parentY = 0;
   if (clickedModule->GetParent())
      clickedModule->GetParent()->GetPosition(parentX, parentY);

   //do the regular click
   clickedModule->TestClick(x - parentX, y - parentY, rightButton);
}

void ModularSynth::MoveToFront(IDrawableModule* module)
{
   if (module->GetOwningContainer())
      module->GetOwningContainer()->MoveToFront(module);
}

void ModularSynth::OnModuleDeleted(IDrawableModule* module)
{
   if (!module->CanBeDeleted() || module->IsDeleted())
      return;

   mDeletedModules.push_back(module);

   mAudioThreadMutex.Lock("delete");

   std::list<PatchCable*> cablesToRemove;
   for (auto* cable : mPatchCables)
   {
      if (cable->GetOwningModule() == module)
         cablesToRemove.push_back(cable);
   }
   for (auto* cable : cablesToRemove)
      RemoveFromVector(cable, mPatchCables);

   RemoveFromVector(dynamic_cast<IAudioSource*>(module), mSources);
   RemoveFromVector(module, mLissajousDrawers);
   TheTransport->RemoveAudioPoller(dynamic_cast<IAudioPoller*>(module));
   //delete module; TODO(Ryan) deleting is hard... need to clear out everything with a reference to this, or switch to smart pointers

   if (module == TheChaosEngine)
      TheChaosEngine = nullptr;
   if (module == TheLFOController)
      TheLFOController = nullptr;

   mAudioThreadMutex.Unlock();
}

void ModularSynth::MouseReleased(int intX, int intY, int button, const juce::MouseInputSource& source)
{
   mMousePos.x = intX;
   mMousePos.y = intY;
   mMouseMovedSignificantlySincePressed = source.hasMovedSignificantlySincePressed();

   if (button >= 0 && button < (int)mIsMouseButtonHeld.size())
      mIsMouseButtonHeld[button] = false;

   mIsMousePanning = false;

   bool rightButton = button == 2;

   if (button == 3)
      return;

   float x = GetMouseX(&mModuleContainer);
   float y = GetMouseY(&mModuleContainer);

   if (GetTopModalFocusItem())
   {
      GetTopModalFocusItem()->MouseReleased();
   }

   if (mResizeModule)
      mResizeModule = nullptr;

   if (mMoveModule)
   {
      Prefab::sJustReleasedModule = mMoveModule;
      if (!mMouseMovedSignificantlySincePressed)
      {
         if (mMoveModule->WasMinimizeAreaClicked())
         {
            mMoveModule->ToggleMinimized();
            mMoveModule = nullptr;
         }

         if (!mMoveModuleCanStickToCursor)
            mMoveModule = nullptr;
      }
      else
      {
         mMoveModule = nullptr;
      }
   }

   mUILayerModuleContainer.MouseReleased();
   mModuleContainer.MouseReleased();

   if (mHeldSample)
   {
      IDrawableModule* module = GetModuleAtCursor();
      if (module)
      {
         float moduleX, moduleY;
         module->GetPosition(moduleX, moduleY);
         module->SampleDropped(x - moduleX, y - moduleY, GetHeldSample());
      }
      ClearHeldSample();
   }

   if (!mGroupSelectedModules.empty() && !mMouseMovedSignificantlySincePressed)
      mGroupSelectedModules.clear();

   if (mInterfaceTapModule != nullptr)
   {
      const float kMaxTapDistance = 10;
      IDrawableModule* module = mInterfaceTapModule;
      mInterfaceTapModule = nullptr;
      if (!module->IsDeleted() && mInterfaceTapPos.distanceSquared(ofVec2f(intX, intY)) < kMaxTapDistance * kMaxTapDistance)
      {
         if (!mTouchInterfacePanel->ShowForModule(module))
            TheTitleBar->DisplayTemporaryMessage("no controls");
      }
   }

   if (rightButton && mLastClickWasEmptySpace && !mMouseMovedSignificantlySincePressed && mQuickSpawn != nullptr)
      mQuickSpawn->ShowSpawnCategoriesPopup();

   mClickStartX = INT_MAX;
   mClickStartY = INT_MAX;
   mGroupSelectContext = nullptr;
   Prefab::sJustReleasedModule = nullptr;
}

//renders BESPOKE_BENCH_AUDIO seconds of audio from the startup patch as fast as possible, on a thread standing in
//for the audio thread, then prints the timing and quits. the device's own callbacks output silence the whole time in
//this mode, so the patch starts from the same state each run. if BESPOKE_BENCH_OUT is set, the rendered audio is
//written there as raw interleaved 32-bit floats, for comparing output between builds
void ModularSynth::RunAudioBenchmark()
{
   double seconds = atof(getenv("BESPOKE_BENCH_AUDIO"));
   if (seconds <= 0)
      seconds = 10;
   const char* outPath = getenv("BESPOKE_BENCH_OUT");
   const char* repeatsEnv = getenv("BESPOKE_BENCH_REPEATS");
   const int repeats = repeatsEnv != nullptr ? jmax(1, atoi(repeatsEnv)) : 1; //not std::max, which windows.h's max macro breaks

   int oversampling = UserPrefs.oversampling.Get();
   int bufferSize = gBufferSize / oversampling;
   int nChannels = (int)mOutputBuffers.size();
   int numBlocks = (int)(seconds * gSampleRate / oversampling / bufferSize);

   std::thread benchThread([&]()
                           {
                              sIsBenchmarkThread = true;
                              FloatVectorOperations::disableDenormalisedNumberSupport();
                              gRandom = bespoke::core::Xoshiro256ss(1234);

                              std::vector<std::vector<float>> channels(nChannels, std::vector<float>(bufferSize));
                              std::vector<float*> outputs(nChannels);
                              for (int ch = 0; ch < nChannels; ++ch)
                                 outputs[ch] = channels[ch].data();
                              std::vector<float> interleaved;
                              if (outPath != nullptr)
                                 interleaved.reserve((size_t)numBlocks * bufferSize * nChannels);

                              std::vector<double> blockTimes;
                              blockTimes.reserve((size_t)numBlocks * repeats);
                              for (int block = 0; block < numBlocks * repeats; ++block)
                              {
                                 double start = Time::getMillisecondCounterHiRes();
                                 AudioOut(outputs.data(), bufferSize, nChannels);
                                 double elapsed = Time::getMillisecondCounterHiRes() - start;
                                 blockTimes.push_back(elapsed);
                                 if (outPath != nullptr && block < numBlocks)
                                 {
                                    for (int i = 0; i < bufferSize; ++i)
                                    {
                                       for (int ch = 0; ch < nChannels; ++ch)
                                          interleaved.push_back(outputs[ch][i]);
                                    }
                                 }
                              }

                              double totalMs = std::accumulate(blockTimes.begin(), blockTimes.end(), 0.0);
                              std::sort(blockTimes.begin(), blockTimes.end());
                              double blockDurationMs = bufferSize * 1000.0 / (gSampleRate / oversampling);
                              double meanMs = totalMs / blockTimes.size();
                              fprintf(stderr, "BENCH_AUDIO blocks=%d buffer=%d rate=%d total_ms=%.2f mean_ms=%.4f median_ms=%.4f p99_ms=%.4f max_ms=%.4f dsp_load=%.2f%%\n",
                                      (int)blockTimes.size(), bufferSize, gSampleRate / oversampling, totalMs, meanMs,
                                      blockTimes[blockTimes.size() / 2], blockTimes[(size_t)(blockTimes.size() * .99)], blockTimes.back(),
                                      meanMs / blockDurationMs * 100);

                              if (outPath != nullptr)
                              {
                                 FILE* f = fopen(outPath, "wb");
                                 if (f != nullptr)
                                 {
                                    fwrite(interleaved.data(), sizeof(float), interleaved.size(), f);
                                    fclose(f);
                                 }
                              }
                           });
   benchThread.join();

   fflush(stderr);
   std::_Exit(0);
}

void ModularSynth::AudioOut(float* const* output, int bufferSize, int nChannels)
{
   if (kAudioBenchmarkMode && !sIsBenchmarkThread)
   {
      for (int ch = 0; ch < nChannels; ++ch)
         Clear(output[ch], bufferSize);
      return;
   }

   PROFILER(audioOut_total);

   sAudioThreadId = std::this_thread::get_id();

   static bool sFirst = true;
   if (sFirst)
   {
      FloatVectorOperations::disableDenormalisedNumberSupport();
      sFirst = false;
   }

   if (mAudioPaused)
   {
      for (int ch = 0; ch < nChannels; ++ch)
      {
         for (int i = 0; i < bufferSize; ++i)
            output[ch][i] = 0;
      }
      return;
   }

   ScopedMutex mutex(&mAudioThreadMutex, "audioOut()");

   /////////// AUDIO PROCESSING STARTS HERE /////////////
   mNoteOutputQueue->Process();

   int oversampling = UserPrefs.oversampling.Get();

   assert(bufferSize * oversampling == mIOBufferSize);
   assert(nChannels == (int)mOutputBuffers.size());
   assert(mIOBufferSize == gBufferSize); //need to be the same for now
   //if we want these different, need to fix outBuffer here, and also fix audioIn()
   //by now, many assumptions will have to be fixed to support mIOBufferSize and gBufferSize diverging
   for (int ioOffset = 0; ioOffset < mIOBufferSize; ioOffset += gBufferSize)
   {
      for (size_t i = 0; i < mOutputBuffers.size(); ++i)
         Clear(mOutputBuffers[i], mIOBufferSize);

      double elapsed = gInvSampleRateMs * mIOBufferSize;
      gTime += elapsed;
      TheTransport->Advance(elapsed);

      //process all audio
      for (int i = 0; i < mSources.size(); ++i)
         mSources[i]->Process(gTime);

      if (gTime - mLastClapboardTime < 100)
      {
         for (int ch = 0; ch < nChannels; ++ch)
         {
            for (int i = 0; i < bufferSize; ++i)
            {
               float sample = sin(GetPhaseInc(440) * i) * (1 - ((gTime - mLastClapboardTime) / 100));
               mOutputBuffers[ch][i] = sample;
            }
         }
      }

      //put it into speakers
      for (int ch = 0; ch < nChannels; ++ch)
      {
         if (oversampling == 1)
         {
            BufferCopy(output[ch], mOutputBuffers[ch], gBufferSize);
            if (ch < 2)
               mGlobalRecordBuffer->WriteChunk(output[ch], bufferSize, ch);
         }
         else
         {
            for (int sampleIndex = 0; sampleIndex < gBufferSize / oversampling; ++sampleIndex)
            {
               output[ch][sampleIndex] = 0;
               for (int subsampleIndex = 0; subsampleIndex < oversampling; ++subsampleIndex)
               {
                  float sample = mOutputBuffers[ch][sampleIndex * oversampling + subsampleIndex];
                  output[ch][sampleIndex] += sample / oversampling;
                  if (ch < 2)
                     mGlobalRecordBuffer->Write(sample, ch);
               }
            }
         }
      }
   }

   /////////// AUDIO PROCESSING ENDS HERE /////////////
   mRecordingLength += bufferSize * oversampling;
   mRecordingLength = MIN(mRecordingLength, mGlobalRecordBuffer->Size());

   Profiler::PrintCounters();
}

void ModularSynth::AudioIn(const float* const* input, int bufferSize, int nChannels)
{
   if (mAudioPaused || kAudioBenchmarkMode)
      return;

   ScopedMutex mutex(&mAudioThreadMutex, "audioIn()");

   int oversampling = UserPrefs.oversampling.Get();

   assert(bufferSize * oversampling == mIOBufferSize);

   int channelsToProcess = MIN(nChannels, (int)mInputBuffers.size());
   for (int i = 0; i < channelsToProcess; ++i)
   {
      if (oversampling == 1)
      {
         BufferCopy(mInputBuffers[i], input[i], bufferSize);
      }
      else
      {
         for (int sampleIndex = 0; sampleIndex < bufferSize * oversampling; ++sampleIndex)
         {
            mInputBuffers[i][sampleIndex] = input[i][sampleIndex / oversampling];
         }
      }
   }
}

float* ModularSynth::GetInputBuffer(int channel)
{
   assert(channel >= 0 && channel < mInputBuffers.size());
   return mInputBuffers[channel];
}

float* ModularSynth::GetOutputBuffer(int channel)
{
   assert(channel >= 0 && channel < mOutputBuffers.size());
   return mOutputBuffers[channel];
}

void ModularSynth::TriggerClapboard()
{
   mLastClapboardTime = gTime; //for synchronizing internally recorded audio and externally recorded video
}

void ModularSynth::FilesDropped(std::vector<std::string> files, int intX, int intY)
{
   if (files.size() > 0)
   {
      float x = GetMouseX(&mModuleContainer, intX);
      float y = GetMouseY(&mModuleContainer, intY);
      IDrawableModule* target = GetModuleAtCursor();

      if (files.size() == 1 && juce::String(files[0]).endsWith(".bsk"))
      {
         LoadState(files[0]);
         return;
      }

      if (target != nullptr)
      {
         float moduleX, moduleY;
         target->GetPosition(moduleX, moduleY);
         x -= moduleX;
         y -= moduleY;
         target->FilesDropped(files, x, y);
      }
   }
}

struct SourceDepInfo
{
   SourceDepInfo(IAudioSource* me)
   : mMe(me)
   {}
   IAudioSource* mMe;
   std::vector<IAudioSource*> mDeps;
};

void ModularSynth::ArrangeAudioSourceDependencies()
{
   if (mIsLoadingState)
   {
      mArrangeDependenciesWhenLoadCompletes = true;
      return;
   }

   //ofLog() << "Calculating audio source dependencies:";

   std::vector<SourceDepInfo> deps;
   for (int i = 0; i < mSources.size(); ++i)
      deps.push_back(SourceDepInfo(mSources[i]));

   for (int i = 0; i < mSources.size(); ++i)
   {
      for (int j = 0; j < mSources.size(); ++j)
      {
         for (int k = 0; k < mSources[i]->GetNumTargets(); ++k)
         {
            if (mSources[i]->GetTarget(k) != nullptr &&
                mSources[i]->GetTarget(k) == dynamic_cast<IAudioReceiver*>(mSources[j]))
            {
               deps[j].mDeps.push_back(mSources[i]);
            }
         }
      }
   }

   /*for (int i=0; i<deps.size(); ++i)
   {
      string depStr;
      for (int j=0;j<deps[i].mDeps.size();++j)
      {
         depStr += dynamic_cast<IDrawableModule*>(deps[i].mDeps[j])->Name();
         if (j<deps[i].mDeps.size()-1)
            depStr += ", ";
      }
      ofLog() << dynamic_cast<IDrawableModule*>(deps[i].mMe)->Name() << "depends on:" << depStr;
   }*/

   //TODO(Ryan) detect circular dependencies
   const int kMaxLoopCount = 1000; //how many times we loop over the graph before deciding that it must contain a circular dependency
   mSources.clear();
   int loopCount = 0;
   while (deps.size() > 0 && loopCount < kMaxLoopCount) //stupid circular dependency detection, make better
   {
      for (int i = 0; i < deps.size(); ++i)
      {
         bool hasDeps = false;
         for (int j = 0; j < deps[i].mDeps.size(); ++j)
         {
            bool found = false;
            for (int k = 0; k < mSources.size(); ++k)
            {
               if (deps[i].mDeps[j] == mSources[k])
                  found = true;
            }
            if (!found) //has a dep that hasn't been added yet
               hasDeps = true;
         }
         if (!hasDeps)
         {
            mSources.push_back(deps[i].mMe);
            deps.erase(deps.begin() + i);
            i -= 1;
         }
      }
      ++loopCount;
   }

   if (loopCount == kMaxLoopCount) //circular dependency, don't lose the rest of the sources
   {
      mHasCircularDependency = true;
      ofLog() << "circular dependency detected";
      for (int i = 0; i < deps.size(); ++i)
         mSources.push_back(deps[i].mMe);
      FindCircularDependencies();
   }
   else
   {
      if (mHasCircularDependency) //we used to have a circular dependency, now we don't
         ClearCircularDependencyMarkers();
      mHasCircularDependency = false;
   }

   /*ofLog() << "new ordering:";
   for (int i=0; i<mSources.size(); ++i)
      ofLog() << dynamic_cast<IDrawableModule*>(mSources[i])->Name();*/
}

void ModularSynth::FindCircularDependencies()
{
   ClearCircularDependencyMarkers();
   for (int i = 0; i < mSources.size(); ++i)
   {
      std::list<IAudioSource*> chain;
      if (FindCircularDependencySearch(chain, mSources[i]))
         break;
   }
}

bool ModularSynth::FindCircularDependencySearch(std::list<IAudioSource*> chain, IAudioSource* searchFrom)
{
   /*std::string debugString = "FindCircularDependencySearch(): ";
   for (auto& element : chain)
      debugString += dynamic_cast<IDrawableModule*>(element)->GetDisplayName() + "->";
   debugString += dynamic_cast<IDrawableModule*>(searchFrom)->GetDisplayName();
   ofLog() << debugString;*/

   chain.push_back(searchFrom);
   IAudioSource* end = chain.back();
   for (int i = 0; i < end->GetNumTargets(); ++i)
   {
      IAudioReceiver* receiver = end->GetTarget(i);
      IAudioSource* targetAsSource = dynamic_cast<IAudioSource*>(receiver);
      if (targetAsSource != nullptr)
      {
         if (ListContains(targetAsSource, chain)) //found a circular dependency
         {
            std::string debugString = "FindCircularDependencySearch(): found! ";
            for (auto& element : chain)
               debugString += dynamic_cast<IDrawableModule*>(element)->GetDisplayName() + "->";
            debugString += dynamic_cast<IDrawableModule*>(targetAsSource)->GetDisplayName();
            ofLog() << debugString;

            chain.push_back(targetAsSource);
            std::vector<IAudioSource*> chainVec;
            for (auto& element : chain)
               chainVec.push_back(element);
            for (int j = 0; j < (int)chainVec.size() - 1; ++j)
            {
               IDrawableModule* module = dynamic_cast<IDrawableModule*>(chainVec[j]);
               for (int k = 0; k < (int)module->GetPatchCableSources().size(); ++k)
               {
                  if (dynamic_cast<IAudioSource*>(module->GetPatchCableSource(k)->GetTarget()) == chainVec[j + 1])
                     module->GetPatchCableSource(k)->SetIsPartOfCircularDependency(true);
               }
            }

            return true;
         }
         else
         {
            if (FindCircularDependencySearch(chain, targetAsSource))
               return true;
         }
      }
   }

   return false;
}

void ModularSynth::ClearCircularDependencyMarkers()
{
   for (int i = 0; i < mSources.size(); ++i)
   {
      IDrawableModule* module = dynamic_cast<IDrawableModule*>(mSources[i]);
      for (int j = 0; j < (int)module->GetPatchCableSources().size(); ++j)
         module->GetPatchCableSource(j)->SetIsPartOfCircularDependency(false);
   }
}

void ModularSynth::ResetLayout()
{
   mMainComponent->getTopLevelComponent()->setName("bespoke synth");
   mCurrentSaveStatePath = "";

   mModuleContainer.Clear();
   mUILayerModuleContainer.Clear();

   for (int i = 0; i < mDeletedModules.size(); ++i)
      delete mDeletedModules[i];

   mDeletedModules.clear();
   mSources.clear();
   mLissajousDrawers.clear();
   mMoveModule = nullptr;
   TheTransport->ClearListenersAndPollers();
   TheScale->ClearListeners();
   LFOPool::Shutdown();
   IKeyboardFocusListener::ClearActiveKeyboardFocus(!K(notifyListeners));
   ScriptModule::sBackgroundTextString = "";
   ScriptModule::sHasLoadedUntrustedScript = false; //reset
   ScriptModule::sScriptsRequestingInitExecution.clear();

   mErrors.clear();

   std::vector<PatchCable*> cablesToDelete = mPatchCables;
   for (auto cable : cablesToDelete)
      delete cable;
   assert(mPatchCables.size() == 0); //everything should have been cleared out by that

   gBindToUIControl = nullptr;
   mModalFocusItemStack.clear();
   gHoveredUIControl = nullptr;
   mLastClickedModule = nullptr;

   LFOPool::Init();
   mZoomer.Init();

   delete TheTitleBar;
   delete TheSaveDataPanel;
   delete mQuickSpawn;
   delete mTouchInterfacePanel;
   mTouchInterfacePanel = nullptr;
   delete mNavigationJoystick;
   mNavigationJoystick = nullptr;
   mInterfaceTapModule = nullptr;
   delete mUserPrefsEditor;
   delete mNoteOutputQueue;

   TitleBar* titleBar = new TitleBar();
   titleBar->SetPosition(0, 0);
   titleBar->SetName("titlebar");
   titleBar->SetTypeName("titlebar", kModuleCategory_Other);
   titleBar->CreateUIControls();
   titleBar->SetModuleFactory(&mModuleFactory);
   titleBar->Init();
   mUILayerModuleContainer.AddModule(titleBar);

   if (UserPrefs.show_minimap.Get())
   {
      mMinimap = std::make_unique<Minimap>();
      mMinimap->SetName("minimap");
      mMinimap->SetTypeName("minimap", kModuleCategory_Other);
      mMinimap->SetShouldDrawOutline(false);
      mMinimap->CreateUIControls();
      mMinimap->SetShowing(true);
      mMinimap->Init();
      mUILayerModuleContainer.AddModule(mMinimap.get());

      TitleBar::sShowInitialHelpOverlay = false; //don't show initial help popup, it collides with minimap, and a user who has customized the settings likely doesn't need it
   }

   mNavigationJoystick = new NavigationJoystick();
   mNavigationJoystick->SetName("navigationjoystick");
   mNavigationJoystick->SetTypeName("navigationjoystick", kModuleCategory_Other);
   mNavigationJoystick->CreateUIControls();
   mNavigationJoystick->Init();
   mUILayerModuleContainer.AddModule(mNavigationJoystick);

   ModuleSaveDataPanel* saveDataPanel = new ModuleSaveDataPanel();
   saveDataPanel->SetPosition(-200, 50);
   saveDataPanel->SetName("savepanel");
   saveDataPanel->CreateUIControls();
   saveDataPanel->Init();
   mModuleContainer.AddModule(saveDataPanel);

   mQuickSpawn = new QuickSpawnMenu();
   mQuickSpawn->SetName("quickspawn");
   mQuickSpawn->CreateUIControls();
   mQuickSpawn->Init();
   mUILayerModuleContainer.AddModule(mQuickSpawn);
   mModuleContainer.AddModule(mQuickSpawn->GetMainContainerFollower());

   mTouchInterfacePanel = new TouchInterfacePanel();
   mTouchInterfacePanel->SetName("touchinterface");
   mTouchInterfacePanel->SetTypeName("touchinterface", kModuleCategory_Other);
   mTouchInterfacePanel->CreateUIControls();
   mTouchInterfacePanel->Init();
   mUILayerModuleContainer.AddModule(mTouchInterfacePanel);

   mUserPrefsEditor = new UserPrefsEditor();
   mUserPrefsEditor->SetName("userprefseditor");
   mUserPrefsEditor->SetTypeName("userprefseditor", kModuleCategory_Other);
   mUserPrefsEditor->CreateUIControls();
   mUserPrefsEditor->Init();
   mUserPrefsEditor->SetShowing(false);
   mModuleContainer.AddModule(mUserPrefsEditor);
   if (HasFatalError())
   {
      mUserPrefsEditor->Show();
      TheTitleBar->SetShowing(false);
   }
   else
   {
      mWelcomeScreen = new WelcomeScreen();
      mWelcomeScreen->SetName("welcome");
      mWelcomeScreen->CreateUIControls();
      mWelcomeScreen->Init();
      mWelcomeScreen->SetOwningContainer(GetUIContainer());
      if (!mIsLoadingState && sFrameCount < 10 && UserPrefs.show_welcome_screen.Get())
         mWelcomeScreen->Show();
   }

   GetDrawOffset().set(0, 0);

   SetUIScale(UserPrefs.ui_scale.Get());

   mNoteOutputQueue = new NoteOutputQueue();
}

bool ModularSynth::LoadLayoutFromFile(std::string jsonFile, bool makeDefaultLayout /*= true*/)
{
   ofLog() << "Loading layout: " << jsonFile;
   mLoadedLayoutPath = String(jsonFile).replace(ofToDataPath("").c_str(), "").toStdString();

   ofxJSONElement root;
   bool loaded = root.open(jsonFile);

   if (!loaded)
   {
      LogEvent("Couldn't load, error parsing " + jsonFile, kLogEventType_Error);
      LogEvent("Try loading it up in a json validator", kLogEventType_Error);
      return false;
   }

   LoadLayout(root);

   if (juce::String(jsonFile).endsWith("blank.json"))
   {
      IDrawableModule* gain = FindModule("gain");
      IDrawableModule* splitter = FindModule("splitter");
      IDrawableModule* output1 = FindModule("output 1");
      IDrawableModule* output2 = FindModule("output 2");
      if (output1 != nullptr && output1->GetPosition().y > ofGetHeight() / gDrawScale - 40)
      {
         float offset = ofGetHeight() / gDrawScale - output1->GetPosition().y - 40;
         if (gain != nullptr)
            gain->SetPosition(gain->GetPosition().x, gain->GetPosition().y + offset);
         if (splitter != nullptr)
            splitter->SetPosition(splitter->GetPosition().x, splitter->GetPosition().y + offset);
         if (output1 != nullptr)
            output1->SetPosition(output1->GetPosition().x, output1->GetPosition().y + offset);
         if (output2 != nullptr)
            output2->SetPosition(output2->GetPosition().x, output2->GetPosition().y + offset);
      }

      if (output2 != nullptr && output2->GetPosition().x > ofGetWidth() / gDrawScale - 100)
      {
         float offset = ofGetWidth() / gDrawScale - output2->GetPosition().x - 100;
         if (gain != nullptr)
            gain->SetPosition(gain->GetPosition().x + offset, gain->GetPosition().y);
         if (splitter != nullptr)
            splitter->SetPosition(splitter->GetPosition().x + offset, splitter->GetPosition().y);
         if (output1 != nullptr)
            output1->SetPosition(output1->GetPosition().x + offset, output1->GetPosition().y);
         if (output2 != nullptr)
            output2->SetPosition(output2->GetPosition().x + offset, output2->GetPosition().y);
      }
   }

   if (makeDefaultLayout)
      UpdateUserPrefsLayout();

   return true;
}

bool ModularSynth::LoadLayoutFromString(std::string jsonString)
{
   ofxJSONElement root;
   bool loaded = root.parse(jsonString);

   if (!loaded)
   {
      LogEvent("Couldn't load, error parsing json string", kLogEventType_Error);
      ofLog() << jsonString;
      return false;
   }

   LoadLayout(root);
   return true;
}

void ModularSynth::LoadLayout(ofxJSONElement json)
{
   ScriptModule::UninitializePython();
   Transport::sDoEventLookahead = false;

   //ofLoadURLAsync("http://bespoke.com/telemetry/"+jsonFile);

   ScopedMutex mutex(&mAudioThreadMutex, "LoadLayout()");
   std::lock_guard<std::recursive_mutex> renderLock(mRenderLock);

   ResetLayout();

   mModuleContainer.LoadModules(json["modules"]);
   mUILayerModuleContainer.LoadModules(json["ui_modules"]);

   //timer.PrintCosts();

   mZoomer.LoadFromSaveData(json["zoomlocations"]);
   ArrangeAudioSourceDependencies();
}

void ModularSynth::UpdateUserPrefsLayout()
{
   //mUserPrefsFile["layout"] = mLoadedLayoutPath;
   //mUserPrefsFile.save(GetUserPrefsPath(), true);
}

void ModularSynth::AddExtraPoller(IPollable* poller)
{
   if (!ListContains(poller, mExtraPollers))
      mExtraPollers.push_front(poller);
}

void ModularSynth::RemoveExtraPoller(IPollable* poller)
{
   if (ListContains(poller, mExtraPollers))
      mExtraPollers.remove(poller);
}

IDrawableModule* ModularSynth::CreateModule(const ofxJSONElement& moduleInfo)
{
   IDrawableModule* module = nullptr;

   try
   {
      if (moduleInfo["comment_out"].asBool()) //hack since json doesn't allow comments
         return nullptr;

      std::string type = moduleInfo["type"].asString();
      type = ModuleFactory::FixUpTypeName(type);

      try
      {
         if (type == "transport")
            module = TheTransport;
         else if (type == "scale")
            module = TheScale;
         else
            module = mModuleFactory.MakeModule(type);

         if (module == nullptr)
         {
            LogEvent("Couldn't create unknown module type \"" + type + "\"", kLogEventType_Error);
            return nullptr;
         }

         if (module->IsSingleton() == false)
            module->CreateUIControls();
         module->LoadBasics(moduleInfo, type);
         assert(strlen(module->Name()) > 0);
      }
      catch (UnknownModuleException& e)
      {
         LogEvent("Couldn't find referenced module \"" + e.mSearchName + "\" when loading \"" + moduleInfo["name"].asString() + "\"", kLogEventType_Error);
      }
   }
   catch (Json::LogicError& e)
   {
      TheSynth->LogEvent(__PRETTY_FUNCTION__ + std::string(" json error: ") + e.what(), kLogEventType_Error);
   }

   return module;
}

void ModularSynth::SetUpModule(IDrawableModule* module, const ofxJSONElement& moduleInfo)
{
   assert(module != nullptr);

   try
   {
      mIsLoadingModule = true;
      module->LoadLayoutBase(moduleInfo);
      mIsLoadingModule = false;
   }
   catch (UnknownModuleException& e)
   {
      LogEvent("Couldn't find referenced module \"" + e.mSearchName + "\" when setting up \"" + moduleInfo["name"].asString() + "\"", kLogEventType_Error);
   }
}

void ModularSynth::OnModuleAdded(IDrawableModule* module)
{
   IAudioSource* source = dynamic_cast<IAudioSource*>(module);
   if (source)
      mSources.push_back(source);
}

void ModularSynth::AddDynamicModule(IDrawableModule* module)
{
   mModuleContainer.AddModule(module);
}

void ModularSynth::ScheduleEnvelopeEditorSpawn(ADSRDisplay* adsrDisplay)
{
   mScheduledEnvelopeEditorSpawnDisplay = adsrDisplay;
}

IDrawableModule* ModularSynth::FindModule(std::string name, bool fail)
{
   if (name[0] == '$')
   {
      if (Prefab::sLoadingPrefab)
      {
         if (fail)
            throw UnknownModuleException(name);
         return nullptr;
      }
      return mModuleContainer.FindModule(name.substr(1, name.length() - 1), fail);
   }
   return mModuleContainer.FindModule(IClickable::sPathLoadContext + name, fail);
}

MidiController* ModularSynth::FindMidiController(std::string name, bool fail)
{
   if (name == "")
      return nullptr;

   MidiController* m = nullptr;

   try
   {
      m = dynamic_cast<MidiController*>(FindModule(name, fail));
      if (m == nullptr && fail)
         throw WrongModuleTypeException();
   }
   catch (UnknownModuleException& e)
   {
      LogEvent("Couldn't find referenced midi controller \"" + name + "\"", kLogEventType_Error);
   }
   catch (WrongModuleTypeException& e)
   {
      LogEvent("\"" + name + "\" is not a midicontroller", kLogEventType_Error);
   }

   return m;
}

IUIControl* ModularSynth::FindUIControl(std::string path)
{
   if (path == "")
      return nullptr;
   if (path[0] == '$')
   {
      if (Prefab::sLoadingPrefab)
         return nullptr;
      return mModuleContainer.FindUIControl(path.substr(1, path.length() - 1));
   }
   return mModuleContainer.FindUIControl(IClickable::sPathLoadContext + path);
}

void ModularSynth::GrabSample(ChannelBuffer* data, std::string name, bool window, int numBars)
{
   delete mHeldSample;
   mHeldSample = new Sample();
   mHeldSample->Create(data);
   mHeldSample->SetName(name);
   mHeldSample->SetNumBars(numBars);

   //window sample to avoid clicks
   if (window)
   {
      int length = data->BufferSize();
      const int fadeSamples = 15;
      if (length > fadeSamples * 2) //only window if there's enough space
      {
         for (int i = 0; i < fadeSamples; ++i)
         {
            for (int ch = 0; ch < mHeldSample->NumChannels(); ++ch)
            {
               float fade = float(i) / fadeSamples;
               mHeldSample->Data()->GetChannel(ch)[i] *= fade;
               mHeldSample->Data()->GetChannel(ch)[length - 1 - i] *= fade;
            }
         }
      }
   }
}

void ModularSynth::GrabSample(std::string filePath)
{
   delete mHeldSample;
   mHeldSample = new Sample();
   mHeldSample->Read(filePath.c_str());
}

void ModularSynth::ClearHeldSample()
{
   delete mHeldSample;
   mHeldSample = nullptr;
}

void ModularSynth::LogEvent(std::string event, LogEventType type)
{
   if (IsMainThread())
   {
      if (type == kLogEventType_Warning)
         !ofLog() << "warning: " << event;
      if (type == kLogEventType_Error)
         !ofLog() << "error: " << event;

      if (type == kLogEventType_Error)
         mErrors.push_back(event);
      mEvents.push_back(LogEventItem(gTime, event, type));
      if (mEvents.size() > 30)
         mEvents.pop_front();
   }
   else
   {
      mMultithreadEventQueue.produce(LogEventItem(gTime, event, type));
   }
}

//duplicates the modules as one operation, so connections between them (and within them, e.g. inside a prefab) go to the copies
std::vector<IDrawableModule*> ModularSynth::DuplicateModules(const std::vector<IDrawableModule*>& modules)
{
   struct Duplicate
   {
      IDrawableModule* mOriginal{ nullptr };
      IDrawableModule* mCopy{ nullptr };
      ofxJSONElement mLayout;
      juce::MemoryBlock mState;
   };
   std::vector<Duplicate> duplicates;

   //create all of the copies first, so that loading one can find the others
   for (auto* module : modules)
   {
      Duplicate duplicate;
      duplicate.mOriginal = module;
      {
         FileStreamOut out(duplicate.mState);
         module->SaveState(out);
      }
      module->SaveLayoutBase(duplicate.mLayout);
      duplicate.mLayout["name"] = GetUniqueName(duplicate.mLayout["name"].asString(), mModuleContainer.GetModules());
      duplicate.mCopy = CreateModule(duplicate.mLayout);
      assert(duplicate.mCopy);
      mModuleContainer.AddModule(duplicate.mCopy);
      mCurrentlyDuplicatingModules.push_back({ module->Path(), duplicate.mCopy });
      duplicates.push_back(std::move(duplicate));
   }

   for (auto& duplicate : duplicates)
   {
      SetUpModule(duplicate.mCopy, duplicate.mLayout);
      duplicate.mCopy->Init();
   }

   for (auto& duplicate : duplicates)
   {
      std::string newName = duplicate.mCopy->Name();
      duplicate.mCopy->SetName(duplicate.mOriginal->Name()); //temporarily rename to the same as what we duplicated, so we can load state properly
      FileStreamIn in(duplicate.mState);
      mIsLoadingModule = true;
      duplicate.mCopy->LoadState(in, duplicate.mCopy->LoadModuleSaveStateRev(in));
      mIsLoadingModule = false;
      duplicate.mCopy->SetName(newName.c_str());
   }

   mCurrentlyDuplicatingModules.clear();

   std::vector<IDrawableModule*> ret;
   for (auto& duplicate : duplicates)
      ret.push_back(duplicate.mCopy);
   return ret;
}

//while duplicating, copies load their state under the originals' names, so saved paths point at the originals.
//for a path to one of the modules being duplicated (or something inside one), find the matching thing in its copy instead.
//returns nullptr for paths outside of them.
IClickable* ModularSynth::FindTargetInDuplicate(const std::string& path) const
{
   for (const auto& [fromPath, copy] : mCurrentlyDuplicatingModules)
   {
      if (path == fromPath)
         return copy;
      if (path.size() <= fromPath.size() || path[fromPath.size()] != '~' || path.compare(0, fromPath.size(), fromPath) != 0)
         continue;
      std::string relativePath = path.substr(fromPath.size() + 1);

      if (ModuleContainer* container = copy->GetContainer())
      {
         if (IDrawableModule* module = container->FindModule(relativePath, false))
            return module;
         return container->FindUIControl(relativePath);
      }

      size_t separator = relativePath.find('~');
      if (separator == std::string::npos)
         return copy->FindUIControl(relativePath.c_str(), false);
      if (IDrawableModule* child = copy->FindChild(relativePath.substr(0, separator), false))
         return child->FindUIControl(relativePath.substr(separator + 1).c_str(), false);
      return nullptr;
   }
   return nullptr;
}

//is this target part of one of the copies currently being made?
bool ModularSynth::IsInDuplicate(IClickable* target) const
{
   for (IClickable* parent = target; parent != nullptr; parent = parent->GetParent())
   {
      for (const auto& duplicate : mCurrentlyDuplicatingModules)
      {
         if (parent == duplicate.second)
            return true;
      }
   }
   return false;
}

ofxJSONElement ModularSynth::GetLayout()
{
   ofxJSONElement root;

   root["modules"] = mModuleContainer.WriteModules();
   root["ui_modules"] = mUILayerModuleContainer.WriteModules();
   root["zoomlocations"] = mZoomer.GetSaveData();

   return root;
}

void ModularSynth::SaveLayout(std::string jsonFile, bool makeDefaultLayout /*= true*/)
{
   if (jsonFile.empty())
      jsonFile = ofToDataPath(mLoadedLayoutPath);

   SaveLayout(SaveTarget(jsonFile), makeDefaultLayout);
}

void ModularSynth::SaveLayout(const SaveTarget& target, bool makeDefaultLayout /*= true*/)
{
   ofxJSONElement root = GetLayout();
   root.save(target.GetWritePath(), true);
   if (!target.Commit())
      return;

   mLoadedLayoutPath = String(target.GetPath()).replace(ofToDataPath("").c_str(), "").toStdString();

   TheTitleBar->ListLayouts();
   if (makeDefaultLayout)
      UpdateUserPrefsLayout();
}

void ModularSynth::SaveLayoutAsPopup()
{
   auto onChosen = [this](const juce::FileChooser& chooser)
   {
      SaveLayout(SaveTarget(chooser));
   };
   BrowseForFileToSave("Save current layout as...", File(ofToDataPath("layouts/newlayout.json")), "*.json", onChosen);
}

void ModularSynth::SaveCurrentState()
{
   if (mCurrentSaveStatePath.empty() || IsCurrentSaveStateATemplate())
   {
      SaveStatePopup();
      return;
   }

   SaveState(mCurrentSaveTarget.GetPath() == mCurrentSaveStatePath ? mCurrentSaveTarget : SaveTarget(mCurrentSaveStatePath), false);
}

juce::Component* ModularSynth::GetFileChooserParent() const
{
#if BESPOKE_LINUX
   return nullptr;
#else
   return mMainComponent->getTopLevelComponent();
#endif
}

void ModularSynth::SaveStatePopup()
{
   File targetFile;
   String templateName = "";
   String date = ofGetTimestampString("%Y-%m-%d");
   if (IsCurrentSaveStateATemplate())
      templateName = File(mCurrentSaveStatePath).getFileNameWithoutExtension().toStdString() + "_";

   String savestateDirPath = getDirectoryOrDefault(mCurrentSaveStatePath, "savestate/");
   int counter = 0;
   do
   {
      if (counter == 0)
         targetFile = File(savestateDirPath).getChildFile(templateName + date + ".bsk");
      else
         targetFile = File(savestateDirPath).getChildFile(templateName + date + "_" + ofToString(counter) + ".bsk");
      ++counter;
   } while (targetFile.existsAsFile());

   auto onChosen = [this](const juce::FileChooser& chooser)
   {
      SaveState(SaveTarget(chooser), false);
   };
   BrowseForFileToSave("Save current state as...", targetFile, "*.bsk", onChosen);
}

void ModularSynth::LoadStatePopup()
{
   mShowLoadStatePopup = true;
}

void ModularSynth::LoadStatePopupImp()
{
   String defaultDirectoryOrFile;
   if (!mCurrentSaveStatePath.empty())
      defaultDirectoryOrFile = ofToDataPath(mCurrentSaveStatePath);
   else
      defaultDirectoryOrFile = ofToDataPath("savestate/");

   auto onChosen = [this](const juce::FileChooser& chooser)
   {
      LoadState(SaveTarget(chooser));
   };
   BrowseForFileToOpen("Load state", File(defaultDirectoryOrFile), "*.bsk;*.bskt", onChosen);
}

void ModularSynth::SaveState(std::string file, bool autosave)
{
   SaveState(SaveTarget(file), autosave);
}

void ModularSynth::SaveState(const SaveTarget& target, bool autosave)
{
   mQueuedSaveStateInfo.mTarget = target;
   mQueuedSaveStateInfo.mAutosave = autosave;
   mQueuedSaveStateInfo.mWaitingForScreenshot = true;
   mQueuedSaveStateInfo.mQueued = true;
}

void ModularSynth::CompleteQueuedSaveState()
{
   SaveTarget target = mQueuedSaveStateInfo.mTarget;
   bool autosave = mQueuedSaveStateInfo.mAutosave;
   mQueuedSaveStateInfo.mQueued = false;

   mAudioThreadMutex.Lock("SaveState()");

   mZoomer.WriteCurrentLocation(-1);

   //write to a temp file first, so we don't corrupt data if we crash mid-save
   std::string tmpFilePath = ofToDataPath("tmp");

   {
      FileStreamOut out(tmpFilePath);

      out << std::string("bskfile");
      out << kSaveStateRev;

      if (mScreenshotPixels != nullptr)
      {
         juce::Image image(juce::Image::RGB, WelcomeScreen::kScreenshotWidth, WelcomeScreen::kScreenshotHeight, true);
         for (int ix = 0; ix < WelcomeScreen::kScreenshotWidth; ++ix)
         {
            for (int iy = 0; iy < WelcomeScreen::kScreenshotHeight; ++iy)
            {
               int pos = (ix + (WelcomeScreen::kScreenshotHeight - 1 - iy) * WelcomeScreen::kScreenshotWidth) * 3;
               image.setPixelAt(ix, iy, juce::Colour(mScreenshotPixels[pos], mScreenshotPixels[pos + 1], mScreenshotPixels[pos + 2]));
            }
         }
         juce::MemoryOutputStream stream;
         juce::PNGImageFormat pngWriter;
         pngWriter.writeImageToStream(image, stream);

         int screenshotSize = (int)stream.getDataSize();
         out << screenshotSize;
         out.WriteGeneric(stream.getData(), screenshotSize);
      }
      else
      {
         int screenshotSize = 0;
         out << screenshotSize;
      }

      out << GetLayout().getRawString(true);

      mModuleContainer.SaveState(out);
      mUILayerModuleContainer.SaveState(out);
   }

   mAudioThreadMutex.Unlock();

   //the temp file stays in place if this fails, so the data can still be recovered
   if (target.CommitFrom(juce::File(tmpFilePath)) && !autosave)
   {
      mCurrentSaveStatePath = target.GetPath();
      mCurrentSaveTarget = target;
      std::string filename = File(mCurrentSaveStatePath).getFileName().toStdString();
      mMainComponent->getTopLevelComponent()->setName("bespoke synth - " + filename);
      TheTitleBar->DisplayTemporaryMessage("saved " + filename);
      AddRecentFile(target, true);
   }
}

void ModularSynth::SetStartupSaveStateFile(std::string bskPath)
{
   mStartupSaveStateFile = std::move(bskPath);
}

void ModularSynth::OpenSaveStateFile(std::string bskPath)
{
   if (mInitialized)
      mPendingSaveStateFile = std::move(bskPath);
   else
      mStartupSaveStateFile = std::move(bskPath);
}

void ModularSynth::AddRecentFile(const SaveTarget& target, bool saved)
{
   std::string file = target.GetPath();
   std::string bookmark = target.GetBookmark();
   if (mWorkspaceData["recent_files"].isArray())
   {
      for (int i = 0; i < mWorkspaceData["recent_files"].size(); ++i)
      {
         if (mWorkspaceData["recent_files"][i]["file"] == file)
         {
            if (bookmark.empty())
               bookmark = mWorkspaceData["recent_files"][i]["bookmark"].asString();
            mWorkspaceData["recent_files"].removeIndex(i, nullptr);
            break;
         }
      }

      while (mWorkspaceData["recent_files"].size() > 10)
         mWorkspaceData["recent_files"].removeIndex(0, nullptr);
   }
   ofxJSONElement fileInfo;
   fileInfo["file"] = file;
   fileInfo["time"] = juce::Time::getCurrentTime().toISO8601(true).toStdString();
   fileInfo["saved"] = saved;
   if (!bookmark.empty())
      fileInfo["bookmark"] = bookmark;
   mWorkspaceData["recent_files"].append(fileInfo);
   mWorkspaceData.save(GetWorkspaceDataPath());
}

void ModularSynth::LoadState(std::string file)
{
   LoadState(file == mCurrentSaveTarget.GetPath() ? mCurrentSaveTarget : SaveTarget(file));
}

void ModularSynth::LoadState(const SaveTarget& target)
{
   std::string file = target.GetPath();
   ofLog() << "LoadState() " << file;

   auto stream = target.CreateInputStream();
   if (stream == nullptr)
   {
      LogEvent("couldn't find file " + file, kLogEventType_Error);
      return;
   }

   AddRecentFile(target, false);

   if (mInitialized)
      TitleBar::sShowInitialHelpOverlay = false; //don't show initial help popup

   FileStreamIn in(std::move(stream));

   if (in.Eof())
   {
      LogEvent("File is empty: " + file, kLogEventType_Error);
      return;
   }

   mAudioThreadMutex.Lock("LoadState()");
   LockRender(true);
   mAudioPaused = true;
   mIsLoadingState = true;
   LockRender(false);
   mAudioThreadMutex.Unlock();

   unsigned char* screenshotData = nullptr;
   int screenshotSize = 0;
   std::string jsonLayoutString;

   LoadStateHeader(in, screenshotData, screenshotSize, jsonLayoutString);

   bool layoutLoaded = LoadLayoutFromString(jsonLayoutString);

   if (layoutLoaded)
   {
      mIsLoadingModule = true;
      mModuleContainer.LoadState(in);
      if (ModularSynth::sLastLoadedFileSaveStateRev >= 424)
         mUILayerModuleContainer.LoadState(in);
      mIsLoadingModule = false;

      TheTransport->Reset();
   }

   FileStreamIn::s32BitMode = false;

   if (layoutLoaded) //otherwise the previous patch is still here, and saving shouldn't write it over this file
   {
      mCurrentSaveStatePath = file;
      mCurrentSaveTarget = target;
      File savePath(mCurrentSaveStatePath);
      std::string filename = savePath.getFileName().toStdString();
      mMainComponent->getTopLevelComponent()->setName("bespoke synth - " + filename);
   }

   mAudioThreadMutex.Lock("LoadState()");
   LockRender(true);
   mAudioPaused = false;
   mIsLoadingState = false;
   LockRender(false);
   mAudioThreadMutex.Unlock();
}

//static
void ModularSynth::LoadStateHeader(FileStreamIn& in, unsigned char*& screenshotData, int& screenshotSize, std::string& jsonLayoutString)
{
   // here's a little hack to allow older BSK files that were saved in 32-bit to load.
   uint64_t firstLength[1]{ 0 }; //stays 0 if the file is too short to read
   in.Peek(firstLength, sizeof(uint64_t));
   FileStreamIn::s32BitMode = firstLength[0] >= FileStreamIn::sMaxStringLength;

   std::string headerString;
   in >> headerString;

   if (headerString == "bskfile")
   {
      int fileRev;
      in >> fileRev;
      assert(fileRev <= ModularSynth::kSaveStateRev);
      ModularSynth::sLoadingFileSaveStateRev = fileRev;
      ModularSynth::sLastLoadedFileSaveStateRev = fileRev;

      in >> screenshotSize;
      if (screenshotSize > 0)
      {
         screenshotData = new unsigned char[screenshotSize];
         in.ReadGeneric(screenshotData, screenshotSize);
      }
      else
      {
         screenshotData = nullptr;
      }

      in >> jsonLayoutString;
   }
   else
   {
      screenshotSize = 0;
      screenshotData = nullptr;
      jsonLayoutString = headerString;
   }
}

bool ModularSynth::IsCurrentSaveStateATemplate() const
{
   if (mCurrentSaveStatePath == "")
      return false;
   File savePath(mCurrentSaveStatePath);
   return savePath.getFileExtension().toStdString() == ".bskt";
}

IAudioReceiver* ModularSynth::FindAudioReceiver(std::string name, bool fail)
{
   IAudioReceiver* a = nullptr;

   if (name == "")
      return nullptr;

   try
   {
      a = dynamic_cast<IAudioReceiver*>(FindModule(name, fail));
      if (a == nullptr)
         throw WrongModuleTypeException();
   }
   catch (UnknownModuleException& e)
   {
      LogEvent("Couldn't find referenced audio receiver \"" + name + "\"", kLogEventType_Error);
   }
   catch (WrongModuleTypeException& e)
   {
      LogEvent("\"" + name + "\" is not an audio receiver", kLogEventType_Error);
   }

   return a;
}

INoteReceiver* ModularSynth::FindNoteReceiver(std::string name, bool fail)
{
   INoteReceiver* n = nullptr;

   if (name == "")
      return nullptr;

   try
   {
      n = dynamic_cast<INoteReceiver*>(FindModule(name, fail));
      if (n == nullptr)
         throw WrongModuleTypeException();
   }
   catch (UnknownModuleException& e)
   {
      LogEvent("Couldn't find referenced note receiver \"" + name + "\"", kLogEventType_Error);
   }
   catch (WrongModuleTypeException& e)
   {
      LogEvent("\"" + name + "\" is not a note receiver", kLogEventType_Error);
   }

   return n;
}

void ModularSynth::OnConsoleInput(std::string command /* = "" */)
{
   if (command.empty())
      command = mConsoleText;
   std::vector<std::string> tokens = ofSplitString(command, " ", true, true);

   if (tokens.size() > 0)
   {
      if (tokens[0] == "")
      {
      }
      else if (tokens[0] == "clearerrors")
      {
         mErrors.clear();
      }
      else if (tokens[0] == "clearall")
      {
         mAudioThreadMutex.Lock("clearall");
         std::lock_guard<std::recursive_mutex> renderLock(mRenderLock);
         ResetLayout();
         mAudioThreadMutex.Unlock();
      }
      else if (tokens[0] == "load")
      {
         LoadLayout(ofToDataPath(tokens[1]));
      }
      else if (tokens[0] == "save")
      {
         if (tokens.size() > 1)
            SaveLayout(ofToDataPath(tokens[1]));
         else
            SaveLayout();
      }
      else if (tokens[0] == "write")
      {
         SaveOutput();
      }
      else if (tokens[0] == "reconnect")
      {
         ReconnectMidiDevices();
      }
      else if (tokens[0] == "profiler")
      {
         Profiler::ToggleProfiler();
      }
      else if (tokens[0] == "clear")
      {
         mErrors.clear();
         mEvents.clear();
      }
      else if (tokens[0] == "minimizeall")
      {
         const std::vector<IDrawableModule*> modules = mModuleContainer.GetModules();
         for (auto iter = modules.begin(); iter != modules.end(); ++iter)
         {
            (*iter)->SetMinimized(true);
         }
      }
      else if (tokens[0] == "resettime")
      {
         gTime = 0;
      }
      else if (tokens[0] == "hightime")
      {
         gTime += 1000000;
      }
      else if (tokens[0] == "tempo")
      {
         if (tokens.size() >= 2)
         {
            float tempo = atof(tokens[1].c_str());
            if (tempo > 0)
               TheTransport->SetTempo(tempo);
         }
      }
      else if (tokens[0] == "home")
      {
         mZoomer.GoHome();
      }
      else if (tokens[0] == "saveas")
      {
         SaveLayoutAsPopup();
      }
      else if (tokens[0] == "dev")
      {
         gShowDevModules = true;
         TheTitleBar->SetModuleFactory(&mModuleFactory);
      }
      else if (tokens[0] == "dumpmem")
      {
         DumpUnfreedMemory();
      }
      else if (tokens[0] == "savestate")
      {
         if (tokens.size() >= 2)
            SaveState(ofToDataPath("savestate/" + tokens[1]), false);
      }
      else if (tokens[0] == "loadstate")
      {
         if (tokens.size() >= 2)
            LoadState(ofToDataPath("savestate/" + tokens[1]));
      }
      else if (tokens[0] == "s")
      {
         SaveState(ofToDataPath("savestate/quicksave.bsk"), false);
      }
      else if (tokens[0] == "l")
      {
         LoadState(ofToDataPath("savestate/quicksave.bsk"));
      }
      else if (tokens[0] == "getwindowinfo")
      {
         ofLog() << "pos:(" << mMainComponent->getTopLevelComponent()->getPosition().x << ", " << mMainComponent->getTopLevelComponent()->getPosition().y << ") size:(" << ofGetWidth() << ", " << ofGetHeight() << ")";
      }
      else if (tokens[0] == "getmouse")
      {
         ofLog() << "mouse pos raw:(" << mMousePos.x << ", " << mMousePos.y << ") "
                 << "   mouse pos canvas:(" << GetMouseX(&mModuleContainer) << ", " << GetMouseY(&mModuleContainer) << ")";
      }
      else if (tokens[0] == "screenshotmodule")
      {
         TheTitleBar->GetHelpDisplay()->ScreenshotModule(mModuleContainer.GetModules()[0]);
      }
      else if (tokens[0] == "forcecrash")
      {
         Sample* nullPointer = nullptr;
         ofLog() << ofToString(nullPointer->Data()->GetChannel(0)[0]);
      }
      else if (tokens[0] == "dumpstats")
      {
         DumpStats(false, nullptr);
      }
      else if (tokens[0] == "welcomescreen")
      {
         mWelcomeScreen->Show();
      }
      else if (tokens[0] == "dump" && tokens.size() >= 2)
      {
         IDrawableModule* module = mModuleContainer.FindModule(tokens[1]);
         if (module)
         {
            FileOutputStream output(File(ofToDataPath("dump_" + tokens[1] + "_" + ofGetTimestampString("%Y-%m-%d_%H-%M") + ".txt")));

            if (output.openedOk())
            {
               output.setNewLineString("\n");

               std::string param = "";
               if (tokens.size() >= 3)
                  param = tokens[2];
               module->DumpDebugData(param, output);

               output.flush();
            }
         }
      }
      else
      {
         ofLog() << "Creating: " << mConsoleText;
         ofVec2f grabOffset(-40, 10);
         ModuleFactory::Spawnable spawnable;
         spawnable.mLabel = mConsoleText;
         IDrawableModule* module = SpawnModuleOnTheFly(spawnable, GetMouseX(&mModuleContainer) + grabOffset.x, GetMouseY(&mModuleContainer) + grabOffset.y);
         TheSynth->SetMoveModule(module, grabOffset.x, grabOffset.y, true);
      }
   }
}

void ModularSynth::ClearConsoleInput()
{
   mConsoleText[0] = 0;
   mConsoleEntry->UpdateDisplayString();
}

namespace
{
   class FileTimeComparator
   {
   public:
      int compareElements(juce::File first, juce::File second)
      {
         return (first.getCreationTime() < second.getCreationTime()) ? 1 : ((first.getCreationTime() == second.getCreationTime()) ? 0 : -1);
      }
   };
}

void ModularSynth::DoAutosave()
{
   const int kMaxAutosaveSlots = 10;

   juce::File parentDirectory(ofToDataPath("savestate/autosave"));
   Array<juce::File> autosaveFiles;
   parentDirectory.findChildFiles(autosaveFiles, juce::File::findFiles, false, "*.bsk;*.bskt");
   if (autosaveFiles.size() >= kMaxAutosaveSlots)
   {
      FileTimeComparator cmp;
      autosaveFiles.sort(cmp, false);
      for (int i = kMaxAutosaveSlots; i < autosaveFiles.size(); ++i) //delete oldest files beyond slot limit
         autosaveFiles[i].deleteFile();
   }

   SaveState(ofToDataPath(ofGetTimestampString("savestate/autosave/autosave_%Y-%m-%d_%H-%M-%S.bskt")), true);
}

IDrawableModule* ModularSynth::SpawnModuleOnTheFly(ModuleFactory::Spawnable spawnable, float x, float y, bool addToContainer, std::string name)
{
   if (mInitialized)
      TitleBar::sShowInitialHelpOverlay = false; //don't show initial help popup

   if (sShouldAutosave)
      DoAutosave();

   std::string moduleType = spawnable.mLabel;

   moduleType = ModuleFactory::FixUpTypeName(moduleType);

   switch (spawnable.mSpawnMethod)
   {
      case ModuleFactory::SpawnMethod::Module:
         break;
      case ModuleFactory::SpawnMethod::EffectChain:
         moduleType = "effectchain";
         break;
      case ModuleFactory::SpawnMethod::Prefab:
         moduleType = "prefab";
         break;
      case ModuleFactory::SpawnMethod::Plugin:
         moduleType = "vstplugin";
         break;
      case ModuleFactory::SpawnMethod::MidiController:
         moduleType = "midicontroller";
         break;
      case ModuleFactory::SpawnMethod::Preset:
         moduleType = spawnable.mPresetModuleType;
         break;
   }

   if (name == "")
      name = moduleType;

   ofxJSONElement dummy;
   dummy["type"] = moduleType;
   std::vector<IDrawableModule*> modules = mModuleContainer.GetModules();
   dummy["name"] = GetUniqueName(name, modules);
   dummy["onthefly"] = true;
   dummy["position"][0u] = x;
   dummy["position"][1u] = y;

   IDrawableModule* module = nullptr;

   try
   {
      ScopedMutex mutex(&mAudioThreadMutex, "CreateModule");
      module = CreateModule(dummy);
      if (module != nullptr)
      {
         if (addToContainer)
            mModuleContainer.AddModule(module);
         SetUpModule(module, dummy);
         module->Init();
      }
   }
   catch (LoadingJSONException& e)
   {
      LogEvent("Error spawning \"" + spawnable.mLabel + "\" on the fly", kLogEventType_Warning);
   }
   catch (UnknownModuleException& e)
   {
      LogEvent("Error spawning \"" + spawnable.mLabel + "\" on the fly, couldn't find \"" + e.mSearchName + "\"", kLogEventType_Warning);
   }

   switch (spawnable.mSpawnMethod)
   {
      case ModuleFactory::SpawnMethod::EffectChain:
      {
         EffectChain* effectChain = dynamic_cast<EffectChain*>(module);
         if (effectChain != nullptr)
            effectChain->AddEffect(spawnable.mLabel, spawnable.mLabel, K(onTheFly));
      }
      break;

      case ModuleFactory::SpawnMethod::Prefab:
      {
         Prefab* prefab = dynamic_cast<Prefab*>(module);
         if (prefab != nullptr)
            prefab->LoadPrefab("prefabs" + GetPathSeparator() + spawnable.mLabel);
      }
      break;

      case ModuleFactory::SpawnMethod::Plugin:
      {
         VSTPlugin* plugin = dynamic_cast<VSTPlugin*>(module);
         if (plugin != nullptr)
            plugin->SetVST(spawnable.mPluginDesc);
      }
      break;

      case ModuleFactory::SpawnMethod::MidiController:
      {
         MidiController* controller = dynamic_cast<MidiController*>(module);
         if (controller != nullptr)
         {
            controller->GetSaveData().SetString("devicein", spawnable.mLabel);
            controller->SetUpFromSaveDataBase();
         }
      }
      break;

      case ModuleFactory::SpawnMethod::Preset:
      {
         std::string presetFilePath = ofToDataPath("presets/" + spawnable.mPresetModuleType + "/" + spawnable.mLabel);
         ModuleSaveDataPanel::LoadPreset(module, presetFilePath);
         module->SetName(GetUniqueName(juce::String(spawnable.mLabel).replace(".preset", "").toStdString(), modules).c_str());
      }
      break;

      case ModuleFactory::SpawnMethod::Module:
      {
      }
      break;
   }

   std::vector<IDrawableModule*> allModules;
   TheSynth->GetAllModules(allModules);
   for (auto checkModule : allModules)
   {
      TrackOrganizer* trackOrganizer = dynamic_cast<TrackOrganizer*>(checkModule);
      if (trackOrganizer != nullptr && trackOrganizer->GetBoundingRect().contains(x, y))
      {
         std::vector<IDrawableModule*> container;
         container.push_back(module);
         trackOrganizer->GatherModules(container);
         break;
      }
   }

   return module;
}

void ModularSynth::SetMoveModule(IDrawableModule* module, float offsetX, float offsetY, bool canStickToCursor)
{
   mMoveModule = module;
   mMoveModuleOffsetX = offsetX;
   mMoveModuleOffsetY = offsetY;
   mMoveModuleCanStickToCursor = canStickToCursor;
}

void ModularSynth::AddMidiDevice(MidiDevice* device)
{
   if (!VectorContains(device, mMidiDevices))
      mMidiDevices.push_back(device);
}

void ModularSynth::ReconnectMidiDevices()
{
   for (int i = 0; i < mMidiDevices.size(); ++i)
      mMidiDevices[i]->Reconnect();
}

void ModularSynth::SaveOutput()
{
   ScopedMutex mutex(&mAudioThreadMutex, "SaveOutput()");

   std::string save_prefix = "recording_";
   if (!mCurrentSaveStatePath.empty())
   {
      // This assumes that mCurrentSaveStatePath always has a valid filename at the end
      std::string filename = File(mCurrentSaveStatePath).getFileNameWithoutExtension().toStdString();
      save_prefix = filename + "_";
   }

   std::string filename = ofGetTimestampString(UserPrefs.recordings_path.Get() + save_prefix + "%Y-%m-%d_%H-%M.wav");
   //string filenamePos = ofGetTimestampString("recordings/pos_%Y-%m-%d_%H-%M.wav");

   assert(mRecordingLength <= mGlobalRecordBuffer->Size());

   int channels = 2;
   auto wavFormat = std::make_unique<juce::WavAudioFormat>();
   juce::File outputFile(ofToDataPath(filename));
   outputFile.create();
   auto outputTo = outputFile.createOutputStream();
   assert(outputTo != nullptr);
   //createOutputStream() appends to an existing file, so clear it out to overwrite instead
   outputTo->setPosition(0);
   outputTo->truncate();
   bool b1{ false };
   auto writer = std::unique_ptr<juce::AudioFormatWriter>(wavFormat->createWriterFor(outputTo.release(), gSampleRate, channels, UserPrefs.output_wav_bit_depth.Get(), b1, 0));

   int samplesRemaining = mRecordingLength;
   const int chunkSize = 256;
   float leftChannel[chunkSize];
   float rightChannel[chunkSize];
   float* chunk[2]{ leftChannel, rightChannel };
   while (samplesRemaining > 0)
   {
      int numSamples = MIN(chunkSize, samplesRemaining);
      for (int i = 0; i < numSamples; ++i)
      {
         chunk[0][i] = mGlobalRecordBuffer->GetSample(samplesRemaining - 1, 0);
         chunk[1][i] = mGlobalRecordBuffer->GetSample(samplesRemaining - 1, 1);
         --samplesRemaining;
      }
      writer->writeFromFloatArrays(chunk, channels, numSamples);
   }

   mGlobalRecordBuffer->ClearBuffer();
   mRecordingLength = 0;

   TheTitleBar->DisplayTemporaryMessage("wrote " + filename);
}

const String& ModularSynth::GetTextFromClipboard()
{
#if BESPOKE_MOBILE
   ReadClipboardTextFromSystem();
#endif
   return TheClipboard;
}

void ModularSynth::CopyTextToClipboard(const String& text)
{
   TheClipboard = text;
   SystemClipboard::copyTextToClipboard(text);
}

void ModularSynth::ReadClipboardTextFromSystem()
{
   TheClipboard = SystemClipboard::getTextFromClipboard();
}

void ModularSynth::SetFatalError(std::string error)
{
   if (mFatalError == "")
   {
      mFatalError = error;
      if (mUserPrefsEditor != nullptr)
         mUserPrefsEditor->Show();
      if (TheTitleBar != nullptr)
         TheTitleBar->SetShowing(false);
   }
}

void ConsoleListener::TextEntryActivated(TextEntry* entry)
{
   TheSynth->ClearConsoleInput();
}

void ConsoleListener::TextEntryComplete(TextEntry* entry)
{
   TheSynth->OnConsoleInput();
}