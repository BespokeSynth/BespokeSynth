#pragma once

#undef LoadString //undo some junk from a windows define

#include <limits>
#include "SynthGlobals.h"
#include "IDrawableModule.h"
#include "TextEntry.h"
#include "RollingBuffer.h"
#include "NamedMutex.h"
#include "ofxJSONElement.h"
#include "ModuleFactory.h"
#include "LocationZoomer.h"
#include "EffectFactory.h"
#include "ModuleContainer.h"
#include "Minimap.h"
#include "LockFreeQueue.h"
#include "SaveTarget.h"
#include <thread>

#ifdef BESPOKE_LINUX
#include <climits>

#include <atomic>
#endif

namespace juce
{
   class AudioDeviceManager;
   class AudioFormatManager;
   class Component;
   class OpenGLContext;
   class String;
   class MouseInputSource;
   class AudioPluginFormatManager;
   class KnownPluginList;
}

class IAudioSource;
class IAudioReceiver;
class INoteReceiver;
class MidiDevice;
class Sample;
class PatchCable;
class MidiController;
class QuickSpawnMenu;
class TouchInterfacePanel;
class NavigationJoystick;
class ITouchListener;
class ADSRDisplay;
class UserPrefsEditor;
class Minimap;
class ScriptWarningPopup;
class NoteOutputQueue;
class WelcomeScreen;
struct NVGLUframebuffer;

enum LogEventType
{
   kLogEventType_Verbose,
   kLogEventType_Warning,
   kLogEventType_Error
};

enum class KeyModifierCombo
{
   FineTune,
   GridSnap,
   GridSnapCenter,
   AdjustMinMax,
   AdjustControlFocus,
   AdjustSmooth,
   Randomize,
};

class ConsoleListener : public IDrawableModule, public ITextEntryListener
{
public:
   void GetModuleDimensions(float& width, float& height) override
   {
      width = 1;
      height = 1;
   }
   void TextEntryActivated(TextEntry* entry) override;
   void TextEntryComplete(TextEntry* entry) override;

   bool IsEnabled() const override { return false; }

private:
   void DrawModule() override {}
};

class ModularSynth
{
public:
   ModularSynth();
   virtual ~ModularSynth();

   void Setup(juce::AudioDeviceManager* globalAudioDeviceManager, juce::AudioFormatManager* globalAudioFormatManager, juce::Component* mainComponent, juce::OpenGLContext* openGLContext);
   void LoadResources();
   void InitIOBuffers(int inputChannelCount, int outputChannelCount);
   void Poll();
   void Draw();
   void PostRender();

   void Exit();

   void Focus();

   void KeyPressed(int key, bool isRepeat);
   void KeyReleased(int key);
   void MouseMoved(int x, int y);
   void MouseDragged(int x, int y, int button, const juce::MouseInputSource& source);
   void MousePressed(int x, int y, int button, const juce::MouseInputSource& source);
   void MouseReleased(int x, int y, int button, const juce::MouseInputSource& source);
   void MouseScrolled(float xScroll, float yScroll, bool isSmoothScroll, bool isInvertedScroll, bool canZoomCanvas);
   void MouseMagnify(int x, int y, float scaleFactor, const juce::MouseInputSource& source);
   bool IsTouchNavigationMode() const { return mTouchInteractionMode == TouchInteractionMode::PanZoom; }
   bool IsInterfaceMode() const { return mTouchInteractionMode == TouchInteractionMode::Interface && !IsTouchInterfacePanelZoomed(); } //acts like click mode while zoomed
   bool IsTouchInterfacePanelShowing() const; //false while it's zoomed, since it isn't covering the canvas
   bool IsTouchInterfacePanelZoomed() const;
   IUIControl* GetTouchInterfaceHeldControl() const; //control whose name is being held in the touch interface panel, for midi binding
   void CancelInterfaceTap() { mInterfaceTapModule = nullptr; }
   bool IsRepatchMode() const { return mTouchInteractionMode == TouchInteractionMode::Repatch; }
   void SetResamplingDeviceSampleRate(int rate) { mResamplingDeviceSampleRate = rate; } //0 when not resampling. may be called from the audio thread
   int GetResamplingDeviceSampleRate() const { return mResamplingDeviceSampleRate; }
   void SetTouchInteractionMode(TouchInteractionMode mode) { mTouchInteractionMode = mode; }
   TouchInteractionMode GetTouchInteractionMode() const { return mTouchInteractionMode; }
   void SetShowTouchTooltips(bool show) { mShowTouchTooltips = show; }
   bool ShouldTouchAlwaysClick(int x, int y);
   void FilesDropped(std::vector<std::string> files, int x, int y);

