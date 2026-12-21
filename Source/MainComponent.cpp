#include "juce_audio_devices/juce_audio_devices.h"
#include "juce_audio_formats/juce_audio_formats.h"
#include "juce_opengl/juce_opengl.h"
using namespace juce::gl;
using namespace juce;

#include "VersionInfo.h"

#include "nanovg/nanovg.h"
#define NANOVG_GLES2_IMPLEMENTATION
#include "nanovg/nanovg_gl.h"
#include "ModularSynth.h"
#include "SynthGlobals.h"
#include "Push2Control.h" //TODO(Ryan) remove
#include "SpaceMouseControl.h"
#include "UserPrefs.h"
#include "FixedBlockAudioAdapter.h"
#if BESPOKE_IOS
#include "IOSAudioSession.h"
#include "IOSDiagnostics.h"
#include "IOSPointerInput.h"
#include "IOSSystemGestures.h"
#endif
#if BESPOKE_ANDROID
#include "AndroidSupport.h"
#include <EGL/egl.h>
#endif

#if BESPOKE_LINUX
#include "JackAudioDeviceType.h"

class BespokeAudioDeviceManager : public AudioDeviceManager
{
public:
   void createAudioDeviceTypes(OwnedArray<AudioIODeviceType>& types) override
   {
      AudioDeviceManager::createAudioDeviceTypes(types);
      for (int i = 0; i < types.size(); ++i)
      {
         if (types[i]->getTypeName() == "JACK")
         {
            std::unique_ptr<AudioIODeviceType> type(types.removeAndReturn(i));
            const int numInputs = UserPrefs.audio_input_device.Get() == "none" ? 0 : UserPrefs.max_input_channels.Get();
            const int numOutputs = UserPrefs.audio_output_device.Get() == "none" ? 0 : UserPrefs.max_output_channels.Get();
            types.insert(i, new JackAudioDeviceType(std::move(type), numInputs, numOutputs, UserPrefs.jack_autoconnect.Get()));
         }
      }
   }
};
#endif

#ifdef JUCE_WINDOWS
#include <windows.h>
#endif

//==============================================================================
/*
 This component lives inside our window, and this is where you should put all
 your controls and content.
 */
class MainContentComponent : public OpenGLAppComponent,
                             public AudioIODeviceCallback,
                             public FileDragAndDropTarget,
#if BESPOKE_MOBILE
                             public TextInputTarget, //lets bespoke's text fields bring up the on-screen keyboard