   void AddExtraPoller(IPollable* poller);
   void RemoveExtraPoller(IPollable* poller);

   void AudioOut(float* const* output, int bufferSize, int nChannels);
   void AudioIn(const float* const* input, int bufferSize, int nChannels);

   void OnConsoleInput(std::string command = "");
   void ClearConsoleInput();

   bool IsReady();
   bool IsAudioPaused() const { return mAudioPaused; }
   void SetAudioPaused(bool paused) { mAudioPaused = paused; }

   void AddMidiDevice(MidiDevice* device);
   void ArrangeAudioSourceDependencies();
   IDrawableModule* SpawnModuleOnTheFly(ModuleFactory::Spawnable spawnable, float x, float y, bool addToContainer = true, std::string name = "");

   void SetMoveModule(IDrawableModule* module, float offsetX, float offsetY, bool canStickToCursor);

   int GetNumInputChannels() const { return (int)mInputBuffers.size(); }
   int GetNumOutputChannels() const { return (int)mOutputBuffers.size(); }
   float* GetInputBuffer(int channel);
   float* GetOutputBuffer(int channel);

   IDrawableModule* FindModule(std::string name, bool fail = false);
   IAudioReceiver* FindAudioReceiver(std::string name, bool fail = false);
   INoteReceiver* FindNoteReceiver(std::string name, bool fail = false);
   IUIControl* FindUIControl(std::string path);
   MidiController* FindMidiController(std::string name, bool fail = false);
   void MoveToFront(IDrawableModule* module);
   bool InMidiMapMode();
   void GetAllModules(std::vector<IDrawableModule*>& out) { mModuleContainer.GetAllModules(out); }

   void PushModalFocusItem(IDrawableModule* item);
   void PopModalFocusItem();
   IDrawableModule* GetTopModalFocusItem() const;

   void AddTouchListener(ITouchListener* listener);
   void RemoveTouchListener(ITouchListener* listener);
   //these return true if the touch belongs to a listener, and shouldn't be handled any other way
   bool TouchPressed(int touchId, float screenX, float screenY);
   bool TouchMoved(int touchId, float screenX, float screenY);
   bool TouchReleased(int touchId);

   std::vector<IDrawableModule*> GetModalFocusItemStack() const { return mModalFocusItemStack; }
   bool IsModalFocusItem(IDrawableModule* item) const;

   void LogEvent(std::string event, LogEventType type);
   //tooltips requested this way are drawn on top of everything at the end of this frame's Draw(), taking precedence over hover help.
   //call them while drawing. boxPos is the top-left of the tooltip box.
   void SetNextDrawTooltip(std::string tooltip, ModuleContainer* container = nullptr, ofVec2f boxPos = ofVec2f(FLT_MAX, FLT_MAX)); //FLT_MAX boxPos means near the mouse
   void SetNextDrawTooltip(std::string tooltip, IDrawableModule* module, ofVec2f localBoxPos); //localBoxPos is relative to the module

   bool LoadLayoutFromFile(std::string jsonFile, bool makeDefaultLayout = true);
   bool LoadLayoutFromString(std::string jsonString);
   void LoadLayout(ofxJSONElement json);
   std::string GetLoadedLayout() const { return mLoadedLayoutPath; }
   void ReloadInitialLayout() { mWantReloadInitialLayout = true; }
   bool HasFatalError() { return mFatalError != ""; }

   void AddLissajousDrawer(IDrawableModule* module) { mLissajousDrawers.push_back(module); }
   bool IsLissajousDrawer(IDrawableModule* module) { return VectorContains(module, mLissajousDrawers); }

   void GrabSample(ChannelBuffer* data, std::string name, bool window = false, int numBars = -1);
   void GrabSample(std::string filePath);
   Sample* GetHeldSample() const { return mHeldSample; }
   void ClearHeldSample();

   float GetRawMouseX() { return mMousePos.x; }
   float GetRawMouseY() { return mMousePos.y; }
   float GetScreenSpaceMouseX(ModuleContainer* context, float rawX = FLT_MAX);
   float GetScreenSpaceMouseY(ModuleContainer* context, float rawY = FLT_MAX);
   float GetMouseX(ModuleContainer* context, float rawX = FLT_MAX);
   float GetMouseY(ModuleContainer* context, float rawY = FLT_MAX);
   void SetMousePosition(ModuleContainer* context, float x, float y);
   bool IsMouseButtonHeld(int button) const;
   ofVec2f& GetDrawOffset() { return mModuleContainer.GetDrawOffsetRef(); }
   void SetDrawOffset(ofVec2f offset) { mModuleContainer.SetDrawOffset(offset); }
   const ofRectangle& GetDrawRect() const { return mDrawRect; }
   void SetPixelRatio(double ratio) { mPixelRatio = ratio; }
   double GetPixelRatio() const { return mPixelRatio; }
   long GetFrameCount() { return mFrameCount; }
   void SetUIScale(float scale) { mUILayerModuleContainer.SetDrawScale(scale); }
   float GetUIScale() { return mUILayerModuleContainer.GetDrawScale(); }
   ModuleContainer* GetRootContainer() { return &mModuleContainer; }
   ModuleContainer* GetUIContainer() { return &mUILayerModuleContainer; }
   bool ShouldShowGridSnap() const;
   bool MouseMovedSignificantlySincePressed() const { return mMouseMovedSignificantlySincePressed; }
   bool IsKeyModifierComboHeld(KeyModifierCombo combo) const;
   IDrawableModule* GetHoveredRandomizeModule() const;

   void ZoomView(float zoomAmount, bool fromMouse);
   void SetZoomLevel(float zoomLevel);
   void PanView(float x, float y);
   void PanTo(float x, float y);
   void SetRawSpaceMouseTwist(float twist, bool isUsing)
   {
      mSpaceMouseInfo.mTwist = twist;
      mSpaceMouseInfo.mUsingTwist = isUsing;
   }
   void SetRawSpaceMouseZoom(float zoom, bool isUsing)
   {
      mSpaceMouseInfo.mZoom = zoom;
      mSpaceMouseInfo.mUsingZoom = isUsing;
   }
   void SetRawSpaceMousePan(float x, float y, bool isUsing)
   {
      mSpaceMouseInfo.mPan.set(x, y);
      mSpaceMouseInfo.mUsingPan = isUsing;
   }

   void SetResizeModule(IDrawableModule* module) { mResizeModule = module; }

   void SetGroupSelectContext(ModuleContainer* context)
   {
      if (context != nullptr && IsTouchInterfacePanelZoomed()) //stay focused on the zoomed module
         return;
      mGroupSelectContext = context;
   }
   bool IsGroupSelecting() const { return mGroupSelectContext != nullptr; }

   IDrawableModule* GetMoveModule() { return mMoveModule; }
   ModuleFactory* GetModuleFactory() { return &mModuleFactory; }
   juce::AudioDeviceManager& GetAudioDeviceManager() { return *mGlobalAudioDeviceManager; }
   juce::AudioFormatManager& GetAudioFormatManager() { return *mGlobalAudioFormatManager; }
   juce::AudioPluginFormatManager& GetAudioPluginFormatManager() { return *mAudioPluginFormatManager.get(); }
   juce::KnownPluginList& GetKnownPluginList() { return *mKnownPluginList.get(); }
   juce::Component* GetMainComponent() { return mMainComponent; }
   juce::OpenGLContext* GetOpenGLContext() { return mOpenGLContext; }
   IDrawableModule* GetLastClickedModule() const;
   EffectFactory* GetEffectFactory() { return &mEffectFactory; }
   const std::vector<IDrawableModule*>& GetGroupSelectedModules() const { return mGroupSelectedModules; }
   void DeleteGroupSelectedModules();
   void SetGroupSelectedModules(std::list<IDrawableModule*> modules);
   bool ShouldAccentuateActiveModules() const;
   bool ShouldDimModule(IDrawableModule* module);
   LocationZoomer* GetLocationZoomer() { return &mZoomer; }
   IDrawableModule* GetModuleAtCursor(int offsetX = 0, int offsetY = 0);
   IDrawableModule* GetModuleAtScreenPos(float screenX, float screenY); //the topmost module, including the UI layer
   WelcomeScreen* GetWelcomeScreen() { return mWelcomeScreen; }