#endif
                             private Timer
{
public:
   static constexpr const char* kAutoDevice = "auto";
   static constexpr const char* kNoneDevice = "none";

   //==============================================================================
   MainContentComponent()
   : mSpaceMouseReader(mSynth)
   , mLastFpsUpdateTime(0)
   , mFrameCountAccum(0)
   , mPixelRatio(1)
   {
      ofLog() << "bespoke synth " << GetBuildInfoString();

      // sigh ofLog isn't a stream so std::hex doesn't work so
      char jv[256];
      snprintf(jv, 255, "%x", JUCE_VERSION);
      ofLog() << "   juce version    : " << jv;
      ofLog() << "   python version  : " << Bespoke::PYTHON_VERSION;
#if BESPOKE_LINUX
      ofLog() << "   install prefix  : '" << Bespoke::CMAKE_INSTALL_PREFIX << "'";
#endif
      ofLog() << "   git hash        : " << Bespoke::GIT_HASH;
      ofLog() << "   git branch      : " << Bespoke::GIT_BRANCH;
      ofLog() << "   build time      : " << Bespoke::BUILD_DATE << " at " << Bespoke::BUILD_TIME;
      ofLog() << "   command line    : " << JUCEApplication::getCommandLineParameters();

      openGLContext.setOpenGLVersionRequired(juce::OpenGLContext::openGL3_2);
      openGLContext.setContinuousRepainting(false);
#if BESPOKE_LINUX //turning this on improves linux framerate, but seems to expose thread safety issues on windows/mac. see git PRs #349 and #396
      openGLContext.setComponentPaintingEnabled(false);
#endif

#if !BESPOKE_WINDOWS && !BESPOKE_ANDROID && !BESPOKE_IOS //windows crash handler is set up in ModularSynth() constructor. on android and ios, the system's crash
      //reporter writes a full backtrace (logcat / .ips report), which this would prevent: it kills the process with SIGKILL, which iOS doesn't report
      SystemStats::setApplicationCrashHandler(ModularSynth::CrashHandler);
#endif

      UserPrefs.Init();

      int screenWidth, screenHeight;
      {
         const MessageManagerLock lock;
         if (const auto* dpy = Desktop::getInstance().getDisplays().getPrimaryDisplay())
         {
            mPixelRatio = dpy->scale;
            TheSynth->SetPixelRatio(mPixelRatio);
         }
         auto bounds = Desktop::getInstance().getDisplays().getTotalBounds(true);
         screenWidth = bounds.getWidth();
         screenHeight = bounds.getHeight();
         ofLog() << "pixel ratio: " << mPixelRatio << " screen width: " << screenWidth << " screen height: " << screenHeight;
      }

      int width = UserPrefs.width.Get();
      int height = UserPrefs.height.Get();
      mDesiredInitialPosition.setXY(INT_MAX, INT_MAX);

      if (UserPrefs.set_manual_window_position.Get())
      {
         mDesiredInitialPosition.setXY(UserPrefs.position_x.Get(), UserPrefs.position_y.Get());
      }
      else
      {
         if (width + getTopLevelComponent()->getPosition().x > screenWidth)
            width = screenWidth - getTopLevelComponent()->getPosition().x;
         if (height + getTopLevelComponent()->getPosition().y + 20 > screenHeight)
            height = screenHeight - getTopLevelComponent()->getPosition().y - 20;
      }

      setSize(width, height);
      setWantsKeyboardFocus(true);
      Desktop::setScreenSaverEnabled(false);
      mGlobalManagers.mDeviceManager.getAvailableDeviceTypes(); //scans for device types ("Windows Audio", "DirectSound", etc)

#if BESPOKE_ANDROID
      AndroidSupport::StartAudioService(); //keeps the audio going while bespoke isn't in front
#endif
   }

   ~MainContentComponent()
   {
      shutdownOpenGL();
      shutdownAudio();
#if BESPOKE_ANDROID
      AndroidSupport::StopAudioService();
#endif
   }

   void timerCallback() override
   {
      static int sRenderFrame = 0;
      if (sRenderFrame == 0 && mDesiredInitialPosition.x != INT_MAX)
         getTopLevelComponent()->setTopLeftPosition(mDesiredInitialPosition);

      static bool sHasGrabbedFocus = false;
      if (!sHasGrabbedFocus && !hasKeyboardFocus(true) && isVisible())
      {
         grabKeyboardFocus();
         sHasGrabbedFocus = true;
      }

      double pollStart = sBenchRenderFrames != nullptr ? Time::getMillisecondCounterHiRes() : 0;
      mSynth.Poll();
      if (sBenchRenderFrames != nullptr)
         mBenchPollMs += Time::getMillisecondCounterHiRes() - pollStart;

#if BESPOKE_IOS
      if (auto* peer = getPeer())
      {
         IOSPointerInput::Install(peer->getNativeHandle(), [this](float x, float y, float scaleFactor)
                                  {
                                     if (auto* currentPeer = getPeer())
                                        currentPeer->handleMagnifyGesture(MouseInputSource::InputSourceType::touch, { x, y }, Time::currentTimeMillis(), scaleFactor);
                                  });
         IOSSystemGestures::Install(peer->getNativeHandle());
      }
#endif

#if BESPOKE_MOBILE
      mSynth.SetShowTouchTooltips(mSynth.IsTouchNavigationMode() && !mClickTouchIsPointer && Desktop::getInstance().getNumDraggingMouseSources() == 1);

      //show/hide the on-screen keyboard when a bespoke text field gains/loses focus
      if (isTextInputActive() != mWasTextInputActive)
      {
         mWasTextInputActive = isTextInputActive();
         if (mWasTextInputActive && !hasKeyboardFocus(false))
            grabKeyboardFocus();
         if (auto* peer = getPeer())
            peer->refreshTextInputTarget();
      }
#endif

#if DEBUG
      if (sRenderFrame % 2 == 0)
#else
      if (true)
#endif
      {
         openGLContext.triggerRepaint();
      }
      ++sRenderFrame;

      if (sRenderFrame % 30 == 0)
      {
         if (const auto* dpy = Desktop::getInstance().getDisplays().getDisplayForRect(getScreenBounds()))
         {
            mPixelRatio = dpy->scale; //adjust pixel ratio based on which screen has the majority of the window
            TheSynth->SetPixelRatio(mPixelRatio);
         }
      }

      mScreenPosition = getScreenPosition();

      mSpaceMouseReader.Poll();

#if BESPOKE_IOS
      /*{
         //periodic audio diagnostics, since there's no debugger console on device
         static int sDiagnosticFrame = 0;
         if (++sDiagnosticFrame % 300 == 0)
            ofLog() << IOSDiagnostics::GetAudioSessionState() << "   audio callbacks: " << mAudioCallbackCount.load() << "   last size: " << mLastCallbackSize.load() << "   block adapter: " << mUseBlockAdapter.load() << "   resampling: " << mBlockAdapter.IsResampling() << "   device rate: " << (mGlobalManagers.mDeviceManager.getCurrentAudioDevice() ? mGlobalManagers.mDeviceManager.getCurrentAudioDevice()->getCurrentSampleRate() : 0) << "   bespoke rate: " << gSampleRate / UserPrefs.oversampling.Get() << "   paused: " << TheSynth->IsAudioPaused() << "   device: " << (mGlobalManagers.mDeviceManager.getCurrentAudioDevice() ? mGlobalManagers.mDeviceManager.getCurrentAudioDevice()->getName().toStdString() : "null") << "   playing: " << (mGlobalManagers.mDeviceManager.getCurrentAudioDevice() ? mGlobalManagers.mDeviceManager.getCurrentAudioDevice()->isPlaying() : false);
      }*/

      {
         //JUCE re-requests its (size + 1) duration after route changes, interruptions, etc, so re-assert ours when callbacks drift.
         //throttled, so we don't fight iOS when it deliberately uses large buffers (e.g. while the screen is locked)
         int blockSize = gBufferSize / UserPrefs.oversampling.Get();
         int lastCallbackSize = mLastCallbackSize.load();
         double now = juce::Time::getMillisecondCounterHiRes();
         if (lastCallbackSize != 0 && lastCallbackSize != blockSize && now - mLastBufferSizeRequestTime > 1000)
         {
            mLastBufferSizeRequestTime = now;
            //use the hardware's current rate, which can differ from ours after a route change (e.g. a 44.1k usb device)
            auto* device = mGlobalManagers.mDeviceManager.getCurrentAudioDevice();
            double deviceRate = device != nullptr ? device->getCurrentSampleRate() : 0;
            IOSAudioSession::RequestExactBufferSize(deviceRate > 0 ? deviceRate : gSampleRate / UserPrefs.oversampling.Get(), blockSize);
         }
      }
#endif

      if (mAudioDeviceConnectionState == AudioDeviceConnectionState::CheckForDisconnection)
      {
         if (!HasDesiredAudioDevice())
            mAudioDeviceConnectionState = AudioDeviceConnectionState::Disconnected;
      }

      if (mAudioDeviceConnectionState == AudioDeviceConnectionState::Disconnected)
      {
         if (HasDesiredAudioDevice())
         {
            String audioError = InitializeAudioDevice();
            if (audioError.isEmpty())
               mAudioDeviceConnectionState = AudioDeviceConnectionState::Connected;
         }
      }
   }

   //==============================================================================
   void audioDeviceAboutToStart(AudioIODevice* device) override
   {
      // This function will be called when the audio device is started, or when
      // its settings (i.e. sample rate, block size, etc) are changed.

      // You can use this function to initialise any resources you might need,
      // but be careful - it will be called on the audio thread, not the GUI thread.

      ofLog() << "audioDeviceAboutToStart()" << (device ? "   rate: " + juce::String(device->getCurrentSampleRate()) + "   buffer: " + juce::String(device->getCurrentBufferSizeSamples()) : juce::String());
#if BESPOKE_ANDROID
      mDeviceSampleRate = device ? device->getCurrentSampleRate() : 0;
#endif

      //the device's sample rate can change mid-session (e.g. on iOS, when plugging into a 44.1k-only usb interface).
      //bespoke's rate is fixed once modules exist, so resample to the device's rate when they differ.
      //(JUCE holds its callback lock while calling this, so it can't overlap with the audio callback)
      if (device != nullptr && mBlockAdapter.IsPrepared())
         UpdateBlockAdapterSampleRate(device->getCurrentSampleRate());
   }

   void UpdateBlockAdapterSampleRate(double deviceSampleRate)
   {
      mBlockAdapter.SetSampleRates(gSampleRate / UserPrefs.oversampling.Get(), deviceSampleRate);
      mBlockAdapter.Reset();
      mMatchingCallbackCount = 0;
      if (mBlockAdapter.IsResampling())
         mUseBlockAdapter = true;
      mSynth.SetResamplingDeviceSampleRate(mBlockAdapter.IsResampling() ? juce::roundToInt(deviceSampleRate) : 0);
   }

   void audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
                                         int numInputChannels,
                                         float* const* outputChannelData,
                                         int numOutputChannels,
                                         int numSamples,
                                         const AudioIODeviceCallbackContext& context) override
   {
      ignoreUnused(context);
#if BESPOKE_IOS
      ++mAudioCallbackCount;
      mLastCallbackSize = numSamples;
#endif
#if BESPOKE_ANDROID
      mAudioPerformanceHint.BeginCallback(numSamples, mDeviceSampleRate);
      struct EndHint
      {
         AndroidSupport::AudioThreadPerformanceHint& hint;
         ~EndHint() { hint.EndCallback(); }
      } endHint{ mAudioPerformanceHint }; //at every return below
#endif

      //when the device delivers a block size other than what we asked for, or runs at a different sample rate,
      //regroup (and resample) into fixed blocks. once it's delivered the right size at the right rate for a while,
      //go back to processing directly, to drop the adapter's latency
      const int blockSize = gBufferSize / UserPrefs.oversampling.Get();
      if (numSamples != blockSize || mBlockAdapter.IsResampling())
      {
         mMatchingCallbackCount = 0;
         if (!mUseBlockAdapter && mBlockAdapter.IsPrepared())
            mUseBlockAdapter = true;
      }
      else if (mUseBlockAdapter && ++mMatchingCallbackCount > kCallbacksBeforeAdapterBypass)
      {
         mUseBlockAdapter = false;
         mBlockAdapter.Reset(); //drops any audio still buffered in the adapter: a single short discontinuity at the switch
      }

      if (mUseBlockAdapter)
      {
         mBlockAdapter.Process(inputChannelData, numInputChannels, outputChannelData, numOutputChannels, numSamples,
                               [this, numInputChannels, numOutputChannels](const float* const* input, float* const* output, int blockSize)
                               {
                                  mSynth.AudioIn(input, blockSize, numInputChannels);
                                  mSynth.AudioOut(output, blockSize, numOutputChannels);
                               });
         return;
      }

      mSynth.AudioIn(inputChannelData, numSamples, numInputChannels);
      mSynth.AudioOut(outputChannelData, numSamples, numOutputChannels);
   }

   void audioDeviceError(const String& errorMessage) override
   {
      ofLog() << "audioDeviceError(): " << errorMessage.toStdString();
      mSynth.LogEvent("audio device error: " + errorMessage.toStdString(), kLogEventType_Error);
   }

   void audioDeviceStopped() override
   {
      ofLog() << "audioDeviceStopped()";
      mAudioDeviceConnectionState = AudioDeviceConnectionState::CheckForDisconnection;
   }

   void shutdownAudio()
   {
      mGlobalManagers.mDeviceManager.removeAudioCallback(this);
      mGlobalManagers.mDeviceManager.closeAudioDevice();
   }

   void initialise() override
   {
#ifdef JUCE_WINDOWS
      // glewInit();
#endif

      for (int i = 0; i < (int)NanoVGRenderContext::Num; ++i)
      {
         //the context uses juce's default pixel format, which has no stencil buffer
         gNanoVGRenderContexts[i] = nvgCreateGLES2(NVG_ANTIALIAS | NVG_STENCIL_STROKES | NVG_DEFAULT_FRAMEBUFFER_NO_STENCIL);
         if (gNanoVGRenderContexts[i] == nullptr)
            printf("Could not init nanovg.\n");
      }
      gNanoVG = gNanoVGRenderContexts[(int)NanoVGRenderContext::Main];
      ++gNanoVGContextGeneration;
#if BESPOKE_ANDROID
      //android GPUs vary a lot, so note which one this is for bug reports
      auto glString = [](GLenum name)
      {
         auto* str = (const char*)glGetString(name);
         return std::string(str != nullptr ? str : "?");
      };
      ofLog() << "GL: " << glString(GL_VENDOR) << " / " << glString(GL_RENDERER) << " / " << glString(GL_VERSION);
#endif

      mSynth.LoadResources();
      Push2Control::CreateStaticFramebuffer();

      //the GL context can be destroyed and recreated while the app runs (android does this every time the app goes to
      //the background and comes back). when that happens, only the GL resources above need to be recreated
      if (mHasInitialized)
         return;
      mHasInitialized = true;

      /*for (auto deviceType : mGlobalManagers.mDeviceManager.getAvailableDeviceTypes())
      {
         ofLog() << "inputs:";
         for (auto input : deviceType->getDeviceNames(true))
            ofLog() << input.toStdString();
         ofLog() << "outputs:";
         for (auto output : deviceType->getDeviceNames(false))
            ofLog() << output.toStdString();
      }*/

      if (UserPrefs.devicetype.Get() != kAutoDevice)
         mGlobalManagers.mDeviceManager.setCurrentAudioDeviceType(UserPrefs.devicetype.Get(), true);

      SetGlobalSampleRateAndBufferSize(UserPrefs.samplerate.Get(), UserPrefs.buffersize.Get());

      mSynth.Setup(&mGlobalManagers.mDeviceManager, &mGlobalManagers.mAudioFormatManager, this, &openGLContext);

#ifdef JUCE_WINDOWS
      CoInitializeEx(0, COINIT_MULTITHREADED);
#endif

      std::string inputDevice = GetInputDeviceName();
      std::string outputDevice = GetOutputDeviceName();
      String audioError = InitializeAudioDevice();

      if (audioError.isEmpty())
      {
         auto loadedSetup = mGlobalManagers.mDeviceManager.getAudioDeviceSetup();
#if BESPOKE_MOBILE
         if (loadedSetup.sampleRate != gSampleRate / UserPrefs.oversampling.Get())
         {
            //iOS hardware may not support the requested rate (and what it supports varies by output route), so use the closest available rate
            double requestedRate = gSampleRate / UserPrefs.oversampling.Get();
            if (auto* device = mGlobalManagers.mDeviceManager.getCurrentAudioDevice())
            {
               double closestRate = loadedSetup.sampleRate;
               for (double rate : device->getAvailableSampleRates())
               {
                  if (std::abs(rate - requestedRate) < std::abs(closestRate - requestedRate))
                     closestRate = rate;
               }

               if (closestRate != loadedSetup.sampleRate)
               {
                  auto setup = loadedSetup;
                  setup.sampleRate = closestRate;
                  mGlobalManagers.mDeviceManager.setAudioDeviceSetup(setup, true);
                  loadedSetup = mGlobalManagers.mDeviceManager.getAudioDeviceSetup();
               }
            }

            ofLog() << "couldn't use sample rate " << requestedRate << ", using " << loadedSetup.sampleRate << " instead";
            SetGlobalSampleRateAndBufferSize(roundToInt(loadedSetup.sampleRate), gBufferSize / UserPrefs.oversampling.Get());
         }
#endif
         if (outputDevice != kAutoDevice && outputDevice != kNoneDevice &&
             loadedSetup.outputDeviceName.toStdString() != outputDevice)
         {
            mSynth.SetFatalError("error setting output device to '" + outputDevice + "', fix this in userprefs.json (use \"auto\" for default device)" +
                                 "\n\n\nvalid devices:\n" + GetAudioDevices());
         }
         else if (inputDevice != kAutoDevice && inputDevice != kNoneDevice && HasMicrophonePermission() &&
                  loadedSetup.inputDeviceName.toStdString() != inputDevice)
         {
            mSynth.SetFatalError("error setting input device to '" + inputDevice + "', fix this in userprefs.json (use \"auto\" for default device, or \"none\" for no device)" +
                                 "\n\n\nvalid devices:\n" + GetAudioDevices());
         }
#if !BESPOKE_MOBILE //iOS treats buffer size as a hint, and mBlockAdapter handles any mismatch
         else if (loadedSetup.bufferSize != gBufferSize / UserPrefs.oversampling.Get())
         {
            mSynth.SetFatalError("error setting buffer size to " + ofToString(gBufferSize / UserPrefs.oversampling.Get()) + " on device '" + loadedSetup.outputDeviceName.toStdString() + "', fix this in userprefs.json" +
                                 "\n\n(a valid buffer size might be: " + ofToString(loadedSetup.bufferSize) + ")");
         }
#endif
         else if (loadedSetup.sampleRate != gSampleRate / UserPrefs.oversampling.Get())
         {
            mSynth.SetFatalError("error setting sample rate to " + ofToString(gSampleRate / UserPrefs.oversampling.Get()) + " on device '" + loadedSetup.outputDeviceName.toStdString() + "', fix this in userprefs.json" +
                                 "\n\n(a valid sample rate might be: " + ofToString(loadedSetup.sampleRate) + ")");
         }
         else
         {
            ofLog() << "output: " << loadedSetup.outputDeviceName << "   input: " << loadedSetup.inputDeviceName;
#if BESPOKE_IOS
            if (auto* display = Desktop::getInstance().getDisplays().getPrimaryDisplay())
               ofLog() << "safe area insets: left " << display->safeAreaInsets.getLeft() << "  right " << display->safeAreaInsets.getRight() << "  top " << display->safeAreaInsets.getTop() << "  bottom " << display->safeAreaInsets.getBottom();
#endif

            PrepareForAudioSetup(loadedSetup);
#if BESPOKE_IOS
            IOSAudioSession::RequestExactBufferSize(loadedSetup.sampleRate, gBufferSize / UserPrefs.oversampling.Get());
#endif
         }
      }
      else
      {
         if (audioError.startsWith("No such device"))
            audioError += "\n\nfix this in userprefs.json (you can use \"auto\" for the default device)";
         else
            audioError += juce::String("\n\nattempted to set output to: " + outputDevice + " and input to: " + inputDevice + "\n\ninitialization errors could potentially be fixed by changing buffer size, sample rate, or input/output devices in userprefs.json\nto use no input device, specify \"none\" for \"audio_input_device\"");
         mSynth.SetFatalError("error initializing audio device: " + audioError.toStdString() +
                              "\n\n\nvalid devices:\n" + GetAudioDevices());
      }

      mSynth.ResetLayout();

      if (!mSynth.HasFatalError())
      {
         mGlobalManagers.mDeviceManager.addAudioCallback(this);

         mAudioDeviceConnectionState = AudioDeviceConnectionState::Connected;
      }

      for (int i = 0; i < JUCEApplication::getCommandLineParameterArray().size(); ++i)
      {
         juce::String argument = JUCEApplication::getCommandLineParameterArray()[i];
         if (argument.endsWith(".bsk") || argument.endsWith(".bskt"))
         {
            mSynth.SetStartupSaveStateFile(argument.toStdString());
            TitleBar::sShowInitialHelpOverlay = false; //don't show initial help popup, a user who uses the command line arguments likely doesn't need it
            break;
         }
      }

      UserPrefs.LastTargetFramerate = UserPrefs.target_framerate.Get();
      startTimerHz(UserPrefs.target_framerate.Get());
   }

   std::string GetInputDeviceName() const
   {
      std::string inputDevice = UserPrefs.audio_input_device.Get();
#if BESPOKE_LINUX
      if (inputDevice == "BespokeSynth")
         inputDevice = kAutoDevice;
#endif
#if BESPOKE_MOBILE
      //iOS also has a single combined device, but keep "none" so we don't open (and prompt for) the microphone
      if (inputDevice != kNoneDevice && !mGlobalManagers.mDeviceManager.getCurrentDeviceTypeObject()->hasSeparateInputsAndOutputs())
#else
      if (!mGlobalManagers.mDeviceManager.getCurrentDeviceTypeObject()->hasSeparateInputsAndOutputs())
#endif
         inputDevice = GetOutputDeviceName(); //asio must have identical input and output
      return inputDevice;
   }

   std::string GetOutputDeviceName() const
   {
#if BESPOKE_LINUX
      if (UserPrefs.audio_output_device.Get() == "BespokeSynth")
         return kAutoDevice;
#endif
      return UserPrefs.audio_output_device.Get();
   }