   void RegisterPatchCable(PatchCable* cable);
   void UnregisterPatchCable(PatchCable* cable);

   template <class T>
   std::vector<std::string> GetModuleNames() { return mModuleContainer.GetModuleNames<T>(); }

   void LockRender(bool lock)
   {
      if (lock)
      {
         mRenderLock.lock();
      }
      else
      {
         mRenderLock.unlock();
      }
   }
   void UpdateFrameRate(float fps) { mFrameRate = fps; }
   float GetFrameRate() const { return mFrameRate; }
   std::recursive_mutex& GetRenderLock() { return mRenderLock; }
   NamedMutex* GetAudioMutex() { return &mAudioThreadMutex; }
   static std::thread::id GetMainThreadID() { return sMainThreadId; }
   static std::thread::id GetAudioThreadID() { return sAudioThreadId; }
   static std::thread::id GetRenderThreadID() { return sRenderThreadId; }
   NoteOutputQueue* GetNoteOutputQueue() { return mNoteOutputQueue; }

   IDrawableModule* CreateModule(const ofxJSONElement& moduleInfo);
   void SetUpModule(IDrawableModule* module, const ofxJSONElement& moduleInfo);
   void OnModuleAdded(IDrawableModule* module);
   void OnModuleDeleted(IDrawableModule* module);
   void AddDynamicModule(IDrawableModule* module);

   void ScheduleEnvelopeEditorSpawn(ADSRDisplay* adsrDisplay);

   bool IsLoadingState() const { return mIsLoadingState; }
   bool IsLoadingModule() const { return mIsLoadingModule; }
   bool IsDuplicatingModule() const { return !mCurrentlyDuplicatingModules.empty(); }
   IClickable* FindTargetInDuplicate(const std::string& path) const;
   bool IsInDuplicate(IClickable* target) const;
   void SetIsLoadingState(bool loading) { mIsLoadingState = loading; }

   static std::string GetUserPrefsPath();
   static std::string GetWorkspaceDataPath();
   static void CrashHandler(void*);
   static void DumpStats(bool isCrash, void* crashContext);

   void SaveLayout(std::string jsonFile = "", bool makeDefaultLayout = true);
   void SaveLayout(const SaveTarget& target, bool makeDefaultLayout = true);
   ofxJSONElement GetLayout();
   void SaveLayoutAsPopup();
   void SaveOutput();
   void LoadState(std::string file);
   void LoadState(const SaveTarget& target);
   static void LoadStateHeader(FileStreamIn& in, unsigned char*& screenshotData, int& screenshotSize, std::string& jsonLayoutString);
   void SetStartupSaveStateFile(std::string bskPath);
   void OpenSaveStateFile(std::string bskPath); //loads now if we're running, or at startup if we're not yet
   void SaveCurrentState();
   void SaveStateToFile(std::string file) { SaveState(file, false); } //queued: written once the next frame is drawn
   void SaveStatePopup();
   void LoadStatePopup();
   void ToggleQuickSpawn();
   QuickSpawnMenu* GetQuickSpawn() { return mQuickSpawn; }
   Minimap* GetMinimap() { return mMinimap.get(); } //null if it's turned off
   std::string GetLastSavePath() { return mCurrentSaveStatePath; }
   RollingBuffer* GetGlobalRecordBuffer() const { return mGlobalRecordBuffer; }
   void ResetLayout();

   UserPrefsEditor* GetUserPrefsEditor() { return mUserPrefsEditor; }
   juce::Component* GetFileChooserParent() const;

   const juce::String& GetTextFromClipboard();
   void CopyTextToClipboard(const juce::String& text);

   void SetFatalError(std::string error);
   bool HasFatalError() const { return mFatalError != ""; }

   static bool sShouldAutosave;
   static float sBackgroundLissajousR;
   static float sBackgroundLissajousG;
   static float sBackgroundLissajousB;
   static float sBackgroundR;
   static float sBackgroundG;
   static float sBackgroundB;
   static float sCableAlpha;