#if BESPOKE_ANDROID
   //android devices only accept buffer sizes that are multiples of their burst size, and JUCE falls back to a 40ms buffer
   //for anything else. the burst size JUCE measures depends on whether the device is already open (exclusive vs shared
   //streams), so this has to run while it's closed, which is also the state JUCE checks the size in when opening it.
   //returns the smallest supported size that fits one block: callbacks arrive a burst at a time either way, and
   //mBlockAdapter regroups them into blocks
   int ChooseAndroidDeviceBufferSize(int blockSize)
   {
      if (mGlobalManagers.mDeviceManager.getCurrentAudioDevice() != nullptr)
         return mAndroidDeviceBufferSize;

      auto& types = mGlobalManagers.mDeviceManager.getAvailableDeviceTypes();
      if (types.isEmpty())
         return 0;
      AudioIODeviceType* type = types[0];
      for (auto* candidate : types)
      {
         if (candidate->getTypeName() == mGlobalManagers.mDeviceManager.getCurrentAudioDeviceType())
            type = candidate;
      }
      type->scanForDevices();
      auto outputNames = type->getDeviceNames(false);
      String outputName = outputNames[jmax(0, type->getDefaultDeviceIndex(false))];
      std::unique_ptr<AudioIODevice> device(type->createDevice(outputName, {}));
      if (device == nullptr)
      {
         ofLog() << "android audio: couldn't create device '" << outputName << "' to check buffer sizes";
         return 0;
      }

      auto availableSizes = device->getAvailableBufferSizes();
      int bestSize = 0;
      for (int size : availableSizes)
      {
         if (size >= blockSize && (bestSize == 0 || size < bestSize))
            bestSize = size;
      }
      if (bestSize == 0 && !availableSizes.isEmpty())
         bestSize = availableSizes.getLast();

      return bestSize;
   }
#endif

   AudioDeviceManager::AudioDeviceSetup GetPreferredSetupOptions() const
   {
      std::string inputDevice = GetInputDeviceName();
      std::string outputDevice = GetOutputDeviceName();
      AudioDeviceManager::AudioDeviceSetup preferredSetupOptions;
      preferredSetupOptions.sampleRate = gSampleRate / UserPrefs.oversampling.Get();
      preferredSetupOptions.bufferSize = gBufferSize / UserPrefs.oversampling.Get();
#if BESPOKE_ANDROID
      if (mAndroidDeviceBufferSize > 0)
         preferredSetupOptions.bufferSize = mAndroidDeviceBufferSize;
#endif
      if (outputDevice != kAutoDevice && outputDevice != kNoneDevice)
         preferredSetupOptions.outputDeviceName = outputDevice;
      if (inputDevice != kAutoDevice && inputDevice != kNoneDevice)
         preferredSetupOptions.inputDeviceName = inputDevice;
      return preferredSetupOptions;
   }

   String InitializeAudioDevice()
   {
      std::string inputDevice = GetInputDeviceName();
      std::string outputDevice = GetOutputDeviceName();
#if BESPOKE_ANDROID
      mAndroidDeviceBufferSize = ChooseAndroidDeviceBufferSize(gBufferSize / UserPrefs.oversampling.Get());
#endif
      AudioDeviceManager::AudioDeviceSetup preferredSetupOptions = GetPreferredSetupOptions();

      int inputChannels = UserPrefs.max_input_channels.Get();
      int outputChannels = UserPrefs.max_output_channels.Get();

      if (inputDevice == kNoneDevice)
         inputChannels = 0;
      if (outputDevice == kNoneDevice)
         outputChannels = 0;

      //opening the input fails without the user's permission, so until there is permission, open just the output,
      //and ask for it. if the user allows it, the device is reopened with the input
      if (inputChannels > 0 && !HasMicrophonePermission())
      {
         inputChannels = 0;
         RequestMicrophonePermission();
      }

      String audioError = mGlobalManagers.mDeviceManager.initialise(inputChannels,
                                                                    outputChannels,
                                                                    nullptr,
                                                                    true,
                                                                    "",
                                                                    &preferredSetupOptions);

      return audioError;
   }

   //sets bespoke up for the channels and sample rate the audio device opened with. the device is already running
   void PrepareForAudioSetup(const AudioDeviceManager::AudioDeviceSetup& setup)
   {
      int numInputChannels = setup.inputChannels.countNumberOfSetBits();
      int numOutputChannels = setup.outputChannels.countNumberOfSetBits();

      //don't let the audio callback see half-prepared buffers or adapter
      const juce::ScopedLock lock(mGlobalManagers.mDeviceManager.getAudioCallbackLock());
      mSynth.InitIOBuffers(numInputChannels, numOutputChannels);
      mBlockAdapter.Prepare(numInputChannels, numOutputChannels, gBufferSize / UserPrefs.oversampling.Get(), 8192);
      UpdateBlockAdapterSampleRate(setup.sampleRate);
   }

   bool HasMicrophonePermission() const
   {
#if BESPOKE_ANDROID
      return RuntimePermissions::isGranted(RuntimePermissions::recordAudio);
#else
      return true; //ios asks by itself when the input is opened, and desktops don't need permission
#endif
   }

   void RequestMicrophonePermission()
   {
#if BESPOKE_ANDROID
      if (mHasRequestedMicrophonePermission)
         return; //only ask once per launch. after a denial, the user can allow it in android's app settings
      mHasRequestedMicrophonePermission = true;

      //the device can be opened from the GL thread, so ask from the message thread
      MessageManager::callAsync([safeThis = Component::SafePointer<MainContentComponent>(this)]
                                {
                                   RuntimePermissions::request(RuntimePermissions::recordAudio, [safeThis](bool granted)
                                                               {
                                                                  if (safeThis != nullptr)
                                                                     safeThis->OnMicrophonePermissionResult(granted);
                                                               });
                                });
#endif
   }