   static int sLoadingFileSaveStateRev;
   static int sLastLoadedFileSaveStateRev;
   static constexpr int kSaveStateRev = 427;

private:
   void RunAudioBenchmark();
   void SaveState(std::string file, bool autosave);
   void SaveState(const SaveTarget& target, bool autosave);
   void CompleteQueuedSaveState();
   void ReconnectMidiDevices();
   void DrawConsole();
   void CheckClick(IDrawableModule* clickedModule, float x, float y, bool rightButton);
   bool JoystickTouchPressed(int touchId, float screenX, float screenY);
   bool IsCableCoveredBy(PatchCable* cable, IDrawableModule* module);
   ofVec2f ScreenToModuleLocal(IDrawableModule* module, float screenX, float screenY);
   void UpdateUserPrefsLayout();
   void LoadStatePopupImp();
   std::vector<IDrawableModule*> DuplicateModules(const std::vector<IDrawableModule*>& modules);
   void DeleteAllModules();
   void TriggerClapboard();
   void DoAutosave();
   void FindCircularDependencies();
   bool FindCircularDependencySearch(std::list<IAudioSource*> chain, IAudioSource* searchFrom);
   void ClearCircularDependencyMarkers();
   bool IsCurrentSaveStateATemplate() const;
   void AddRecentFile(const SaveTarget& target, bool saved);

   void ReadClipboardTextFromSystem();

   struct QueuedSaveStateInfo
   {
      bool mQueued{ false };
      SaveTarget mTarget{};
      bool mAutosave{ false };
      bool mWaitingForScreenshot{ true };
   };
   QueuedSaveStateInfo mQueuedSaveStateInfo{};

   int mIOBufferSize{ 0 };

   std::vector<IAudioSource*> mSources;
   std::vector<IDrawableModule*> mLissajousDrawers;
   std::vector<IDrawableModule*> mDeletedModules;
   bool mHasCircularDependency{ false };

   std::vector<IDrawableModule*> mModalFocusItemStack;

   IDrawableModule* mMoveModule{ nullptr };
   int mMoveModuleOffsetX{ 0 };
   int mMoveModuleOffsetY{ 0 };
   bool mMoveModuleCanStickToCursor{ false }; //if the most current mMoveModule can stick to the cursor if you release the mouse button before moving it

   ofVec2f mLastMoveMouseScreenPos;
   ofVec2f mLastMouseDragPos;
   bool mIsMousePanning{ false };
   std::atomic<int> mResamplingDeviceSampleRate{ 0 };
   std::atomic<bool> mShowTouchTooltips{ false }; //there's no hover on a touchscreen, so on iOS tooltips only show while inspecting with a finger
   TouchInteractionMode mTouchInteractionMode{ TouchInteractionMode::Click }; //pan/zoom: touches on the canvas pan and pinch-zoom instead of clicking. repatch: cable sources get bigger to be easier to grab. interface: tapping a module opens a panel of its controls
   IDrawableModule* mInterfaceTapModule{ nullptr }; //module that was pressed in interface mode, its panel opens if this turns out to be a tap rather than a drag
   ofVec2f mInterfaceTapPos;
   std::array<bool, 5> mIsMouseButtonHeld{ false };
   struct SpaceMouseInfo
   {
      float mTwist{ 0 };
      float mZoom{ 0 };
      ofVec2f mPan{ 0, 0 };
      bool mUsingTwist{ false };
      bool mUsingZoom{ false };
      bool mUsingPan{ false };
   };
   SpaceMouseInfo mSpaceMouseInfo;

   char mConsoleText[MAX_TEXTENTRY_LENGTH]{ 0 };
   TextEntry* mConsoleEntry{ nullptr };
   ConsoleListener* mConsoleListener{ nullptr };

   std::vector<MidiDevice*> mMidiDevices;

   LocationZoomer mZoomer;
   QuickSpawnMenu* mQuickSpawn{ nullptr };
   TouchInterfacePanel* mTouchInterfacePanel{ nullptr };
   NavigationJoystick* mNavigationJoystick{ nullptr };
   std::vector<ITouchListener*> mTouchListeners;
   std::map<int, ITouchListener*> mClaimedTouches; //touch id -> the listener it belongs to, null if that listener is gone
   std::unique_ptr<Minimap> mMinimap{ nullptr };
   UserPrefsEditor* mUserPrefsEditor{ nullptr };
   WelcomeScreen* mWelcomeScreen{ nullptr };

   RollingBuffer* mGlobalRecordBuffer{ nullptr };
   int mRecordingLength{ 0 };