#if BESPOKE_ANDROID
   void OnMicrophonePermissionResult(bool granted)
   {
      if (!granted)
      {
         ofLog() << "microphone access wasn't allowed, so there's no audio input";
         return;
      }

      String audioError = InitializeAudioDevice();
      if (audioError.isNotEmpty())
      {
         ofLog() << "couldn't open the audio input: " << audioError;
         return;
      }

      auto setup = mGlobalManagers.mDeviceManager.getAudioDeviceSetup();
      PrepareForAudioSetup(setup);
      ofLog() << "output: " << setup.outputDeviceName << "   input: " << setup.inputDeviceName;
   }
#endif

   bool HasDesiredAudioDevice()
   {
      String inputName = GetInputDeviceName();
      String outputName = GetOutputDeviceName();
      bool foundInputDevice = false;
      bool foundOutputDevice = false;
      for (auto& deviceType : mGlobalManagers.mDeviceManager.getAvailableDeviceTypes())
      {
         for (auto& deviceName : deviceType->getDeviceNames(K(isInput)))
            if (deviceName.trim().equalsIgnoreCase(inputName.trim()))
               foundInputDevice = true;
         for (auto& deviceName : deviceType->getDeviceNames(!K(isInput)))
            if (deviceName.trim().equalsIgnoreCase(outputName.trim()))
               foundOutputDevice = true;
      }
      if (foundInputDevice && foundOutputDevice)
         return true;
      else
         return false;
   }

   void shutdown() override
   {
      //this also happens while the app runs, whenever the GL context is destroyed (on android, every time the app
      //goes to the background, including while a file picker is up). the message thread keeps polling meanwhile, so
      //clear the contexts out rather than leave them dangling, until initialise() recreates them
      for (int i = 0; i < (int)NanoVGRenderContext::Num; ++i)
      {
         if (gNanoVGRenderContexts[i] != nullptr)
            nvgDeleteGLES2(gNanoVGRenderContexts[i]);
         gNanoVGRenderContexts[i] = nullptr;
      }
      gNanoVG = nullptr;
   }

   void SetStartupSaveStateFile(const juce::String& bskPath)
   {
      mSynth.SetStartupSaveStateFile(bskPath.toStdString());
   }

   void render() override
   {
      if (mSynth.IsLoadingState())
         return;

      mSynth.LockRender(true);

      if (UserPrefs.LastTargetFramerate != UserPrefs.target_framerate.Get())
      {
         stopTimer();
         UserPrefs.LastTargetFramerate = UserPrefs.target_framerate.Get();
         startTimerHz(UserPrefs.target_framerate.Get());
      }

      juce::Point<int> mouse = GetPointerPosition();
      mSynth.MouseMoved(mouse.x, mouse.y);

      float width = getWidth();
      float height = getHeight();

      static float kMotionTrails = .4f;

      ofVec3f bgColor(ModularSynth::sBackgroundR, ModularSynth::sBackgroundG, ModularSynth::sBackgroundB);
      glViewport(0, 0, width * mPixelRatio, height * mPixelRatio);
      glClearColor(bgColor.x, bgColor.y, bgColor.z, 0);
      bool drawMotionTrails = UserPrefs.motion_trails.Get() > 0 && CanDrawMotionTrails();
      if (drawMotionTrails)
         glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT); //keep the last frame's colors, but nanovg needs a clear stencil buffer
      else
         glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

      double renderStart = sBenchRenderFrames != nullptr ? Time::getMillisecondCounterHiRes() : 0;

      nvgBeginFrame(gNanoVG, width, height, mPixelRatio);

      if (drawMotionTrails)
      {
         ofSetColor(bgColor.x * 255, bgColor.y * 255, bgColor.z * 255, (1 - (UserPrefs.motion_trails.Get() * kMotionTrails) * (ofGetFrameRate() / 60.0f)) * 255);
         ofFill();
         ofRect(0, 0, width, height);
      }

      static float sSpacing = -.3f;
      for (int i = 0; i < (int)NanoVGRenderContext::Num; ++i)
      {
         nvgLineCap(gNanoVGRenderContexts[i], NVG_ROUND);
         nvgLineJoin(gNanoVGRenderContexts[i], NVG_ROUND);
         nvgTextLetterSpacing(gNanoVGRenderContexts[i], sSpacing);
      }

      mSynth.Draw();

      nvgEndFrame(gNanoVG);

      mSynth.PostRender();

      if (sBenchRenderFrames != nullptr)
         UpdateRenderBenchmark(Time::getMillisecondCounterHiRes() - renderStart);

      mSynth.LockRender(false);

      ++mFrameCountAccum;
      int64 time = Time::currentTimeMillis();

      const int64 kCalcFpsIntervalMs = 1000;
      if (time - mLastFpsUpdateTime >= kCalcFpsIntervalMs)
      {
         mSynth.UpdateFrameRate(mFrameCountAccum / (kCalcFpsIntervalMs / 1000.0f));

         mFrameCountAccum = 0;
         mLastFpsUpdateTime = time;
      }
   }

   //==============================================================================
   void paint(Graphics& g) override
   {
   }

   void resized() override
   {
      // This is called when the MainContentComponent is resized.
      // If you add any child components, this is where you should
      // update their positions.
   }

private:
   //developer benchmarking: with BESPOKE_BENCH_RENDER=<frames> set, measures the cpu time of rendering (and of polling)
   //for that many frames once the startup patch has been running for a few seconds, prints it, and quits
   void UpdateRenderBenchmark(double renderMs)
   {
      const int kWarmupFrames = 300;
      int benchFrames = jmax(1, atoi(sBenchRenderFrames)); //not std::max, which windows.h's max macro breaks
      ++mBenchFrame;
      if (mBenchFrame <= kWarmupFrames)
      {
         mBenchPollMs = 0;
         mBenchStartTime = Time::getMillisecondCounterHiRes();
         return;
      }

      mBenchRenderTimes.push_back(renderMs);
      if ((int)mBenchRenderTimes.size() >= benchFrames)
      {
         double total = 0;
         for (double t : mBenchRenderTimes)
            total += t;
         std::sort(mBenchRenderTimes.begin(), mBenchRenderTimes.end());
         double wallSeconds = (Time::getMillisecondCounterHiRes() - mBenchStartTime) / 1000.0;
         fprintf(stderr, "BENCH_RENDER frames=%d mean_ms=%.4f median_ms=%.4f p95_ms=%.4f max_ms=%.4f poll_mean_ms=%.4f fps=%.1f\n",
                 (int)mBenchRenderTimes.size(), total / mBenchRenderTimes.size(), mBenchRenderTimes[mBenchRenderTimes.size() / 2],
                 mBenchRenderTimes[(size_t)(mBenchRenderTimes.size() * .95)], mBenchRenderTimes.back(),
                 mBenchPollMs / mBenchRenderTimes.size(), mBenchRenderTimes.size() / wallSeconds);
         fflush(stderr);

         //BESPOKE_BENCH_SCREENSHOT=<file.ppm> also saves the last frame, to check what was drawn
         if (const char* screenshotPath = getenv("BESPOKE_BENCH_SCREENSHOT"))
         {
            int pixelWidth = (int)(getWidth() * mPixelRatio);
            int pixelHeight = (int)(getHeight() * mPixelRatio);
            std::vector<unsigned char> pixels((size_t)pixelWidth * pixelHeight * 4);
            glReadPixels(0, 0, pixelWidth, pixelHeight, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            if (FILE* f = fopen(screenshotPath, "wb"))
            {
               fprintf(f, "P6\n%d %d\n255\n", pixelWidth, pixelHeight);
               for (int y = pixelHeight - 1; y >= 0; --y)
               {
                  for (int x = 0; x < pixelWidth; ++x)
                     fwrite(&pixels[((size_t)y * pixelWidth + x) * 4], 1, 3, f);
               }
               fclose(f);
            }
         }

         std::_Exit(0);
      }
   }

   static inline const char* const sBenchRenderFrames = getenv("BESPOKE_BENCH_RENDER");
   int mBenchFrame{ 0 };
   double mBenchPollMs{ 0 };
   double mBenchStartTime{ 0 };
   std::vector<double> mBenchRenderTimes;

   //motion trails draw each frame over the last one instead of clearing it. android doesn't keep the last frame's
   //pixels after a swap unless the surface is asked to, which not every GPU can do, and drawing over whatever is left
   //in the buffer leaves ghost images of old frames
   bool CanDrawMotionTrails()
   {
#if BESPOKE_ANDROID
      EGLDisplay display = eglGetCurrentDisplay();
      EGLSurface surface = eglGetCurrentSurface(EGL_DRAW);
      if (surface != mMotionTrailsSurface) //the surface is recreated whenever bespoke comes back from the background
      {
         mMotionTrailsSurface = surface;
         eglSurfaceAttrib(display, surface, EGL_SWAP_BEHAVIOR, EGL_BUFFER_PRESERVED);
         EGLint swapBehavior = 0;
         eglQuerySurface(display, surface, EGL_SWAP_BEHAVIOR, &swapBehavior);
         eglGetError(); //clear the error from eglSurfaceAttrib, if it failed
         mCanDrawMotionTrails = swapBehavior == EGL_BUFFER_PRESERVED;
         ofLog() << "motion trails " << (mCanDrawMotionTrails ? "enabled" : "disabled, this GPU doesn't keep the previous frame");
      }
      return mCanDrawMotionTrails;
#else
      return true;
#endif
   }

#if BESPOKE_ANDROID
   EGLSurface mMotionTrailsSurface{ EGL_NO_SURFACE };
   bool mCanDrawMotionTrails{ false };
#endif

   int GetMouseButton(const MouseEvent& e)
   {
      if (e.mods.isPopupMenu())
         return 2;
      if (e.mods.isMiddleButtonDown())
         return 3;
      return 1;
   }

   //touch navigation: in touch navigation mode, one finger pans the canvas and two fingers pan and pinch-zoom.
   //outside of it, the first finger clicks as usual, but a second finger turns the gesture into a two-finger pan/zoom
   struct NavigationTouch
   {
      int mSourceIndex{ 0 };
      juce::Point<float> mPosition;
   };

   std::vector<NavigationTouch>::iterator FindNavigationTouch(const MouseEvent& e)
   {
      return std::find_if(mNavigationTouches.begin(), mNavigationTouches.end(), [&e](const NavigationTouch& touch)
                          {
                             return touch.mSourceIndex == e.source.getIndex();
                          });
   }

   bool ShouldAlwaysClick(const MouseEvent& e)
   {
#if BESPOKE_IOS
      if (IOSPointerInput::WasLastPressFromPointer()) //mice and trackpads have their own ways to scroll, so they always click
         return true;
#endif
      return mSynth.ShouldTouchAlwaysClick(e.getMouseDownX(), e.getMouseDownY());
   }

   bool StartNavigationTouch(const MouseEvent& e)
   {
      bool alwaysClick = ShouldAlwaysClick(e);

      //navigation mode, or joining a two-finger gesture that's already underway
      if (!alwaysClick && (mSynth.IsTouchNavigationMode() || (e.source.isTouch() && !mNavigationTouches.empty())))
      {
         mNavigationTouches.push_back({ e.source.getIndex(), e.position });
         return true;
      }

      if (!e.source.isTouch() || mClickTouch.mSourceIndex == -1)
         return false;

      //a second finger while the first is clicking
      if (alwaysClick || mClickTouchAlwaysClicks)
      {
         mIgnoredTouches.push_back(e.source.getIndex()); //bespoke only handles one pointer, so leave the click alone
         return true;
      }

      //turn it into a two-finger pan/zoom: end the first finger's click, and navigate with both
      mSynth.CancelInterfaceTap();
      auto* clickSource = Desktop::getInstance().getMouseSource(mClickTouch.mSourceIndex);
      mSynth.MouseReleased(mClickTouch.mPosition.x, mClickTouch.mPosition.y, 1, clickSource != nullptr ? *clickSource : e.source);
      mNavigationTouches.push_back(mClickTouch);
      mNavigationTouches.push_back({ e.source.getIndex(), e.position });
      mClickTouch.mSourceIndex = -1;
      return true;
   }

   void SetTouchPointer(juce::Point<float> position)
   {
      auto mouseScreenPos = Desktop::getInstance().getMainMouseSource().getScreenPosition();
      mMouseScreenXAtTouch = mouseScreenPos.x;
      mMouseScreenYAtTouch = mouseScreenPos.y;
      mTouchPointerX = position.x;
      mTouchPointerY = position.y;
      mUseTouchPointer = true;
   }

   //the pointer position in component space: the clicking touch if there is one, otherwise the mouse
   juce::Point<int> GetPointerPosition()
   {
      auto mouseScreenPos = Desktop::getInstance().getMainMouseSource().getScreenPosition();
      if (mUseTouchPointer)
      {
         if (mMainSourceIsListenerTouch)
            return juce::Point<float>(mTouchPointerX, mTouchPointerY).roundToInt();
         if (mouseScreenPos.x == mMouseScreenXAtTouch && mouseScreenPos.y == mMouseScreenYAtTouch)
            return juce::Point<float>(mTouchPointerX, mTouchPointerY).roundToInt();
         mUseTouchPointer = false; //the mouse moved, so it's the pointer again
      }
      return mouseScreenPos.roundToInt() - mScreenPosition;
   }

   bool IsIgnoredTouch(const MouseEvent& e) const
   {
      return std::find(mIgnoredTouches.begin(), mIgnoredTouches.end(), e.source.getIndex()) != mIgnoredTouches.end();
   }

   bool UpdateNavigationTouch(const MouseEvent& e)
   {
      auto it = FindNavigationTouch(e);
      if (it == mNavigationTouches.end())
         return false;

      if (it - mNavigationTouches.begin() >= 2) //only the first two touches navigate
      {
         it->mPosition = e.position;
         return true;
      }

      if (mNavigationTouches.size() == 1)
      {
         auto delta = e.position - it->mPosition;
         it->mPosition = e.position;
         mSynth.PanView(delta.x, delta.y);
         return true;
      }

      auto& touchA = mNavigationTouches[0];
      auto& touchB = mNavigationTouches[1];
      auto oldCenter = (touchA.mPosition + touchB.mPosition) * .5f;
      float oldDistance = touchA.mPosition.getDistanceFrom(touchB.mPosition);
      it->mPosition = e.position;
      auto newCenter = (touchA.mPosition + touchB.mPosition) * .5f;
      float newDistance = touchA.mPosition.getDistanceFrom(touchB.mPosition);

      mSynth.PanView(newCenter.x - oldCenter.x, newCenter.y - oldCenter.y);
      if (oldDistance > 1 && newDistance > 1)
         mSynth.MouseMagnify(newCenter.x, newCenter.y, newDistance / oldDistance, e.source);
      return true;
   }

   bool EndNavigationTouch(const MouseEvent& e)
   {
      auto it = FindNavigationTouch(e);
      if (it == mNavigationTouches.end())
         return false;
      mNavigationTouches.erase(it);
      return true;
   }

   //touch listeners get first pick of touches, see ITouchListener
   bool StartListenerTouch(const MouseEvent& e)
   {
      if (!e.source.isTouch())
         return false;
#if BESPOKE_IOS
      if (IOSPointerInput::WasLastPressFromPointer()) //mice and trackpads use the usual mouse handling
      {
         mSynth.TouchReleased(e.source.getIndex()); //in case we missed the release of an earlier touch with this index
         return false;
      }
      if (auto* peer = getPeer())
      {
         auto viewPos = peer->globalToLocal(localPointToGlobal(e.position));
         IOSPointerInput::AssociateTouch(e.source.getIndex(), viewPos.x, viewPos.y);
      }
#endif
      if (!mSynth.TouchPressed(e.source.getIndex(), e.position.x, e.position.y))
         return false;
      if (IsMainMouseSource(e))
      {
         //on mobile, the first finger down is also the main mouse source. don't let it move the pointer, which another finger might be using
         mMainSourceIsListenerTouch = true;
         mUseTouchPointer = true;
      }
      return true;
   }

   bool UpdateListenerTouch(const MouseEvent& e)
   {
      return e.source.isTouch() && mSynth.TouchMoved(e.source.getIndex(), e.position.x, e.position.y);
   }

   bool EndListenerTouch(const MouseEvent& e)
   {
      if (!e.source.isTouch() || !mSynth.TouchReleased(e.source.getIndex()))
         return false;
      if (IsMainMouseSource(e) && mMainSourceIsListenerTouch)
      {
         SetTouchPointer({ mTouchPointerX, mTouchPointerY }); //leave the pointer where it was, until the main source moves again
         mMainSourceIsListenerTouch = false;
      }
      return true;
   }

   static bool IsMainMouseSource(const MouseEvent& e)
   {
      return e.source == Desktop::getInstance().getMainMouseSource();
   }

   void mouseDown(const MouseEvent& e) override
   {
      if (StartListenerTouch(e))
         return;
      if (StartNavigationTouch(e))
         return;
      if (e.source.isTouch())
      {
         mClickTouch = { e.source.getIndex(), e.position };
         mClickTouchAlwaysClicks = ShouldAlwaysClick(e);
#if BESPOKE_IOS
         mClickTouchIsPointer = IOSPointerInput::WasLastPressFromPointer();
#endif
         SetTouchPointer(e.position);
      }
      mSynth.MousePressed(e.getMouseDownX(), e.getMouseDownY(), GetMouseButton(e), e.source);
   }

   void mouseUp(const MouseEvent& e) override
   {
      if (EndListenerTouch(e))
         return;
      if (EndNavigationTouch(e))
         return;
      if (IsIgnoredTouch(e))
      {
         mIgnoredTouches.erase(std::find(mIgnoredTouches.begin(), mIgnoredTouches.end(), e.source.getIndex()));
         return;
      }
      if (e.source.isTouch())
      {
         if (e.source.getIndex() != mClickTouch.mSourceIndex)
            return;
         mClickTouch.mSourceIndex = -1;
#if BESPOKE_IOS
         mClickTouchIsPointer = false;
#endif
         SetTouchPointer(e.position);
         mSynth.MouseMoved(e.getPosition().x, e.getPosition().y);
      }
      mSynth.MouseReleased(e.getPosition().x, e.getPosition().y, GetMouseButton(e), e.source);
   }

   void mouseDrag(const MouseEvent& e) override
   {
      if (UpdateListenerTouch(e) || UpdateNavigationTouch(e) || IsIgnoredTouch(e))
         return;
      if (e.source.isTouch())
      {
         if (e.source.getIndex() != mClickTouch.mSourceIndex)
            return;
         mClickTouch.mPosition = e.position;
         //MouseDragged reads the synth's pointer position, so update it from the touch first
         SetTouchPointer(e.position);
         mSynth.MouseMoved(e.getPosition().x, e.getPosition().y);
      }
      mSynth.MouseDragged(e.getPosition().x, e.getPosition().y, GetMouseButton(e), e.source);
   }

   void mouseMove(const MouseEvent& e) override
   {
      //Don't do mouse move in here, it really slows UI responsiveness in some scenarios. We do it when we render instead.
      //mSynth.MouseMoved(e.getPosition().x, e.getPosition().y);
   }

   void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel) override
   {
#if BESPOKE_IOS
      //juce can't report this on iOS, and iOS doesn't expose the natural scrolling setting. natural is the default there
      bool isReversed = true;
#else
      bool isReversed = wheel.isReversed;
#endif

      float invert = 1;
      if (isReversed)
         invert = -1;

      float scale = 6;
      if (wheel.isSmooth)
         scale = 30;

      if (!wheel.isInertial)
         mSynth.MouseScrolled(wheel.deltaX * scale, wheel.deltaY * scale * invert, wheel.isSmooth, isReversed, true);
   }

   void mouseMagnify(const MouseEvent& e, float scaleFactor) override
   {
      mSynth.MouseMagnify(e.getPosition().x, e.getPosition().y, scaleFactor, e.source);
   }

   bool keyPressed(const KeyPress& key) override
   {
      /*
       * This is a temporary fix for 1.0.1. This keyPressed handler
       * always returns true whether or not Bespoke handles the event
       * and with juce 6.1.1 it gets all the events. That 'return true'
       * therefore suppresses the cmd-q/alt-f4 to quit.
       *
       * The correct fix is take every key handler and make it have
       * a return type bool and then at the end return true if any
       * subordinate key handler returns true, and false if not,
       * but that touches the entire codebase, so to fix the 1.0 to
       * 1.0.1. regression with command q on macos, just for now do this
       * and if it gets merged, open an issue.
       */
#if BESPOKE_MAC
      if (key.getKeyCode() == 'Q' && key.getModifiers().isCommandDown())
      {
         return false;
      }
#else
      if (key.getKeyCode() == KeyPress::F4Key && key.getModifiers().isAltDown())
      {
         return false;
      }
#endif

      const bool isComposedCharacter = IsComposedCharacter(key);
      int keyCode = key.getTextCharacter();
      if (keyCode < 32 || (key.getModifiers().isAltDown() && !isComposedCharacter))
         keyCode = key.getKeyCode();
      bool isRepeat = true;
      auto pressed = std::find_if(mPressedKeys.begin(), mPressedKeys.end(), [keyCode](const PressedKey& pressedKey)
                                  {
                                     return pressedKey.mKeyCode == keyCode;
                                  });
      if (pressed == mPressedKeys.end())
      {
         //remember the physical key too, since a typed character like '@' doesn't map back to the key that is held
         mPressedKeys.push_back({ keyCode, key.getKeyCode() });
         isRepeat = false;
      }
      //the modifiers were used to type the character, so they shouldn't also be treated as a shortcut chord
      SetIgnoreCharacterModifiers(isComposedCharacter);
      mSynth.KeyPressed(keyCode, isRepeat);
      SetIgnoreCharacterModifiers(false);
      return true;
   }

   //many non-us layouts type characters such as ~ \ @ [ ] with a modifier. when that happens, the typed character is
   //what was meant, not the physical key
   static bool IsComposedCharacter(const KeyPress& key)
   {
      const ModifierKeys mods = key.getModifiers();
      const juce_wchar typed = key.getTextCharacter();
      if (!mods.isAltDown() || typed < 32)
         return false;
#if BESPOKE_WINDOWS
      //windows reports AltGr as Ctrl+Alt
      return mods.isCtrlDown();
#elif BESPOKE_MAC
      //option types non-ascii symbols on a us layout too, so only take plain ascii, so that alt+key shortcuts
      //like hotbinding with alt+number keep working there
      return !mods.isCommandDown() && !mods.isCtrlDown() && typed < 127;
#else
      return false;
#endif
   }