   struct LogEventItem
   {
      LogEventItem() {}
      LogEventItem(double _time, std::string _text, LogEventType _type)
      : time(_time)
      , text(_text)
      , type(_type)
      {}
      double time{ 0 };
      std::string text;
      LogEventType type{ LogEventType::kLogEventType_Verbose };
   };
   std::list<LogEventItem> mEvents;
   std::list<std::string> mErrors;
   LockFreeQueue<LogEventItem> mMultithreadEventQueue;

   NamedMutex mAudioThreadMutex;
   static std::thread::id sMainThreadId;
   static std::thread::id sAudioThreadId;
   static std::thread::id sRenderThreadId;
   NoteOutputQueue* mNoteOutputQueue{ nullptr };

   bool mAudioPaused{ false };
   bool mIsLoadingState{ false };
   bool mArrangeDependenciesWhenLoadCompletes{ false };

   ModuleFactory mModuleFactory;
   EffectFactory mEffectFactory;

   int mClickStartX{ std::numeric_limits<int>::max() }; //to detect click and release in place
   int mClickStartY{ std::numeric_limits<int>::max() };
   bool mMouseMovedSignificantlySincePressed{ true };
   bool mLastClickWasEmptySpace{ false };
   bool mIsShiftPressed{ false };
   double mLastShiftPressTime{ -9999 };
   ofVec2f mLastShiftPressMousePos{};

   std::string mLoadedLayoutPath;
   bool mWantReloadInitialLayout{ false };
   std::string mCurrentSaveStatePath;
   SaveTarget mCurrentSaveTarget; //how we last saved, which may be the only way to write to mCurrentSaveStatePath again
   std::string mStartupSaveStateFile;
   std::string mPendingSaveStateFile; //opened while running, loaded on the next poll

   Sample* mHeldSample{ nullptr };

   IDrawableModule* mLastClickedModule{ nullptr };
   bool mInitialized{ false };

   ofRectangle mDrawRect;

   std::vector<IDrawableModule*> mGroupSelectedModules;
   ModuleContainer* mGroupSelectContext{ nullptr };
   bool mHasDuplicatedDuringDrag{ false };
   bool mHasAutopatchedToTargetDuringDrag{ false };

   IDrawableModule* mResizeModule{ nullptr };

   bool mShowLoadStatePopup{ false };

   std::vector<PatchCable*> mPatchCables;

   ofMutex mKeyInputMutex;
   std::vector<std::pair<int, bool>> mQueuedKeyInput;

   ofVec2f mMousePos;
   struct TooltipRequest
   {
      std::string mText;
      ModuleContainer* mContainer{ nullptr };
      ofVec2f mBoxPos{ FLT_MAX, FLT_MAX }; //FLT_MAX means near the mouse
   };
   TooltipRequest mNextDrawTooltip;
   bool mHideTooltipsUntilMouseMove{ false };

   juce::AudioDeviceManager* mGlobalAudioDeviceManager{ nullptr };
   juce::AudioFormatManager* mGlobalAudioFormatManager{ nullptr };
   juce::Component* mMainComponent{ nullptr };
   juce::OpenGLContext* mOpenGLContext{ nullptr };

   std::recursive_mutex mRenderLock;
   float mFrameRate{ 0 };
   long mFrameCount{ 0 };

   ModuleContainer mModuleContainer;
   ModuleContainer mUILayerModuleContainer;

   ADSRDisplay* mScheduledEnvelopeEditorSpawnDisplay{ nullptr };

   bool mIsLoadingModule{ false };
   std::vector<std::pair<std::string, IDrawableModule*>> mCurrentlyDuplicatingModules; //while duplicating: path of each original, and its copy

   std::list<IPollable*> mExtraPollers;

   std::string mFatalError;

   double mLastClapboardTime{ -9999 };

   double mPixelRatio{ 1 };

   std::vector<float*> mInputBuffers;
   std::vector<float*> mOutputBuffers;

   std::unique_ptr<juce::AudioPluginFormatManager> mAudioPluginFormatManager;
   std::unique_ptr<juce::KnownPluginList> mKnownPluginList;

   NVGLUframebuffer* mScreenshotFrameBuffer{ nullptr };
   int mScreenshotFrameBufferContextGeneration{ -1 }; //see gNanoVGContextGeneration
   unsigned char* mScreenshotPixels{ nullptr };

   ofxJSONElement mWorkspaceData;
};

extern ModularSynth* TheSynth;