#if BESPOKE_MOBILE
   //TextInputTarget
   //bespoke's text fields do their own editing from key presses, so rather than exposing their contents to iOS, this
   //pretends to be a one-character field with the caret after the character, and turns iOS's edits into key presses:
   //deleting a range becomes backspaces, and inserting text becomes typed characters
   static constexpr int kFakeCaretPosition = 1;

   bool isTextInputActive() const override { return IKeyboardFocusListener::GetActiveKeyboardFocus() != nullptr; }
   Range<int> getHighlightedRegion() const override { return mTextInputHighlight; }
   void setHighlightedRegion(const Range<int>& newRange) override { mTextInputHighlight = newRange; }
   void setTemporaryUnderlining(const Array<Range<int>>&) override {}
   String getTextInRange(const Range<int>& range) const override { return String::repeatedString(" ", range.getLength()); }
   int getCaretPosition() const override { return mTextInputHighlight.getStart(); }
   Rectangle<int> getCaretRectangleForCharIndex(int) const override { return {}; }
   int getTotalNumChars() const override { return kFakeCaretPosition; }
   int getCharIndexForPoint(Point<int>) const override { return kFakeCaretPosition; }
   RectangleList<int> getTextBounds(Range<int>) const override { return {}; }

   void insertTextAtCaret(const String& textToInsert) override
   {
      for (int i = 0; i < mTextInputHighlight.getLength(); ++i)
         SendTypedKey(KeyPress::backspaceKey);
      for (auto character : textToInsert)
         SendTypedKey((int)character);
      mTextInputHighlight = { kFakeCaretPosition, kFakeCaretPosition };
   }

   VirtualKeyboardType getKeyboardType() override
   {
      if (auto* textEntry = dynamic_cast<TextEntry*>(IKeyboardFocusListener::GetActiveKeyboardFocus()))
      {
         if (textEntry->GetTextEntryType() == kTextEntry_Int)
            return numericKeyboard;
         if (textEntry->GetTextEntryType() == kTextEntry_Float)
            return decimalKeyboard;
      }
      return textKeyboard;
   }

   void SendTypedKey(int keyCode)
   {
      mSynth.KeyPressed(keyCode, false);
      mSynth.KeyReleased(keyCode);
   }
#endif

   bool keyStateChanged(bool isKeyDown) override
   {
      if (!isKeyDown)
      {
         for (auto iter = mPressedKeys.begin(); iter != mPressedKeys.end(); ++iter)
         {
            if (!KeyPress::isKeyCurrentlyDown(iter->mPhysicalKeyCode))
            {
               int keyCode = iter->mKeyCode;
               mPressedKeys.erase(iter);
               mSynth.KeyReleased(keyCode);
               break;
            }
         }
      }
      return false;
   }

   void focusGained(FocusChangeType cause) override
   {
      mSynth.Focus();
   }

   bool isInterestedInFileDrag(const StringArray& files) override
   {
      //TODO_PORT(Ryan)
      return true;
   }

   void filesDropped(const StringArray& files, int x, int y) override
   {
      std::vector<std::string> strFiles;
      for (auto& file : files)
         strFiles.push_back(file.toStdString());
      mSynth.FilesDropped(strFiles, x, y);
   }

   std::string GetAudioDevices()
   {
      std::string ret;
      OwnedArray<AudioIODeviceType> types;
      mGlobalManagers.mDeviceManager.createAudioDeviceTypes(types);
      for (int i = 0; i < types.size(); ++i)
      {
         String typeName(types[i]->getTypeName()); // This will be things like "DirectSound", "CoreAudio", etc.
         types[i]->scanForDevices(); // This must be called before getting the list of devices

         ret += "output:\n";
         {
            StringArray deviceNames(types[i]->getDeviceNames(false));
            for (int j = 0; j < deviceNames.size(); ++j)
               ret += typeName.toStdString() + ": " + deviceNames[j].toStdString() + "\n";
         }

         ret += "\ninput:\n";
         {
            StringArray deviceNames(types[i]->getDeviceNames(true));
            for (int j = 0; j < deviceNames.size(); ++j)
               ret += typeName.toStdString() + ": " + deviceNames[j].toStdString() + "\n";
         }

         ret += "\n";
      }
      return ret;
   }

   struct
   {
#if BESPOKE_LINUX
      BespokeAudioDeviceManager mDeviceManager;
#else
      juce::AudioDeviceManager mDeviceManager;
#endif
      juce::AudioFormatManager mAudioFormatManager;
   } mGlobalManagers;

   ModularSynth mSynth;

   int64 mLastFpsUpdateTime;
   int mFrameCountAccum;
   struct PressedKey
   {
      int mKeyCode{ 0 };
      int mPhysicalKeyCode{ 0 };
   };
   std::list<PressedKey> mPressedKeys;
   double mPixelRatio;
   juce::Point<int> mScreenPosition;
   juce::Point<int> mDesiredInitialPosition;
   SpaceMouseMessageWindow mSpaceMouseReader;
   FixedBlockAudioAdapter mBlockAdapter;
   std::atomic<bool> mUseBlockAdapter{ false };
#if BESPOKE_MOBILE
   bool mWasTextInputActive{ false };
   bool mClickTouchIsPointer{ false }; //mClickTouch is a mouse or trackpad press
   Range<int> mTextInputHighlight{ kFakeCaretPosition, kFakeCaretPosition };
#endif
   int mMatchingCallbackCount{ 0 }; //audio thread only
   static constexpr int kCallbacksBeforeAdapterBypass = 100; //~0.5s at 256 samples / 48k, avoids flip-flopping
   std::vector<NavigationTouch> mNavigationTouches;
   NavigationTouch mClickTouch{ -1, {} }; //the touch currently acting as the mouse, if any (bespoke only handles one pointer)
   bool mClickTouchAlwaysClicks{ false };
   std::vector<int> mIgnoredTouches; //extra touches that bespoke can't handle while a click is underway
   //where the last clicking touch was, used as the pointer position instead of the main mouse source until the real mouse moves.
   //on windows the main mouse source is the actual mouse, which doesn't follow touches. written on the message thread, read on the render thread
   std::atomic<bool> mUseTouchPointer{ false };
   std::atomic<bool> mMainSourceIsListenerTouch{ false }; //the main mouse source is a touch that belongs to a touch listener, so it isn't the pointer
   std::atomic<float> mTouchPointerX{ 0 };
   std::atomic<float> mTouchPointerY{ 0 };
   std::atomic<float> mMouseScreenXAtTouch{ 0 };
   std::atomic<float> mMouseScreenYAtTouch{ 0 };
   bool mHasInitialized{ false }; //initialise() has run once, see there
#if BESPOKE_ANDROID
   int mAndroidDeviceBufferSize{ 0 }; //see ChooseAndroidDeviceBufferSize()
   double mDeviceSampleRate{ 0 }; //for mAudioPerformanceHint, set in audioDeviceAboutToStart()
   bool mHasRequestedMicrophonePermission{ false };
   AndroidSupport::AudioThreadPerformanceHint mAudioPerformanceHint;
#endif
#if BESPOKE_IOS
   std::atomic<int> mAudioCallbackCount{ 0 };
   std::atomic<int> mLastCallbackSize{ 0 };
   double mLastBufferSizeRequestTime{ 0 };
#endif

   enum class AudioDeviceConnectionState
   {
      None,
      Connected,
      CheckForDisconnection,
      Disconnected
   };
   AudioDeviceConnectionState mAudioDeviceConnectionState{ AudioDeviceConnectionState::None };

   JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainContentComponent)
};


// (This function is called by the app startup code to create our main component)
Component* createMainContentComponent() { return new MainContentComponent(); }

// This function is called when opening the app with a bsk file.
void SetStartupSaveStateFile(const juce::String& bskFilePath, Component* component)
{
   auto* mainComponent = dynamic_cast<MainContentComponent*>(component);
   if (mainComponent == nullptr)
      ofLog() << "Non main component sent to SetStartupSaveStateFile";
   else
      mainComponent->SetStartupSaveStateFile(bskFilePath);
}
