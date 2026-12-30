/*
 *  Copyright (C) 2012-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "XBMCApp.h"

#include "AndroidKey.h"
#include "CompileInfo.h"
#include "FileItem.h"
#include "FileItemList.h"
#include "playlists/PlayList.h"
#include "playlists/PlayListFactory.h"
#include "utils/Mime.h"
// Audio Engine includes for Factory and interfaces
#include "GUIInfoManager.h"
#include "ServiceBroker.h"
#include "TextureCache.h"
#include "application/AppEnvironment.h"
#include "application/AppParams.h"
#include "application/Application.h"
#include "application/ApplicationComponents.h"
#include "application/ApplicationPlayer.h"
#include "application/ApplicationPowerHandling.h"
#include "cores/AudioEngine/AESinkFactory.h"
#include "cores/AudioEngine/Interfaces/AE.h"
#include "cores/AudioEngine/Sinks/AESinkAUDIOTRACK.h"
#include "cores/VideoPlayer/VideoRenderers/RenderManager.h"
#include "filesystem/SpecialProtocol.h"
#include "filesystem/VideoDatabaseFile.h"
#include "guilib/GUIComponent.h"
#include "GUILargeTextureManager.h" // LOCAL PATCH (megarushing): memory guard
#include "guilib/TextureManager.h" // LOCAL PATCH (megarushing): memory guard
#include "guilib/GUIWindowManager.h" // LOCAL PATCH (megarushing): memory guard
#include "guilib/WindowIDs.h" // LOCAL PATCH (megarushing): memory guard
#include "guilib/GUIWindowManager.h"
#include "guilib/guiinfo/GUIInfoLabels.h"
#include "input/actions/Action.h"
#include "input/actions/ActionIDs.h"
#include "input/mouse/MouseStat.h"
#include "interfaces/AnnouncementManager.h"
#include "interfaces/generic/ScriptInvocationManager.h"
#include "messaging/ApplicationMessenger.h"
#include "platform/xbmc.h"
#include "powermanagement/PowerManager.h"
#include "settings/AdvancedSettings.h"
#include "settings/DisplaySettings.h"
#include "settings/Settings.h"
#include "settings/SettingsComponent.h"
#include "threads/Event.h"
#include "utils/JSONVariantParser.h"
#include "utils/StringUtils.h"
#include "utils/TimeUtils.h"
#include "utils/URIUtils.h"
#include "utils/Variant.h"
#include "utils/log.h"
#include "video/VideoFileItemClassify.h"
#include "video/VideoInfoTag.h"
#include "windowing/GraphicContext.h"
#include "windowing/WinEvents.h"
#include "windowing/android/VideoSyncAndroid.h"
#include "windowing/android/WinSystemAndroid.h"

#include "platform/android/activity/IInputDeviceCallbacks.h"
#include "platform/android/activity/IInputDeviceEventHandler.h"
#include "platform/android/powermanagement/AndroidPowerSyscall.h"
#include "platform/android/storage/AndroidStorageProvider.h"

#include <memory>
#include <mutex>
#include <sstream>
#include <stdlib.h>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <chrono>
#include <string.h>
#include <time.h>

#include <android/bitmap.h>
#include <android/configuration.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <androidjni/ApplicationInfo.h>
#include <androidjni/BitmapFactory.h>
#include <androidjni/BroadcastReceiver.h>
#include <androidjni/Build.h>
#include <androidjni/CharSequence.h>
#include <androidjni/ConnectivityManager.h>
#include <androidjni/ContentResolver.h>
#include <androidjni/Context.h>
#include <androidjni/Cursor.h>
#include <androidjni/Display.h>
#include <androidjni/DisplayManager.h>
#include <androidjni/File.h>
#include <androidjni/FileProvider.h>
#include <androidjni/Intent.h>
#include <androidjni/IntentFilter.h>
#include <androidjni/JNIThreading.h>
#include <androidjni/KeyEvent.h>
#include <androidjni/MediaStore.h>
#include <androidjni/NetworkInfo.h>
#include <androidjni/PackageManager.h>
#include <androidjni/Resources.h>
#include <androidjni/System.h>
#include <androidjni/SystemClock.h>
#include <androidjni/SystemProperties.h>
#include <androidjni/URI.h>
#include <androidjni/View.h>
#include <androidjni/Window.h>
#include <androidjni/WindowManager.h>
#include <crossguid/guid.hpp>
#include <dlfcn.h>
#include <malloc.h>
#include <thread>
#include <pthread.h>
#include <sys/syscall.h>
#include <sys/ucontext.h>
#include <signal.h>
#include <link.h>
#include <atomic>
#include <new>
#include <jni.h>
#include <unistd.h>

#define ACTION_XBMC_RESUME "android.intent.XBMC_RESUME"

#define PLAYBACK_STATE_STOPPED  0x0000
#define PLAYBACK_STATE_PLAYING  0x0001
#define PLAYBACK_STATE_VIDEO    0x0100
#define PLAYBACK_STATE_AUDIO    0x0200
#define PLAYBACK_STATE_CANNOT_PAUSE 0x0400

using namespace ANNOUNCEMENT;
using namespace jni;
using namespace KODI::GUILIB;
using namespace KODI::VIDEO;
using namespace std::chrono_literals;

std::shared_ptr<CNativeWindow> CNativeWindow::CreateFromSurface(CJNISurfaceHolder holder)
{
  ANativeWindow* window = ANativeWindow_fromSurface(xbmc_jnienv(), holder.getSurface().get_raw());
  if (window)
    return std::shared_ptr<CNativeWindow>(new CNativeWindow(window));

  return {};
}

CNativeWindow::CNativeWindow(ANativeWindow* window) : m_window(window)
{
}

CNativeWindow::~CNativeWindow()
{
  if (m_window)
    ANativeWindow_release(m_window);
}

bool CNativeWindow::SetBuffersGeometry(int width, int height, int format)
{
  if (m_window)
    return (ANativeWindow_setBuffersGeometry(m_window, width, height, format) == 0);

  return false;
}

int32_t CNativeWindow::GetWidth() const
{
  if (m_window)
    return ANativeWindow_getWidth(m_window);

  return -1;
}

int32_t CNativeWindow::GetHeight() const
{
  if (m_window)
    return ANativeWindow_getHeight(m_window);

  return -1;
}

std::unique_ptr<CXBMCApp> CXBMCApp::m_appinstance;

CXBMCApp::CXBMCApp(ANativeActivity* nativeActivity, IInputHandler& inputHandler)
  : CJNIMainActivity(nativeActivity),
    CJNIBroadcastReceiver(
        CJNIBase::ToClassName(CJNIContext::getPackageName() + ".XBMCBroadcastReceiver")),
    m_inputHandler(inputHandler)
{
  m_activity = nativeActivity;
  if (m_activity == nullptr)
  {
    android_printf("CXBMCApp: invalid ANativeActivity instance");
    exit(1);
    return;
  }
  m_mainView = std::make_unique<CJNIXBMCMainView>(this);
  m_hdmiSource = CJNISystemProperties::get("ro.hdmi.device_type", "") == "4";
  android_printf("CXBMCApp: Created");

  // crossguid requires init on android only once on process start
  JNIEnv* env = xbmc_jnienv();
  xg::initJni(env);
}

CXBMCApp::~CXBMCApp()
{
}

void CXBMCApp::Announce(ANNOUNCEMENT::AnnouncementFlag flag,
                        const std::string& sender,
                        const std::string& message,
                        const CVariant& data)
{
  if (sender != CAnnouncementManager::ANNOUNCEMENT_SENDER)
    return;

  if (flag & Input)
  {
    if (message == "OnInputRequested")
      CAndroidKey::SetHandleSearchKeys(true);
    else if (message == "OnInputFinished")
      CAndroidKey::SetHandleSearchKeys(false);
  }
  else if (flag & Player)
  {
    if (message == "OnPlay" || message == "OnResume")
      OnPlayBackStarted();
    else if (message == "OnPause")
      OnPlayBackPaused();
    else if (message == "OnStop")
      OnPlayBackStopped();
    else if (message == "OnSeek")
    {
      m_mediaSessionUpdated = false;
      UpdateSessionState();
    }
    else if (message == "OnSpeedChanged")
    {
      m_mediaSessionUpdated = false;
      UpdateSessionState();
    }
    else if (message == "OnAVStart")
    {
      m_mediaSessionUpdated = false;
      UpdateSessionState();
    }
  }
  else if (flag & Info)
  {
    if (message == "OnChanged")
    {
      m_mediaSessionUpdated = false;
      UpdateSessionMetadata();
    }
  }
}

void CXBMCApp::onStart()
{
  android_printf("CXBMCApp::%s", __FUNCTION__);

  if (m_firstrun)
  {
    // LOCAL PATCH (megarushing): run() gives up when no window appears within 30 s (e.g. Kodi
    // started while the screen is off) and returns with m_firstrun still true. The next onStart then
    // assigned a new std::thread to the old, unjoined one -> std::terminate in onStart (bedroom
    // Shield, 8 crashes on 2026-10-16). Sinks, receivers and the media session were already set up
    // by the first onStart, so only the run thread is restarted.
    if (m_thread.joinable())
    {
      if (m_runActive)
        return; // the previous run() is still waiting for the window and will pick it up
      m_thread.join();
      m_runActive = true; // set before the thread exists, so a quick next onStart never joins it
      m_thread = std::thread(&CXBMCApp::run, this);
      return;
    }

    // Register sink
    AE::CAESinkFactory::ClearSinks();
    CAESinkAUDIOTRACK::Register();

    // Create thread to run Kodi main event loop
    m_runActive = true; // LOCAL PATCH (megarushing): see the restart path above
    m_thread = std::thread(&CXBMCApp::run, this);

    // Some intent filters MUST be registered in code rather than through the manifest
    CJNIIntentFilter intentFilter;
    intentFilter.addAction(CJNIIntent::ACTION_BATTERY_CHANGED);
    intentFilter.addAction(CJNIIntent::ACTION_SCREEN_ON);
    intentFilter.addAction(CJNIIntent::ACTION_HEADSET_PLUG);
    // We currently use HDMI_AUDIO_PLUG for mode switch, don't use it on TV's (device_type = "0"
    if (m_hdmiSource)
      intentFilter.addAction(CJNIAudioManager::ACTION_HDMI_AUDIO_PLUG);

    intentFilter.addAction(CJNIIntent::ACTION_SCREEN_OFF);
    intentFilter.addAction(CJNIConnectivityManager::CONNECTIVITY_ACTION);
    registerReceiver(*this, intentFilter);
    m_mediaSession = std::make_unique<CJNIXBMCMediaSession>();
    m_inputHandler.setDPI(GetDPI());
    runNativeOnUiThread(RegisterDisplayListenerCallback, nullptr);
  }
}

namespace
{
bool isHeadsetPlugged()
{
  CJNIAudioManager audioManager(CXBMCApp::getSystemService(CJNIContext::AUDIO_SERVICE));

  if (CJNIBuild::SDK_INT >= 26)
  {
    const CJNIAudioDeviceInfos devices =
        audioManager.getDevices(CJNIAudioManager::GET_DEVICES_OUTPUTS);

    for (const CJNIAudioDeviceInfo& device : devices)
    {
      const int type = device.getType();
      if (type == CJNIAudioDeviceInfo::TYPE_WIRED_HEADSET ||
          type == CJNIAudioDeviceInfo::TYPE_WIRED_HEADPHONES ||
          type == CJNIAudioDeviceInfo::TYPE_BLUETOOTH_A2DP ||
          type == CJNIAudioDeviceInfo::TYPE_BLUETOOTH_SCO)
      {
        return true;
      }
    }
    return false;
  }
  else
  {
    return audioManager.isWiredHeadsetOn() || audioManager.isBluetoothA2dpOn();
  }
}
} // namespace

void CXBMCApp::onResume()
{
  android_printf("CXBMCApp::%s", __FUNCTION__);

  if (g_application.IsInitialized() &&
      CServiceBroker::GetWinSystem()->GetOSScreenSaver()->IsInhibited())
    KeepScreenOn(true);

  // Reset shutdown timer on wake up
  if (g_application.IsInitialized() &&
      CServiceBroker::GetSettingsComponent()->GetSettings()->GetInt(
          CSettings::SETTING_POWERMANAGEMENT_SHUTDOWNTIME))
  {
    auto& components = CServiceBroker::GetAppComponents();
    const auto appPower = components.GetComponent<CApplicationPowerHandling>();
    appPower->ResetShutdownTimers();
  }

  const auto messenger = CServiceBroker::GetAppMessenger();
  if (messenger)
    messenger->PostMsg(TMSG_RESUMEAPP);

  m_headsetPlugged = isHeadsetPlugged();

  // Clear the applications cache. We could have installed/deinstalled apps
  {
    std::unique_lock lock(m_applicationsMutex);
    m_applications.clear();
  }

  const auto& components = CServiceBroker::GetAppComponents();
  const auto appPlayer = components.GetComponent<CApplicationPlayer>();
  if (m_bResumePlayback && appPlayer->IsPlaying())
  {
    if (appPlayer->HasVideo())
    {
      if (appPlayer->IsPaused())
        CServiceBroker::GetAppMessenger()->SendMsg(
            TMSG_GUI_ACTION, WINDOW_INVALID, -1,
            static_cast<void*>(new CAction(ACTION_PLAYER_PLAY)));
    }
  }

  // Re-request Visible Behind
  if ((m_playback_state & PLAYBACK_STATE_PLAYING) && (m_playback_state & PLAYBACK_STATE_VIDEO))
    RequestVisibleBehind(true);
}

void CXBMCApp::onPause()
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
  m_bResumePlayback = false;

  const auto& components = CServiceBroker::GetAppComponents();
  const auto appPlayer = components.GetComponent<CApplicationPlayer>();
  if (appPlayer->IsPlaying())
  {
    if (appPlayer->HasVideo())
    {
      if (!appPlayer->IsPaused() && !m_hasReqVisible)
      {
        CServiceBroker::GetAppMessenger()->SendMsg(TMSG_GUI_ACTION, WINDOW_INVALID, -1,
                                                   static_cast<void*>(new CAction(ACTION_PAUSE)));
        m_bResumePlayback = true;
      }
    }
  }

  if (m_hasReqVisible)
  {
    CGUIComponent* gui = CServiceBroker::GetGUI();
    if (gui)
    {
      gui->GetWindowManager().SwitchToFullScreen(true);
    }
  }

  KeepScreenOn(false);
  m_hasReqVisible = false;
}

void CXBMCApp::onStop()
{
  android_printf("CXBMCApp::%s", __FUNCTION__);

  if ((m_playback_state & PLAYBACK_STATE_PLAYING) && !m_hasReqVisible)
  {
    if (m_playback_state & PLAYBACK_STATE_CANNOT_PAUSE)
      CServiceBroker::GetAppMessenger()->SendMsg(TMSG_GUI_ACTION, WINDOW_INVALID, -1,
                                                 static_cast<void*>(new CAction(ACTION_STOP)));
    else if (m_playback_state & PLAYBACK_STATE_VIDEO)
      CServiceBroker::GetAppMessenger()->SendMsg(TMSG_GUI_ACTION, WINDOW_INVALID, -1,
                                                 static_cast<void*>(new CAction(ACTION_PAUSE)));
  }
}

void CXBMCApp::onDestroy()
{
  android_printf("CXBMCApp::%s", __FUNCTION__);

  unregisterReceiver(*this);

  UnregisterDisplayListener();
  if (const auto announcementManager = CServiceBroker::GetAnnouncementManager())
    announcementManager->RemoveAnnouncer(this);

  m_mediaSession.release();
}

void CXBMCApp::onSaveState(void **data, size_t *size)
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
  // no need to save anything as XBMC is running in its own thread
}

void CXBMCApp::onConfigurationChanged()
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
  // ignore any configuration changes like screen rotation etc
}

void CXBMCApp::onLowMemory()
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
  // can't do much as we don't want to close completely
}

void CXBMCApp::onCreateWindow(ANativeWindow* window)
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
}

void CXBMCApp::onResizeWindow()
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
  m_window.reset();
  // no need to do anything because we are fixed in fullscreen landscape mode
}

void CXBMCApp::onDestroyWindow()
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
}

void CXBMCApp::onGainFocus()
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
  m_hasFocus = true;
  auto& components = CServiceBroker::GetAppComponents();
  const auto appPower = components.GetComponent<CApplicationPowerHandling>();
  appPower->WakeUpScreenSaverAndDPMS();
}

void CXBMCApp::onLostFocus()
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
  m_hasFocus = false;
}

void CXBMCApp::RegisterDisplayListenerCallback(void*)
{
  CJNIDisplayManager displayManager(getSystemService(CJNIContext::DISPLAY_SERVICE));
  if (displayManager)
  {
    android_printf("CXBMCApp: installing DisplayManager::DisplayListener");
    displayManager.registerDisplayListener(CXBMCApp::Get().getDisplayListener());
  }
}

void CXBMCApp::UnregisterDisplayListener()
{
  CJNIDisplayManager displayManager(getSystemService(CJNIContext::DISPLAY_SERVICE));
  if (displayManager)
  {
    android_printf("CXBMCApp: removing DisplayManager::DisplayListener");
    displayManager.unregisterDisplayListener(m_displayListener.get_raw());
  }
}

void CXBMCApp::Initialize()
{
  CServiceBroker::GetAnnouncementManager()->AddAnnouncer(
      this, ANNOUNCEMENT::Input | ANNOUNCEMENT::Player | ANNOUNCEMENT::Info);

  // Quit() can't post TMSG_QUIT before the messenger exists. Quit() sets the atomic m_exiting before
  // it looks for the messenger, so at least one of both posts it (twice is harmless).
  if (m_exiting)
    CServiceBroker::GetAppMessenger()->PostMsg(TMSG_QUIT);
}

void CXBMCApp::Deinitialize()
{
}

bool CXBMCApp::Stop(int exitCode)
{
  if (m_exiting)
    return true; // stage two: android activity has finished

  // enter stage one: tell android to finish the activity
  CLog::Log(LOGINFO, "XBMCApp: Finishing the activity");

  m_exitCode = exitCode;

  // Notify Android its finish routine.
  // This will cause Android to run through its teardown events, it calls:
  // onPause(), onLostFocus(), onDestroyWindow(), onStop(), onDestroy().
  ANativeActivity_finish(m_activity);

  return false; // stage one: let android finish the activity
}

void CXBMCApp::Quit()
{
  // CLog may not be up
  android_printf("XBMCApp: Stopping the application...");

  uint32_t msgId;
  switch (m_exitCode)
  {
    case EXITCODE_QUIT:
      msgId = TMSG_QUIT;
      break;
    case EXITCODE_POWERDOWN:
      msgId = TMSG_POWERDOWN;
      break;
    case EXITCODE_REBOOT:
      msgId = TMSG_RESTART;
      break;
    case EXITCODE_RESTARTAPP:
      msgId = TMSG_RESTARTAPP;
      break;
    default:
      android_printf("CXBMCApp::%s: Unexpected exit code %d, defaulting to QUIT", __FUNCTION__,
                     m_exitCode);
      msgId = TMSG_QUIT;
      break;
  }

  m_exiting = true; // enter stage two: android activity has finished. go on with stopping Kodi
  if (const auto messenger = CServiceBroker::GetAppMessenger())
    messenger->PostMsg(msgId);

  // wait for the run thread to finish
  if (m_thread.joinable())
    m_thread.join();

  // Note: CLog no longer available here.
  android_printf("CXBMCApp::%s: Application stopped!", __FUNCTION__);
}

void CXBMCApp::KeepScreenOnCallback(void* onVariant)
{
  CVariant* onV = static_cast<CVariant*>(onVariant);
  bool on = onV->asBoolean();
  delete onV;

  CJNIWindow window = getWindow();
  if (window)
  {
    on ? window.addFlags(CJNIWindowManagerLayoutParams::FLAG_KEEP_SCREEN_ON)
       : window.clearFlags(CJNIWindowManagerLayoutParams::FLAG_KEEP_SCREEN_ON);
  }
}

void CXBMCApp::KeepScreenOn(bool on)
{
  android_printf("CXBMCApp::%s: %s", __FUNCTION__, on ? "true" : "false");
  // this object is deallocated in the callback
  CVariant* variant = new CVariant(on);
  runNativeOnUiThread(KeepScreenOnCallback, variant);
}

bool CXBMCApp::AcquireAudioFocus()
{
  CJNIAudioManager audioManager(getSystemService(CJNIContext::AUDIO_SERVICE));

  int result;

  if (CJNIBuild::SDK_INT >= 26)
  {
    CJNIAudioFocusRequestClassBuilder audioFocusBuilder(CJNIAudioManager::AUDIOFOCUS_GAIN);
    CJNIAudioAttributesBuilder audioAttrBuilder;

    audioAttrBuilder.setUsage(CJNIAudioAttributes::USAGE_MEDIA);
    audioAttrBuilder.setContentType(CJNIAudioAttributes::CONTENT_TYPE_MUSIC);

    audioFocusBuilder.setAudioAttributes(audioAttrBuilder.build());
    audioFocusBuilder.setAcceptsDelayedFocusGain(true);
    audioFocusBuilder.setWillPauseWhenDucked(true);
    audioFocusBuilder.setOnAudioFocusChangeListener(m_audioFocusListener);

    // Request audio focus for playback
    result = audioManager.requestAudioFocus(audioFocusBuilder.build());
  }
  else
  {
    // Request audio focus for playback
    result = audioManager.requestAudioFocus(m_audioFocusListener,
                                            // Use the music stream.
                                            CJNIAudioManager::STREAM_MUSIC,
                                            // Request permanent focus.
                                            CJNIAudioManager::AUDIOFOCUS_GAIN);
  }
  if (result != CJNIAudioManager::AUDIOFOCUS_REQUEST_GRANTED)
  {
    android_printf("Audio Focus request failed");
    return false;
  }
  return true;
}

bool CXBMCApp::ReleaseAudioFocus()
{
  CJNIAudioManager audioManager(getSystemService(CJNIContext::AUDIO_SERVICE));
  int result;

  if (CJNIBuild::SDK_INT >= 26)
  {
    // Abandon requires the same AudioFocusRequest as the request
    CJNIAudioFocusRequestClassBuilder audioFocusBuilder(CJNIAudioManager::AUDIOFOCUS_GAIN);
    CJNIAudioAttributesBuilder audioAttrBuilder;

    audioAttrBuilder.setUsage(CJNIAudioAttributes::USAGE_MEDIA);
    audioAttrBuilder.setContentType(CJNIAudioAttributes::CONTENT_TYPE_MUSIC);

    audioFocusBuilder.setAudioAttributes(audioAttrBuilder.build());
    audioFocusBuilder.setAcceptsDelayedFocusGain(true);
    audioFocusBuilder.setWillPauseWhenDucked(true);
    audioFocusBuilder.setOnAudioFocusChangeListener(m_audioFocusListener);

    // Release audio focus after playback
    result = audioManager.abandonAudioFocusRequest(audioFocusBuilder.build());
  }
  else
  {
    // Release audio focus after playback
    result = audioManager.abandonAudioFocus(m_audioFocusListener);
  }

  if (result != CJNIAudioManager::AUDIOFOCUS_REQUEST_GRANTED)
  {
    android_printf("Audio Focus abandon failed");
    return false;
  }
  return true;
}

void CXBMCApp::RequestVisibleBehind(bool requested)
{
  if (requested == m_hasReqVisible)
    return;

  if (CJNIBuild::SDK_INT < 26)
    m_hasReqVisible = requestVisibleBehind(requested);

  CLog::Log(LOGDEBUG, "Visible Behind request: {}", m_hasReqVisible ? "true" : "false");
}

namespace
{
// LOCAL PATCH (megarushing): defined with the memory guard below.
void ArmEmergencyReserve();
void OnAllocationFailure();
} // namespace
namespace stallwatch
{
void Stop(); // LOCAL PATCH (megarushing): defined with the stall watchdog below.
} // namespace stallwatch

void CXBMCApp::run()
{
  int status = 0;
  // LOCAL PATCH (megarushing): see onStart (m_runActive is set there, before this thread starts).
  struct RunActiveReset
  {
    std::atomic<bool>& flag;
    ~RunActiveReset() { flag = false; }
  } runActiveReset{m_runActive};

  SetupEnv();

  // Wait for main window
  if (!GetNativeWindow(30000))
    return;

  m_firstrun = false;
  // LOCAL PATCH (megarushing): emergency reserve for failing operator new (see MemoryGuard).
  ArmEmergencyReserve();
  std::set_new_handler(OnAllocationFailure);
  android_printf(" => running XBMC_Run...");

  CAppEnvironment::SetUp(std::make_shared<CAppParams>());
  status = XBMC_Run(true);
  stallwatch::Stop(); // LOCAL PATCH (megarushing): the watchdog logs; stop it before logging goes away
  CAppEnvironment::TearDown();

  android_printf(" => XBMC_Run finished with %d", status);
}

bool CXBMCApp::XBMC_SetupDisplay()
{
  android_printf("XBMC_SetupDisplay()");
  bool result;
  CServiceBroker::GetAppMessenger()->SendMsg(TMSG_DISPLAY_SETUP, -1, -1,
                                             static_cast<void*>(&result));
  return result;
}

bool CXBMCApp::XBMC_DestroyDisplay()
{
  android_printf("XBMC_DestroyDisplay()");
  bool result;
  CServiceBroker::GetAppMessenger()->SendMsg(TMSG_DISPLAY_DESTROY, -1, -1,
                                             static_cast<void*>(&result));
  return result;
}

bool CXBMCApp::SetBuffersGeometry(int width, int height, int format)
{
  if (m_window)
    return m_window->SetBuffersGeometry(width, height, format);

  return false;
}

void CXBMCApp::SetDisplayModeCallback(void* modeVariant)
{
  CVariant* modeV = static_cast<CVariant*>(modeVariant);
  int mode = (*modeV)["mode"].asInteger();
  delete modeV;

  CJNIWindow window = getWindow();
  if (window)
  {
    CJNIWindowManagerLayoutParams params = window.getAttributes();
    if (params.getpreferredDisplayModeId() != mode)
    {
      params.setpreferredDisplayModeId(mode);
      window.setAttributes(params);
      return;
    }
  }
  CXBMCApp::Get().m_displayChangeEvent.Set();
}

void CXBMCApp::SetDisplayMode(int mode, float rate)
{
  if (mode < 1.0)
  {
    CLog::LogF(LOGDEBUG, "Invalid mode: {}", mode);
    return;
  }
  CJNIWindow window = getWindow();
  if (window)
  {
    CJNIWindowManagerLayoutParams params = window.getAttributes();
    if (params.getpreferredDisplayModeId() == mode)
    {
      CLog::LogF(LOGDEBUG, "Requested mode and preferred mode match");
      return;
    }
  }
  m_displayChangeEvent.Reset();

  if (m_hdmiSource)
    dynamic_cast<CWinSystemAndroid*>(CServiceBroker::GetWinSystem())->InitiateModeChange();

  std::map<std::string, CVariant> vmap;
  vmap["mode"] = mode;
  m_refreshRate = rate;
  CVariant *variant = new CVariant(vmap);
  runNativeOnUiThread(SetDisplayModeCallback, variant);
  if (g_application.IsInitialized())
    m_displayChangeEvent.Wait(5000ms);
}

int CXBMCApp::android_printf(const char* format, ...)
{
  // For use before CLog is setup by XBMC_Run()
  va_list args, args_copy;
  va_start(args, format);
  va_copy(args_copy, args);
  int result;

  if (CServiceBroker::IsLoggingUp())
  {
    std::string message;
    int len = vsnprintf(0, 0, format, args_copy);
    message.resize(len);
    result = vsnprintf(message.data(), len + 1, format, args);
    CLog::Log(LOGDEBUG, "{}", message);
  }
  else
  {
    result = __android_log_vprint(ANDROID_LOG_VERBOSE, "Kodi", format, args);
  }

  va_end(args_copy);
  va_end(args);

  return result;
}

int CXBMCApp::GetDPI() const
{
  if (m_activity->assetManager == nullptr)
    return 0;

  // grab DPI from the current configuration - this is approximate
  // but should be close enough for what we need
  AConfiguration *config = AConfiguration_new();
  AConfiguration_fromAssetManager(config, m_activity->assetManager);
  int dpi = AConfiguration_getDensity(config);
  AConfiguration_delete(config);

  return dpi;
}

CRect CXBMCApp::MapRenderToDroid(const CRect& srcRect)
{
  float scaleX = 1.0;
  float scaleY = 1.0;

  CJNIRect r = getDisplayRect();
  if (r.width() && r.height())
  {
    RESOLUTION_INFO renderRes = CDisplaySettings::GetInstance().GetResolutionInfo(CServiceBroker::GetWinSystem()->GetGfxContext().GetVideoResolution());
    scaleX = (double)r.width() / renderRes.iWidth;
    scaleY = (double)r.height() / renderRes.iHeight;
  }

  return CRect(srcRect.x1 * scaleX, srcRect.y1 * scaleY, srcRect.x2 * scaleX, srcRect.y2 * scaleY);
}

void CXBMCApp::UpdateSessionMetadata()
{
  const auto& components = CServiceBroker::GetAppComponents();
  const auto appPlayer = components.GetComponent<CApplicationPlayer>();
  CGUIInfoManager& infoMgr = CServiceBroker::GetGUI()->GetInfoManager();
  CJNIMediaMetadataBuilder builder;
  builder
      .putString(CJNIMediaMetadata::METADATA_KEY_DISPLAY_TITLE,
                 infoMgr.GetLabel(PLAYER_TITLE, INFO::DEFAULT_CONTEXT))
      .putString(CJNIMediaMetadata::METADATA_KEY_TITLE,
                 infoMgr.GetLabel(PLAYER_TITLE, INFO::DEFAULT_CONTEXT))
      .putLong(CJNIMediaMetadata::METADATA_KEY_DURATION, appPlayer->GetTotalTime())
      //      .putString(CJNIMediaMetadata::METADATA_KEY_ART_URI, thumb)
      //      .putString(CJNIMediaMetadata::METADATA_KEY_DISPLAY_ICON_URI, thumb)
      //      .putString(CJNIMediaMetadata::METADATA_KEY_ALBUM_ART_URI, thumb)
      ;

  std::string thumb;
  if (m_playback_state & PLAYBACK_STATE_VIDEO)
  {
    builder
        .putString(CJNIMediaMetadata::METADATA_KEY_DISPLAY_SUBTITLE,
                   infoMgr.GetLabel(VIDEOPLAYER_TAGLINE, INFO::DEFAULT_CONTEXT))
        .putString(CJNIMediaMetadata::METADATA_KEY_ARTIST,
                   infoMgr.GetLabel(VIDEOPLAYER_DIRECTOR, INFO::DEFAULT_CONTEXT));
    thumb = infoMgr.GetImage(VIDEOPLAYER_COVER, -1);
  }
  else if (m_playback_state & PLAYBACK_STATE_AUDIO)
  {
    builder
        .putString(CJNIMediaMetadata::METADATA_KEY_DISPLAY_SUBTITLE,
                   infoMgr.GetLabel(MUSICPLAYER_ARTIST, INFO::DEFAULT_CONTEXT))
        .putString(CJNIMediaMetadata::METADATA_KEY_ARTIST,
                   infoMgr.GetLabel(MUSICPLAYER_ARTIST, INFO::DEFAULT_CONTEXT));
    thumb = infoMgr.GetImage(MUSICPLAYER_COVER, -1);
  }
  bool needrecaching = false;
  std::string cachefile = CServiceBroker::GetTextureCache()->CheckCachedImage(thumb, needrecaching);
  if (!cachefile.empty())
  {
    std::string actualfile = CSpecialProtocol::TranslatePath(cachefile);
    CJNIBitmap bmp = CJNIBitmapFactory::decodeFile(actualfile);
    if (bmp)
      builder.putBitmap(CJNIMediaMetadata::METADATA_KEY_ART, bmp);
  }
  m_mediaSession->updateMetadata(builder.build());
}

void CXBMCApp::UpdateSessionState()
{
  CJNIPlaybackStateBuilder builder;
  int state = CJNIPlaybackState::STATE_NONE;
  int64_t pos = 0;
  float speed = 0.0;
  const auto& components = CServiceBroker::GetAppComponents();
  const auto appPlayer = components.GetComponent<CApplicationPlayer>();
  uint32_t oldPlayState = m_playback_state;
  if (m_playback_state != PLAYBACK_STATE_STOPPED)
  {
    if (appPlayer->HasVideo())
      m_playback_state |= PLAYBACK_STATE_VIDEO;
    else
      m_playback_state &= ~PLAYBACK_STATE_VIDEO;

    if (appPlayer->HasAudio())
      m_playback_state |= PLAYBACK_STATE_AUDIO;
    else
      m_playback_state &= ~PLAYBACK_STATE_AUDIO;

    pos = appPlayer->GetTime();
    speed = appPlayer->GetPlaySpeed();

    if (m_playback_state & PLAYBACK_STATE_PLAYING)
      state = CJNIPlaybackState::STATE_PLAYING;
    else
      state = CJNIPlaybackState::STATE_PAUSED;
  }
  else
    state = CJNIPlaybackState::STATE_STOPPED;

  if ((oldPlayState != m_playback_state) || !m_mediaSessionUpdated)
  {
    builder.setState(state, pos, speed, CJNISystemClock::elapsedRealtime())
        .setActions(CJNIPlaybackState::PLAYBACK_POSITION_UNKNOWN);
    m_mediaSession->updatePlaybackState(builder.build());
    m_mediaSessionUpdated = true;
  }
}

void CXBMCApp::OnPlayBackStarted()
{
  CLog::Log(LOGDEBUG, "CXBMCApp::{}", __FUNCTION__);
  const auto& components = CServiceBroker::GetAppComponents();
  const auto appPlayer = components.GetComponent<CApplicationPlayer>();

  m_playback_state = PLAYBACK_STATE_PLAYING;
  if (appPlayer->HasVideo())
    m_playback_state |= PLAYBACK_STATE_VIDEO;
  if (appPlayer->HasAudio())
    m_playback_state |= PLAYBACK_STATE_AUDIO;
  if (!appPlayer->CanPause())
    m_playback_state |= PLAYBACK_STATE_CANNOT_PAUSE;

  m_mediaSession->activate(true);
  m_mediaSessionUpdated = false;
  UpdateSessionState();

  CJNIIntent intent(ACTION_XBMC_RESUME, CJNIURI::EMPTY, *this, get_class(CJNIContext::get_raw()));
  m_mediaSession->updateIntent(intent);

  AcquireAudioFocus();
  CAndroidKey::SetHandleMediaKeys(false);

  RequestVisibleBehind(true);
}

void CXBMCApp::OnPlayBackPaused()
{
  CLog::Log(LOGDEBUG, "CXBMCApp::{}", __FUNCTION__);

  m_playback_state &= ~PLAYBACK_STATE_PLAYING;
  m_mediaSessionUpdated = false;
  UpdateSessionState();

  RequestVisibleBehind(false);
  ReleaseAudioFocus();
}

void CXBMCApp::OnPlayBackStopped()
{
  CLog::Log(LOGDEBUG, "CXBMCApp::{}", __FUNCTION__);

  m_playback_state = PLAYBACK_STATE_STOPPED;
  m_mediaSessionUpdated = false;
  UpdateSessionState();
  m_mediaSession->activate(false);

  RequestVisibleBehind(false);
  CAndroidKey::SetHandleMediaKeys(true);
  ReleaseAudioFocus();
}

const CJNIViewInputDevice CXBMCApp::GetInputDevice(int deviceId)
{
  CJNIInputManager inputManager(getSystemService(CJNIContext::INPUT_SERVICE));
  return inputManager.getInputDevice(deviceId);
}

std::vector<int> CXBMCApp::GetInputDeviceIds()
{
  CJNIInputManager inputManager(getSystemService(CJNIContext::INPUT_SERVICE));
  return inputManager.getInputDeviceIds();
}

// LOCAL PATCH (megarushing): Android memory guard.
// The bedroom Shield (2 GB RAM, 512 MB zram, 32-bit Kodi) runs out of RAM while browsing image-heavy
// skins, and Android's low-memory killer then kills Kodi without warning (measured 2026-10-18:
// native heap 170 -> 510 MB in 4 Arctic Fuse tabs, swap 0, am_low_memory). Kodi's own cleanup only
// frees images 2 s after they are unused and never looks at system memory. Under pressure this
// frees unused images and GPU textures at once and hands freed heap pages back to Android.
// Every check is logged as "MemoryGuard:" so a later crash shows the memory state before it.
namespace
{
// Tunables (KB). Pressure = act; critical = act every check and log loudly.
constexpr long GUARD_PRESSURE_AVAIL_KB = 450 * 1024; // MemAvailable below this
constexpr long GUARD_CRITICAL_AVAIL_KB = 300 * 1024;
constexpr long GUARD_PRESSURE_SWAPFREE_KB = 96 * 1024; // zram almost full
constexpr long GUARD_PRESSURE_VMSIZE_KB = 3000L * 1024; // 32-bit address space (~4 GB) filling up
constexpr long GUARD_CRITICAL_VMSIZE_KB = 3400L * 1024;
constexpr int GUARD_CHECK_EVERY_MS = 2000;
constexpr int GUARD_RELIEF_EVERY_MS = 10000; // under plain pressure, at most one relief pass per 10 s
// While a video plays, free RAM sits low by nature (decoder buffers) and images are not the issue:
// relieve at most every 30 s and skip the heap purge, which runs on this (render) thread.
constexpr int GUARD_RELIEF_EVERY_MS_VIDEO = 30000;
constexpr long GUARD_PREPLAY_UNLOAD_AVAIL_KB = 600 * 1024; // unload hidden menus for a video below this
constexpr int GUARD_REPORT_EVERY_MS = 60000; // routine "MemoryGuard: ok" line
constexpr int GUARD_M_PURGE = -101; // bionic mallopt M_PURGE (API 28+): return free heap pages to the OS
constexpr int GUARD_M_DECAY_TIME = -100; // bionic mallopt M_DECAY_TIME: 1 = give freed pages back over time
// The VmSize limits are for the ~4 GB 32-bit address space. A 64-bit process reserves far more than it
// uses (15 GB seen on the living-room Shield), which kept the guard at CRITICAL all the time.
constexpr bool GUARD_CHECK_ADDRESS_SPACE = sizeof(void*) == 4;

long ReadProcKb(const char* file, const char* key)
{
  FILE* f = fopen(file, "re");
  if (!f)
    return -1;
  char line[256];
  long value = -1;
  const size_t len = strlen(key);
  while (fgets(line, sizeof(line), f))
  {
    if (strncmp(line, key, len) == 0 && line[len] == ':')
    {
      value = strtol(line + len + 1, nullptr, 10);
      break;
    }
  }
  fclose(f);
  return value;
}

struct GuardState
{
  std::chrono::steady_clock::time_point nextCheck{};
  std::chrono::steady_clock::time_point nextRelief{};
  std::chrono::steady_clock::time_point nextReport{};
  int level = 0;
  bool unloadedThisPlayback = false;
};
GuardState g_memoryGuard;

// Emergency reserve: address space held back so that a failing operator new in Kodi's own code
// can get room once more instead of throwing std::bad_alloc (uncaught -> abort, 3 crashes in the
// bedroom Shield census). Untouched pages cost no RAM, only 32-bit address space.
constexpr size_t GUARD_RESERVE_BYTES = 24 * 1024 * 1024;
std::atomic<void*> g_emergencyReserve{nullptr};
std::atomic<int> g_reserveReleases{0};

void ArmEmergencyReserve()
{
  if (!g_emergencyReserve.load())
    g_emergencyReserve = malloc(GUARD_RESERVE_BYTES);
}

void OnAllocationFailure()
{
  void* reserve = g_emergencyReserve.exchange(nullptr);
  if (reserve)
  {
    free(reserve);
    g_reserveReleases++; // logged later by MemoryGuardProcess: no logging here, the failing
                         // allocation may come from inside the logger while it holds its mutex
    return; // operator new retries
  }
  std::set_new_handler(nullptr); // nothing left: let this allocation throw as usual
}

void MemoryGuardProcess(bool playingVideo)
{
  using namespace std::chrono;
  const auto now = steady_clock::now();
  if (now < g_memoryGuard.nextCheck)
    return;
  g_memoryGuard.nextCheck = now + milliseconds(GUARD_CHECK_EVERY_MS);

  CGUIComponent* gui = CServiceBroker::GetGUI();
  if (!gui)
    return;

  const long avail = ReadProcKb("/proc/meminfo", "MemAvailable");
  const long swapFree = ReadProcKb("/proc/meminfo", "SwapFree");
  const long swapTotal = ReadProcKb("/proc/meminfo", "SwapTotal");
  const long vmSize = ReadProcKb("/proc/self/status", "VmSize");
  const long rss = ReadProcKb("/proc/self/status", "VmRSS");

  // LOCAL PATCH (megarushing): during a video under critical memory pressure (4K Dolby Vision on
  // the 2 GB Shield: decoder + composer take ~600 MB of graphics memory and zram thrashes, which
  // shows as stutter), unload the hidden menu windows once per playback; they reload afterwards.
  if (!playingVideo && gui->GetWindowManager().GetActiveWindow() != WINDOW_FULLSCREEN_VIDEO)
    g_memoryGuard.unloadedThisPlayback = false;
  int level = 0;
  if ((avail >= 0 && avail < GUARD_PRESSURE_AVAIL_KB) ||
      (swapTotal > 0 && swapFree >= 0 && swapFree < GUARD_PRESSURE_SWAPFREE_KB) ||
      (GUARD_CHECK_ADDRESS_SPACE && vmSize > GUARD_PRESSURE_VMSIZE_KB))
    level = 1;
  if ((avail >= 0 && avail < GUARD_CRITICAL_AVAIL_KB) ||
      (GUARD_CHECK_ADDRESS_SPACE && vmSize > GUARD_CRITICAL_VMSIZE_KB))
    level = 2;

  // Unload as soon as fullscreen video is up and RAM is below the threshold: the 4K decoder's
  // start-up burst came within seconds and the low-memory killer won (bedroom Shield 04:36:27).
  const bool fullscreenVideo =
      gui->GetWindowManager().GetActiveWindow() == WINDOW_FULLSCREEN_VIDEO;
  if ((playingVideo || fullscreenVideo) && !g_memoryGuard.unloadedThisPlayback &&
      ((avail >= 0 && avail < GUARD_PREPLAY_UNLOAD_AVAIL_KB) || level == 2))
  {
    g_memoryGuard.unloadedThisPlayback = true;
    const int unloaded = gui->GetWindowManager().UnloadHiddenKeptWindows();
    gui->GetLargeTextureManager().CleanupUnusedImages(true);
    gui->GetTextureManager().FreeUnusedTextures(0);
    CLog::Log(LOGWARNING, "MemoryGuard: playback under critical memory, unloaded {} hidden windows",
              unloaded);
  }
  const auto before = gui->GetLargeTextureManager().GetStats();
  const bool relieve = playingVideo ? (level >= 1 && now >= g_memoryGuard.nextRelief)
                                    : (level == 2 || (level == 1 && now >= g_memoryGuard.nextRelief));
  if (relieve)
  {
    g_memoryGuard.nextRelief =
        now + milliseconds(playingVideo ? GUARD_RELIEF_EVERY_MS_VIDEO : GUARD_RELIEF_EVERY_MS);
    if (level == 2)
      CScriptInvocationManager::GetInstance().ReleaseIdlePooledInvokers("critical memory");
    gui->GetLargeTextureManager().CleanupUnusedImages(true);
    gui->GetTextureManager().FreeUnusedTextures(0);
    // mallopt is declared only for API >= 26; Kodi builds against API 21, so look it up at runtime.
    using MalloptFn = int (*)(int, int);
    static const auto mallopt_fn = reinterpret_cast<MalloptFn>(dlsym(RTLD_DEFAULT, "mallopt"));
    static const bool decayOn = [] {
      // 64-bit only: freed heap was kept (mallinfo: 229 MB free inside a 790 MB heap after browsing).
      if (sizeof(void*) == 8 && mallopt_fn)
        return mallopt_fn(GUARD_M_DECAY_TIME, 1) == 1;
      return false;
    }();
    const struct mallinfo heapBefore = mallinfo();
    if (mallopt_fn && !playingVideo)
      mallopt_fn(GUARD_M_PURGE, 0);
    const struct mallinfo heapAfter = mallinfo();
    const auto after = gui->GetLargeTextureManager().GetStats();
    const long rssAfter = ReadProcKb("/proc/self/status", "VmRSS");
    CLog::Log(LOGINFO, "MemoryGuard: heap used {}MB free {}->{}MB (decay {})",
              static_cast<long>(heapAfter.uordblks >> 20), static_cast<long>(heapBefore.fordblks >> 20),
              static_cast<long>(heapAfter.fordblks >> 20), decayOn ? "on" : "off");
    CLog::Log(level == 2 ? LOGWARNING : LOGINFO,
              "MemoryGuard: {} avail={}MB swapFree={}MB vmsize={}MB rss={}->{}MB | images {}->{} "
              "(referenced {}, queued {}) undrawnPixels={}->{}MB (referenced {}MB)",
              level == 2 ? "CRITICAL" : "pressure", avail / 1024, swapFree / 1024, vmSize / 1024,
              rss / 1024, rssAfter / 1024, before.allocated, after.allocated, after.referenced,
              after.queued, before.pixelBytes >> 20, after.pixelBytes >> 20,
              after.pixelBytesReferenced >> 20);
  }
  else if (level != g_memoryGuard.level || now >= g_memoryGuard.nextReport)
  {
    CLog::Log(LOGINFO,
              "MemoryGuard: {} avail={}MB swapFree={}MB vmsize={}MB rss={}MB | images {} (referenced "
              "{}, queued {}) undrawnPixels={}MB (referenced {}MB)",
              level == 0 ? "ok" : (level == 1 ? "pressure" : "CRITICAL"), avail / 1024,
              swapFree / 1024, vmSize / 1024, rss / 1024, before.allocated, before.referenced,
              before.queued, before.pixelBytes >> 20, before.pixelBytesReferenced >> 20);
  }
  if (g_reserveReleases.exchange(0) > 0)
    CLog::Log(LOGWARNING, "MemoryGuard: an allocation failed and used the emergency reserve");
  if (level == 0 && !g_emergencyReserve.load())
  {
    ArmEmergencyReserve(); // re-arm once memory is fine again
    std::set_new_handler(OnAllocationFailure);
  }
  if (level != g_memoryGuard.level || now >= g_memoryGuard.nextReport)
    g_memoryGuard.nextReport = now + milliseconds(GUARD_REPORT_EVERY_MS);
  g_memoryGuard.level = level;
}
} // namespace


// LOCAL PATCH (megarushing): main-loop stall watchdog.
// Kodi's main loop sometimes stops for 30+ s (navigation freezes, JSON-RPC timeouts) and, when Android
// then destroys the window, surfaceDestroyed() waits on that loop and Android kills Kodi with an ANR
// (bedroom Shield 2026-10-18 05:20, 05:35). No root = no stack dump from outside, so the loop reports
// itself: if the heartbeat stops for > 5 s, a watchdog thread signals the main thread; the handler
// copies pc/lr and return-address candidates from the stack into a static buffer (no logging, no
// allocation inside the handler); the watchdog logs them as "lib+offset" for offline symbolizing.
namespace stallwatch
{
constexpr int STALL_MS = 5000;
constexpr int REPORT_EVERY_MS = 10000;
constexpr int MAX_ADDRS = 48;
// The scan also picks up stale return addresses (libc/scudo) that can fill MAX_ADDRS before the
// first libkodi.so frame, so libkodi.so addresses are collected separately as well.
constexpr int MAX_KODI_ADDRS = 24;
constexpr size_t MAX_SCAN_BYTES = 64 * 1024;

struct Range { uintptr_t lo, hi; };
constexpr int MAX_RANGES = 64; // libkodi.so loads after the system libs, so it is near the end
Range g_ranges[MAX_RANGES];
bool g_rangeIsKodi[MAX_RANGES] = {};
int g_rangeCount = 0;
std::atomic<int64_t> g_heartbeatMs{0};
std::atomic<pid_t> g_appTid{0};
uintptr_t g_stackLo = 0, g_stackHi = 0;
volatile uintptr_t g_addrs[MAX_ADDRS];
volatile int g_addrCount = 0;
volatile uintptr_t g_kodiAddrs[MAX_KODI_ADDRS];
volatile int g_kodiAddrCount = 0;
std::atomic<bool> g_captured{false};
std::atomic<bool> g_started{false};
std::atomic<bool> g_stop{false};
std::thread* g_watch = nullptr; // never a static std::thread: a joinable one at exit() = std::terminate
static_assert(std::atomic<bool>::is_always_lock_free, "signal handler needs a lock-free flag");

int64_t NowMs()
{
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Index of the range holding a, or -1.
int FindRange(uintptr_t a)
{
  for (int i = 0; i < g_rangeCount; i++)
    if (a >= g_ranges[i].lo && a < g_ranges[i].hi)
      return i;
  return -1;
}

int CollectRanges(struct dl_phdr_info* info, size_t, void*)
{
  const char* name = info->dlpi_name ? info->dlpi_name : "";
  if (!strstr(name, "libkodi.so") && !strstr(name, "libc.so") && !strstr(name, "libc++") &&
      !strstr(name, "libEGL") && !strstr(name, "libGLES") && !strstr(name, "libandroid") &&
      !strstr(name, "libpython") && !strstr(name, "libutils") && !strstr(name, "libbinder") &&
      !strstr(name, "libgui") && !strstr(name, "libsqlite"))
    return 0;
  for (int i = 0; i < info->dlpi_phnum && g_rangeCount < MAX_RANGES; i++)
  {
    const auto& ph = info->dlpi_phdr[i];
    if (ph.p_type == PT_LOAD && (ph.p_flags & PF_X))
    {
      g_rangeIsKodi[g_rangeCount] = strstr(name, "libkodi.so") != nullptr;
      g_ranges[g_rangeCount++] = {info->dlpi_addr + ph.p_vaddr, info->dlpi_addr + ph.p_vaddr + ph.p_memsz};
    }
  }
  return 0;
}

void Handler(int, siginfo_t*, void* uctx)
{
  const auto* uc = static_cast<ucontext_t*>(uctx);
  int n = 0;
#if defined(__aarch64__)
  g_addrs[n++] = uc->uc_mcontext.pc;
  g_addrs[n++] = uc->uc_mcontext.regs[30]; // x30 = link register
  uintptr_t sp = uc->uc_mcontext.sp;
#elif defined(__arm__)
  g_addrs[n++] = uc->uc_mcontext.arm_pc;
  g_addrs[n++] = uc->uc_mcontext.arm_lr;
  uintptr_t sp = uc->uc_mcontext.arm_sp;
#else
  uintptr_t sp = 0; // no register capture on this ABI; stack scan is skipped
#endif
  int k = 0;
  uintptr_t end = g_stackHi;
  if (sp >= g_stackLo && sp < g_stackHi)
  {
    if (end - sp > MAX_SCAN_BYTES)
      end = sp + MAX_SCAN_BYTES;
    for (uintptr_t p = sp; p + sizeof(uintptr_t) <= end && (n < MAX_ADDRS || k < MAX_KODI_ADDRS);
         p += sizeof(uintptr_t))
    {
      const uintptr_t v = *reinterpret_cast<const uintptr_t*>(p);
      const int r = FindRange(v);
      if (r < 0)
        continue;
      if (n < MAX_ADDRS)
        g_addrs[n++] = v;
      if (g_rangeIsKodi[r] && k < MAX_KODI_ADDRS)
        g_kodiAddrs[k++] = v;
    }
  }
  g_addrCount = n;
  g_kodiAddrCount = k;
  g_captured = true;
}

std::string Describe(uintptr_t a)
{
  Dl_info info;
  if (dladdr(reinterpret_cast<void*>(a), &info) && info.dli_fname)
  {
    const char* base = strrchr(info.dli_fname, '/');
    return StringUtils::Format("{}+{:#x}", base ? base + 1 : info.dli_fname,
                               a - reinterpret_cast<uintptr_t>(info.dli_fbase));
  }
  return StringUtils::Format("{:#x}", a);
}

void Watch()
{
  const int sig = SIGRTMIN + 10;
  struct sigaction sa = {};
  sa.sa_sigaction = Handler;
  sa.sa_flags = SA_SIGINFO | SA_RESTART;
  const int rc = sigaction(sig, &sa, nullptr);
  int kodiRanges = 0;
  for (int i = 0; i < g_rangeCount; i++)
    kodiRanges += g_rangeIsKodi[i] ? 1 : 0;
  CLog::Log(LOGINFO,
            "StallWatch: armed (signal {}, sigaction {}, {} code ranges, {} libkodi.so, stack {:#x}-{:#x})",
            sig, rc, g_rangeCount, kodiRanges, g_stackLo, g_stackHi);
  int64_t stallStart = 0, lastReport = 0;
  while (!g_stop)
  {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (g_stop)
      break;
    const int64_t now = NowMs(), beat = g_heartbeatMs.load();
    if (beat == 0 || g_appTid == 0)
      continue;
    if (now - beat < STALL_MS)
    {
      if (stallStart)
        CLog::Log(LOGWARNING, "StallWatch: main loop recovered after {} ms", now - stallStart);
      stallStart = 0;
      continue;
    }
    if (!stallStart)
      stallStart = beat;
    if (lastReport && now - lastReport < REPORT_EVERY_MS)
      continue;
    lastReport = now;
    g_captured = false;
    syscall(SYS_tgkill, getpid(), g_appTid.load(), sig);
    for (int i = 0; i < 50 && !g_captured; i++)
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (!g_captured)
    {
      CLog::Log(LOGWARNING, "StallWatch: main loop stalled {} ms, no sample", now - stallStart);
      continue;
    }
    std::string trace;
    for (int i = 0; i < g_addrCount; i++)
      trace += (i ? " " : "") + Describe(g_addrs[i]);
    trace += " | kodi:";
    for (int i = 0; i < g_kodiAddrCount; i++)
      trace += " " + Describe(g_kodiAddrs[i]);
    CLog::Log(LOGWARNING, "StallWatch: main loop stalled {} ms: {}", now - stallStart, trace);
  }
}

// Called from the main loop (CXBMCApp::ProcessSlow, every 500 ms).
void Beat()
{
  if (!g_started.exchange(true))
  {
    g_appTid = gettid();
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) == 0)
    {
      void* addr = nullptr;
      size_t size = 0;
      pthread_attr_getstack(&attr, &addr, &size);
      g_stackLo = reinterpret_cast<uintptr_t>(addr);
      g_stackHi = g_stackLo + size;
      pthread_attr_destroy(&attr);
    }
    dl_iterate_phdr(CollectRanges, nullptr);
    g_watch = new std::thread(Watch);
  }
  g_heartbeatMs = NowMs();
}

// Called from run() after the main loop ended, before logging is torn down (Watch logs).
void Stop()
{
  g_stop = true;
  if (g_watch && g_watch->joinable())
    g_watch->join();
  delete g_watch;
  g_watch = nullptr;
}
} // namespace stallwatch

void CXBMCApp::PrepareMemoryForPlayback()
{
  if (!CServiceBroker::GetAppMessenger() || !CServiceBroker::GetAppMessenger()->IsProcessThread())
    return;
  CGUIComponent* gui = CServiceBroker::GetGUI();
  if (!gui)
    return;
  // LOCAL PATCH (megarushing): idle warm plugin interpreters (~20 MB each) do not help playback
  CScriptInvocationManager::GetInstance().ReleaseIdlePooledInvokers("before playback");
  const long avail = ReadProcKb("/proc/meminfo", "MemAvailable");
  if (avail < 0 || avail >= GUARD_PREPLAY_UNLOAD_AVAIL_KB)
    return;
  const long rss = ReadProcKb("/proc/self/status", "VmRSS");
  const int unloaded = gui->GetWindowManager().UnloadHiddenKeptWindows();
  gui->GetLargeTextureManager().CleanupUnusedImages(true);
  gui->GetTextureManager().FreeUnusedTextures(0);
  using MalloptFn = int (*)(int, int);
  static const auto mallopt_fn = reinterpret_cast<MalloptFn>(dlsym(RTLD_DEFAULT, "mallopt"));
  if (mallopt_fn)
    mallopt_fn(GUARD_M_PURGE, 0);
  g_memoryGuard.unloadedThisPlayback = false; // the fullscreen pass still unloads the menu behind
  CLog::Log(LOGWARNING, "MemoryGuard: before playback avail={}MB, unloaded {} hidden windows, rss {}->{}MB",
            avail / 1024, unloaded, rss / 1024, ReadProcKb("/proc/self/status", "VmRSS") / 1024);
}

void CXBMCApp::ProcessSlow()
{
  if ((m_playback_state & PLAYBACK_STATE_PLAYING) && !m_mediaSessionUpdated &&
      m_mediaSession->isActive())
    UpdateSessionState();

  stallwatch::Beat(); // LOCAL PATCH (megarushing)
  MemoryGuardProcess((m_playback_state & PLAYBACK_STATE_PLAYING) &&
                     (m_playback_state & PLAYBACK_STATE_VIDEO)); // LOCAL PATCH (megarushing)
}

std::vector<androidPackage> CXBMCApp::GetApplications() const
{
  std::unique_lock lock(m_applicationsMutex);
  if (m_applications.empty())
  {
    CJNIList<CJNIApplicationInfo> packageList =
        GetPackageManager().getInstalledApplications(CJNIPackageManager::GET_ACTIVITIES);
    int numPackages = packageList.size();
    for (int i = 0; i < numPackages; i++)
    {
      CJNIIntent intent =
          GetPackageManager().getLaunchIntentForPackage(packageList.get(i).packageName);
      if (!intent)
        intent =
            GetPackageManager().getLeanbackLaunchIntentForPackage(packageList.get(i).packageName);
      if (!intent)
        continue;

      androidPackage newPackage;
      newPackage.packageName = packageList.get(i).packageName;
      newPackage.packageLabel =
          GetPackageManager().getApplicationLabel(packageList.get(i)).toString();
      newPackage.icon = packageList.get(i).icon;
      m_applications.emplace_back(newPackage);
    }
  }

  return m_applications;
}

// Note intent, dataType, dataURI, action, category, flags, extras, className all default to ""
bool CXBMCApp::StartActivity(const std::string& package,
                             const std::string& intent,
                             const std::string& dataType,
                             const std::string& dataURI,
                             const std::string& flags,
                             const std::string& extras,
                             const std::string& action,
                             const std::string& category,
                             const std::string& className)
{
  CLog::LogF(LOGDEBUG, "package: {}", package);
  CLog::LogF(LOGDEBUG, "intent: {}", intent);
  CLog::LogF(LOGDEBUG, "dataType: {}", dataType);
  CLog::LogF(LOGDEBUG, "dataURI: {}", dataURI);
  CLog::LogF(LOGDEBUG, "flags: {}", flags);
  CLog::LogF(LOGDEBUG, "extras: {}", extras);
  CLog::LogF(LOGDEBUG, "action: {}", action);
  CLog::LogF(LOGDEBUG, "category: {}", category);
  CLog::LogF(LOGDEBUG, "className: {}", className);

  CJNIIntent newIntent = intent.empty() ?
    GetPackageManager().getLaunchIntentForPackage(package) :
    CJNIIntent(intent);

  if (intent.empty() && GetPackageManager().hasSystemFeature(CJNIPackageManager::FEATURE_LEANBACK))
  {
    CJNIIntent leanbackIntent = GetPackageManager().getLeanbackLaunchIntentForPackage(package);
    if (leanbackIntent)
      newIntent = leanbackIntent;
  }

  if (!newIntent)
    return false;

  if (!dataURI.empty())
  {
    CJNIURI jniURI = CJNIURI::parse(dataURI);

    if (!jniURI)
      return false;

    // decoded path or null if this is not a hierarchical URI
    const std::string pathname = jniURI.getPath();

    if (!pathname.empty() && StringUtils::StartsWith(pathname, "/storage/"))
    {
      // generate a content URI
      std::string authority{CCompileInfo::GetPackage()};
      authority.append(".fileprovider");
      jniURI = CJNIFileProvider::getUriForFile(CXBMCApp::Get(), authority, CJNIFile(pathname));

      CLog::LogF(LOGINFO, "Share using FileProvider: {}", jniURI.toString());

      // grant temporary permission to external app
      CJNIContext::grantUriPermission(package, jniURI, CJNIIntent::FLAG_GRANT_READ_URI_PERMISSION);
    }

    newIntent.setDataAndType(jniURI, dataType);
  }

  if (!action.empty())
    newIntent.setAction(action);

  if (!category.empty())
    newIntent.addCategory(category);

  if (!flags.empty())
  {
    try
    {
      newIntent.setFlags(std::stoi(flags));
    }
    catch (const std::exception& e)
    {
      CLog::LogF(LOGDEBUG, "Invalid flags given, ignore them");
    }
  }

  if (!extras.empty())
  {
    CVariant doc;
    CJSONVariantParser::Parse(extras, doc);
    if (!doc.isArray())
    {
      CLog::LogF(LOGDEBUG, "Invalid intent extras format: Needs to be an array");
      return false;
    }

    for (auto it = doc.begin_array(); it != doc.end_array(); ++it)
    {
      CVariant& e = *it;
      if (!e.isObject() || !e.isMember("type") || !e.isMember("key") || !e.isMember("value"))
      {
        CLog::LogF(LOGDEBUG, "Invalid intent extras value format");
        continue;
      }

      if (e["type"] == "string")
      {
        newIntent.putExtra(e["key"].asString(), e["value"].asString());
        CLog::LogF(LOGDEBUG, "Putting extra key: {}, string value: {}", e["key"].asString(),
                   e["value"].asString());
      }
      else if (e["type"] == "boolean")
      {
        newIntent.putExtra(e["key"].asString(), e["value"].asBoolean());
        CLog::LogF(LOGDEBUG, "Putting extra key: {}, boolean value: {}", e["key"].asString(),
                   e["value"].asBoolean());
      }
      else if (e["type"] == "int")
      {
        newIntent.putExtra(e["key"].asString(), e["value"].asInteger32());
        CLog::LogF(LOGDEBUG, "Putting extra key: {}, int value: {}", e["key"].asString(),
                   e["value"].asInteger32());
      }
      else if (e["type"] == "long")
      {
        newIntent.putExtra(e["key"].asString(), e["value"].asInteger());
        CLog::LogF(LOGDEBUG, "Putting extra key: {}, long value: {}", e["key"].asString(),
                   e["value"].asInteger());
      }
      else
        CLog::LogF(LOGDEBUG, "Intent extras data type ({}) not implemented", e["type"].asString());
    }
  }

  newIntent.setPackage(package);
  if (!className.empty())
    newIntent.setClassName(package, className);

  startActivity(newIntent);
  if (xbmc_jnienv()->ExceptionCheck())
  {
    CLog::LogF(LOGERROR, "ExceptionOccurred launching {}", package);
    xbmc_jnienv()->ExceptionDescribe();
    xbmc_jnienv()->ExceptionClear();
    return false;
  }

  return true;
}

int CXBMCApp::GetBatteryLevel() const
{
  return m_batteryLevel;
}

// Used in Application.cpp to figure out volume steps
int CXBMCApp::GetMaxSystemVolume()
{
  JNIEnv* env = xbmc_jnienv();
  static int maxVolume = -1;
  if (maxVolume == -1)
  {
    maxVolume = GetMaxSystemVolume(env);
  }
  //android_printf("CXBMCApp::GetMaxSystemVolume: %i",maxVolume);
  return maxVolume;
}

int CXBMCApp::GetMaxSystemVolume(JNIEnv *env)
{
  CJNIAudioManager audioManager(getSystemService(CJNIContext::AUDIO_SERVICE));
  if (audioManager)
    return audioManager.getStreamMaxVolume();
  android_printf("CXBMCApp::SetSystemVolume: Could not get Audio Manager");
  return 0;
}

float CXBMCApp::GetSystemVolume()
{
  CJNIAudioManager audioManager(getSystemService(CJNIContext::AUDIO_SERVICE));
  if (audioManager)
    return (float)audioManager.getStreamVolume() / GetMaxSystemVolume();
  else
  {
    android_printf("CXBMCApp::GetSystemVolume: Could not get Audio Manager");
    return 0;
  }
}

void CXBMCApp::SetSystemVolume(float percent)
{
  CJNIAudioManager audioManager(getSystemService(CJNIContext::AUDIO_SERVICE));
  int maxVolume = (int)(GetMaxSystemVolume() * percent);
  if (audioManager)
    audioManager.setStreamVolume(maxVolume);
  else
    android_printf("CXBMCApp::SetSystemVolume: Could not get Audio Manager");
}

void CXBMCApp::onReceive(CJNIIntent intent)
{
  std::string action = intent.getAction();
  android_printf("CXBMCApp::onReceive - Got intent. Action: %s", action.c_str());

  // Most actions can be processed only after the app is fully initialized,
  // but some actions should be processed even during initialization phase.
  if (!g_application.IsInitialized() && action != CJNIAudioManager::ACTION_HDMI_AUDIO_PLUG)
  {
    android_printf("CXBMCApp::onReceive - ignoring action %s during app initialization phase",
                   action.c_str());
    return;
  }

  if (action == CJNIIntent::ACTION_BATTERY_CHANGED)
    m_batteryLevel = intent.getIntExtra("level", -1);
  else if (action == CJNIIntent::ACTION_DREAMING_STOPPED)
  {
    if (HasFocus())
    {
      auto& components = CServiceBroker::GetAppComponents();
      const auto appPower = components.GetComponent<CApplicationPowerHandling>();
      appPower->WakeUpScreenSaverAndDPMS();
    }
  }
  else if (action == CJNIIntent::ACTION_HEADSET_PLUG ||
           action == "android.bluetooth.a2dp.profile.action.CONNECTION_STATE_CHANGED")
  {
    bool newstate = m_headsetPlugged;
    if (action == CJNIIntent::ACTION_HEADSET_PLUG)
    {
      newstate = (intent.getIntExtra("state", 0) != 0);

      // If unplugged headset and playing content then pause or stop playback
      if (!newstate && (m_playback_state & PLAYBACK_STATE_PLAYING))
      {
        const auto& components = CServiceBroker::GetAppComponents();
        const auto appPlayer = components.GetComponent<CApplicationPlayer>();
        if (appPlayer->CanPause())
        {
          CServiceBroker::GetAppMessenger()->PostMsg(TMSG_GUI_ACTION, WINDOW_INVALID, -1,
                                                     static_cast<void*>(new CAction(ACTION_PAUSE)));
        }
        else
        {
          CServiceBroker::GetAppMessenger()->PostMsg(TMSG_GUI_ACTION, WINDOW_INVALID, -1,
                                                     static_cast<void*>(new CAction(ACTION_STOP)));
        }
      }
    }
    else if (action == "android.bluetooth.a2dp.profile.action.CONNECTION_STATE_CHANGED")
      newstate = (intent.getIntExtra("android.bluetooth.profile.extra.STATE", 0) == 2 /* STATE_CONNECTED */);

    if (newstate != m_headsetPlugged)
    {
      m_headsetPlugged = newstate;
      IAE *iae = CServiceBroker::GetActiveAE();
      if (iae)
        iae->DeviceChange();
    }
  }
  else if (action == CJNIAudioManager::ACTION_HDMI_AUDIO_PLUG)
  {
    m_hdmiPlugged = (intent.getIntExtra(CJNIAudioManager::EXTRA_AUDIO_PLUG_STATE, 0) != 0);
    android_printf("-- HDMI is plugged in: %s", m_hdmiPlugged ? "yes" : "no");
    if (g_application.IsInitialized())
    {
      CWinSystemBase* winSystem = CServiceBroker::GetWinSystem();
      if (winSystem && dynamic_cast<CWinSystemAndroid*>(winSystem))
        dynamic_cast<CWinSystemAndroid*>(winSystem)->SetHdmiState(m_hdmiPlugged);
    }
    if (m_hdmiPlugged && m_aeReset)
    {
      android_printf("CXBMCApp::onReceive: Reset audio engine");
      if (IAE* ae = CServiceBroker::GetActiveAE())
        ae->DeviceChange();
      m_aeReset = false;
    }
    if (m_hdmiPlugged && m_wakeUp)
    {
      OnWakeup();
      m_wakeUp = false;
    }
  }
  else if (action == CJNIIntent::ACTION_SCREEN_ON)
  {
    // Sent when the device wakes up and becomes interactive.
    //
    // For historical reasons, the name of this broadcast action refers to the power state of the
    // screen but it is actually sent in response to changes in the overall interactive state of
    // the device.
    CLog::Log(LOGINFO, "Got device wakeup intent");
    if (m_hdmiPlugged)
      OnWakeup();
    else
      // wake-up sequence continues in ACTION_HDMI_AUDIO_PLUG intent
      m_wakeUp = true;
  }
  else if (action == CJNIIntent::ACTION_SCREEN_OFF)
  {
    // Sent when the device goes to sleep and becomes non-interactive.
    //
    // For historical reasons, the name of this broadcast action refers to the power state of the
    // screen but it is actually sent in response to changes in the overall interactive state of
    // the device.
    CLog::Log(LOGINFO, "Got device sleep intent");
    OnSleep();
  }
  else if (action == CJNIIntent::ACTION_MEDIA_BUTTON)
  {
    if (m_playback_state == PLAYBACK_STATE_STOPPED)
    {
      CLog::Log(LOGINFO, "Ignore MEDIA_BUTTON intent: no media playing");
      return;
    }
    CJNIKeyEvent keyevt = (CJNIKeyEvent)intent.getParcelableExtra(CJNIIntent::EXTRA_KEY_EVENT);

    int keycode = keyevt.getKeyCode();
    bool up = (keyevt.getAction() == CJNIKeyEvent::ACTION_UP);

    CLog::Log(LOGINFO, "Got MEDIA_BUTTON intent: {}, up:{}", keycode, up ? "true" : "false");
    if (keycode == CJNIKeyEvent::KEYCODE_MEDIA_RECORD)
      CAndroidKey::XBMC_Key(keycode, XBMCK_RECORD, 0, 0, up);
    else if (keycode == CJNIKeyEvent::KEYCODE_MEDIA_EJECT)
      CAndroidKey::XBMC_Key(keycode, XBMCK_EJECT, 0, 0, up);
    else if (keycode == CJNIKeyEvent::KEYCODE_MEDIA_FAST_FORWARD)
      CAndroidKey::XBMC_Key(keycode, XBMCK_MEDIA_FASTFORWARD, 0, 0, up);
    else if (keycode == CJNIKeyEvent::KEYCODE_MEDIA_NEXT)
      CAndroidKey::XBMC_Key(keycode, XBMCK_MEDIA_NEXT_TRACK, 0, 0, up);
    else if (keycode == CJNIKeyEvent::KEYCODE_MEDIA_PAUSE)
      CAndroidKey::XBMC_Key(keycode, XBMCK_MEDIA_PLAY_PAUSE, 0, 0, up);
    else if (keycode == CJNIKeyEvent::KEYCODE_MEDIA_PLAY)
      CAndroidKey::XBMC_Key(keycode, XBMCK_MEDIA_PLAY_PAUSE, 0, 0, up);
    else if (keycode == CJNIKeyEvent::KEYCODE_MEDIA_PLAY_PAUSE)
      CAndroidKey::XBMC_Key(keycode, XBMCK_MEDIA_PLAY_PAUSE, 0, 0, up);
    else if (keycode == CJNIKeyEvent::KEYCODE_MEDIA_PREVIOUS)
      CAndroidKey::XBMC_Key(keycode, XBMCK_MEDIA_PREV_TRACK, 0, 0, up);
    else if (keycode == CJNIKeyEvent::KEYCODE_MEDIA_REWIND)
      CAndroidKey::XBMC_Key(keycode, XBMCK_MEDIA_REWIND, 0, 0, up);
    else if (keycode == CJNIKeyEvent::KEYCODE_MEDIA_STOP)
      CAndroidKey::XBMC_Key(keycode, XBMCK_MEDIA_STOP, 0, 0, up);
  }
}

void CXBMCApp::OnSleep()
{
  CLog::Log(LOGDEBUG, "CXBMCApp::OnSleep");
  IPowerSyscall* syscall = CServiceBroker::GetPowerManager().GetPowerSyscall();
  if (syscall)
    static_cast<CAndroidPowerSyscall*>(syscall)->SetSuspended();
}

void CXBMCApp::OnWakeup()
{
  CLog::Log(LOGDEBUG, "CXBMCApp::OnWakeup");
  IPowerSyscall* syscall = CServiceBroker::GetPowerManager().GetPowerSyscall();
  if (syscall)
    static_cast<CAndroidPowerSyscall*>(syscall)->SetResumed();

  if (HasFocus())
  {
    auto& components = CServiceBroker::GetAppComponents();
    const auto appPower = components.GetComponent<CApplicationPowerHandling>();
    appPower->WakeUpScreenSaverAndDPMS();
  }
}

void CXBMCApp::onNewIntent(CJNIIntent intent)
{
  // LOCAL PATCH (megarushing): an intent can arrive while Kodi's native side is not up (starting or
  // already shut down). CLog then dereferences a null logger: SIGSEGV fault addr 0x14 in
  // CLog::FormatAndLogInternal <- onNewIntent (bedroom Shield 2026-10-14 16:35). Same guard as onReceive.
  if (!CServiceBroker::IsLoggingUp())
  {
    android_printf("CXBMCApp::onNewIntent - Kodi not initialized, intent ignored");
    return;
  }
  if (!intent)
  {
    CLog::Log(LOGINFO, "CXBMCApp::onNewIntent - Got invalid intent.");
    return;
  }

  std::string action = intent.getAction();
  CLog::Log(LOGDEBUG, "CXBMCApp::onNewIntent - Got intent. Action: {}", action);
  std::string targetFile = GetFilenameFromIntent(intent);
  {
    // LOCAL PATCH (megarushing): with a skin Startup.xml (Arctic Fuse) Kodi stays "initializing" until that
    // window closes, a few seconds after the intent arrives. Dropping it here meant a click on an Android TV
    // home-row card only opened Home (bedroom Shield 2026-10-26). Hold it; ReplayHeldIntent() runs it at
    // GUI_MSG_UI_READY. Checked under the lock so an intent cannot slip in after the replay.
    std::unique_lock<CCriticalSection> lock(m_heldIntentMutex);
    if (!g_application.IsInitialized())
    {
      if (targetFile.empty() ||
          (action != CJNIIntent::ACTION_VIEW && action != CJNIIntent::ACTION_GET_CONTENT))
        return;
      CLog::Log(LOGINFO, "CXBMCApp::onNewIntent - Kodi still starting, holding intent until UI ready: {}",
                CURL::GetRedacted(targetFile));
      m_heldIntentAction = action;
      m_heldIntentFile = targetFile;
      return;
    }
  }
  HandleIntent(action, targetFile);
}

void CXBMCApp::ReplayHeldIntent()
{
  std::string action, targetFile;
  {
    std::unique_lock<CCriticalSection> lock(m_heldIntentMutex);
    action.swap(m_heldIntentAction);
    targetFile.swap(m_heldIntentFile);
  }
  if (targetFile.empty())
    return;
  CLog::Log(LOGINFO, "CXBMCApp::ReplayHeldIntent - {}", CURL::GetRedacted(targetFile));
  HandleIntent(action, targetFile);
}

void CXBMCApp::HandleIntent(const std::string& action, const std::string& targetFile)
{
  if (!targetFile.empty() &&
      (action == CJNIIntent::ACTION_VIEW || action == CJNIIntent::ACTION_GET_CONTENT))
  {
    CLog::Log(LOGDEBUG, "-- targetFile: {}", targetFile);

    CURL targeturl(targetFile);
    std::string value;
    if (action == CJNIIntent::ACTION_GET_CONTENT ||
        (targeturl.GetOption("showinfo", value) && value == "true"))
    {
      if (targeturl.IsProtocol("videodb")
          || (targeturl.IsProtocol("special") && targetFile.find("playlists/video") != std::string::npos)
          || (targeturl.IsProtocol("special") && targetFile.find("playlists/mixed") != std::string::npos)
          )
      {
        std::vector<std::string> params;
        params.push_back(targeturl.Get());
        params.emplace_back("return");
        CServiceBroker::GetAppMessenger()->PostMsg(TMSG_GUI_ACTIVATE_WINDOW, WINDOW_VIDEO_NAV, 0,
                                                   nullptr, "", params);
      }
      else if (targeturl.IsProtocol("musicdb")
               || (targeturl.IsProtocol("special") && targetFile.find("playlists/music") != std::string::npos))
      {
        std::vector<std::string> params;
        params.push_back(targeturl.Get());
        params.emplace_back("return");
        CServiceBroker::GetAppMessenger()->PostMsg(TMSG_GUI_ACTIVATE_WINDOW, WINDOW_MUSIC_NAV, 0,
                                                   nullptr, "", params);
      }
    }
    else
    {
      if (KODI::PLAYLIST::CPlayListFactory::IsPlaylist(targeturl))
      {
        auto item = std::make_unique<CFileItem>(targetFile, false);

        std::string mimeType = CMime::GetMimeType(*item);
        if (!mimeType.empty())
        {
          item->SetMimeType(mimeType);
        }

        auto list = std::make_unique<CFileItemList>();

        std::unique_ptr<KODI::PLAYLIST::CPlayList> playlist(
            KODI::PLAYLIST::CPlayListFactory::Create(*item));

        if (playlist && playlist->Load(item->GetPath()))
        {
          for (int i = 0; i < playlist->size(); i++)
          {
            list->Add((*playlist)[i]);
          }
        }
        else
        {
          // Fallback: If playlist parsing fails, append the original item
          // to prevent sending an empty list to TMSG_MEDIA_PLAY
          list->Add(std::make_shared<CFileItem>(*item));
        }

        CServiceBroker::GetAppMessenger()->PostMsg(TMSG_MEDIA_PLAY, -1, -1,
                                                   static_cast<void*>(list.release()));
      }
      else
      {
        CFileItem* item = new CFileItem(targetFile, false);
        if (IsVideoDb(*item))
        {
          *(item->GetVideoInfoTag()) = XFILE::CVideoDatabaseFile::GetVideoTag(item->GetURL());
          item->SetPath(item->GetVideoInfoTag()->m_strFileNameAndPath);
        }

        CServiceBroker::GetAppMessenger()->PostMsg(TMSG_MEDIA_PLAY, 0, 0, static_cast<void*>(item));
      }
    }
  }
  else if (action == ACTION_XBMC_RESUME)
  {
    if (m_playback_state != PLAYBACK_STATE_STOPPED)
    {
      if (m_playback_state & PLAYBACK_STATE_VIDEO)
        RequestVisibleBehind(true);
      if (!(m_playback_state & PLAYBACK_STATE_PLAYING))
        CServiceBroker::GetAppMessenger()->SendMsg(TMSG_GUI_ACTION, WINDOW_INVALID, -1,
                                                   static_cast<void*>(new CAction(ACTION_PAUSE)));
    }
  }
}

void CXBMCApp::onActivityResult(int requestCode, int resultCode, CJNIIntent resultData)
{
}

void CXBMCApp::onVisibleBehindCanceled()
{
  CLog::Log(LOGDEBUG, "Visible Behind Cancelled");
  m_hasReqVisible = false;

  // Pressing the pause button calls OnStop() (cf. https://code.google.com/p/android/issues/detail?id=186469)
  if ((m_playback_state & PLAYBACK_STATE_PLAYING))
  {
    if (m_playback_state & PLAYBACK_STATE_CANNOT_PAUSE)
      CServiceBroker::GetAppMessenger()->PostMsg(TMSG_GUI_ACTION, WINDOW_INVALID, -1,
                                                 static_cast<void*>(new CAction(ACTION_STOP)));
    else if (m_playback_state & PLAYBACK_STATE_VIDEO)
      CServiceBroker::GetAppMessenger()->PostMsg(TMSG_GUI_ACTION, WINDOW_INVALID, -1,
                                                 static_cast<void*>(new CAction(ACTION_PAUSE)));
  }
}

void CXBMCApp::onVolumeChanged(int volume)
{
  // don't do anything. User wants to use kodi's internal volume freely while
  // using the external volume to change it relatively
  // See: https://forum.kodi.tv/showthread.php?tid=350764
}

void CXBMCApp::onAudioFocusChange(int focusChange)
{
  android_printf("Audio Focus changed: %d", focusChange);
  if (focusChange == CJNIAudioManager::AUDIOFOCUS_LOSS)
  {
    if ((m_playback_state & PLAYBACK_STATE_PLAYING))
    {
      if (m_playback_state & PLAYBACK_STATE_CANNOT_PAUSE)
        CServiceBroker::GetAppMessenger()->SendMsg(TMSG_GUI_ACTION, WINDOW_INVALID, -1,
                                                   static_cast<void*>(new CAction(ACTION_STOP)));
      else
        CServiceBroker::GetAppMessenger()->SendMsg(TMSG_GUI_ACTION, WINDOW_INVALID, -1,
                                                   static_cast<void*>(new CAction(ACTION_PAUSE)));
    }
  }
}

void CXBMCApp::InitFrameCallback(CVideoSyncAndroid* syncImpl)
{
  m_syncImpl = syncImpl;
}

void CXBMCApp::DeinitFrameCallback()
{
  m_syncImpl = nullptr;
}

void CXBMCApp::doFrame(int64_t frameTimeNanos)
{
  if (m_syncImpl)
    m_syncImpl->FrameCallback(frameTimeNanos);

  // Calculate the time, when next surface buffer should be rendered
  m_frameTimeNanos = frameTimeNanos;

  m_vsyncEvent.Set();
}

int64_t CXBMCApp::GetNextFrameTime() const
{
  if (m_refreshRate > 0.0001f)
    return m_frameTimeNanos + static_cast<int64_t>(1500000000ll / m_refreshRate);
  else
    return m_frameTimeNanos;
}

float CXBMCApp::GetFrameLatencyMs() const
{
  return (CurrentHostCounter() - m_frameTimeNanos) * 0.000001;
}

bool CXBMCApp::WaitVSync(unsigned int milliSeconds)
{
  return m_vsyncEvent.Wait(std::chrono::milliseconds(milliSeconds));
}

void CXBMCApp::SetupEnv()
{
  setenv("KODI_ANDROID_SYSTEM_LIBS", CJNISystem::getProperty("java.library.path").c_str(), 0);
  setenv("KODI_ANDROID_LIBS", getApplicationInfo().nativeLibraryDir.c_str(), 0);
  setenv("KODI_ANDROID_APK", getPackageResourcePath().c_str(), 0);

  std::string appName = CCompileInfo::GetAppName();
  StringUtils::ToLower(appName);
  std::string className = CCompileInfo::GetPackage();

  std::string cacheDir = getFilesDir().getAbsolutePath();
  std::string xbmcTemp = CJNISystem::getProperty("xbmc.temp", "");
  if (!xbmcTemp.empty())
  {
    setenv("KODI_TEMP", xbmcTemp.c_str(), 0);
  }

  std::string xbmcHome = CJNISystem::getProperty("xbmc.home", "");
  if (xbmcHome.empty())
  {
    setenv("KODI_BIN_HOME", (cacheDir + "/apk/assets").c_str(), 0);
    setenv("KODI_HOME", (cacheDir + "/apk/assets").c_str(), 0);
  }
  else
  {
    setenv("KODI_BIN_HOME", (xbmcHome + "/assets").c_str(), 0);
    setenv("KODI_HOME", (xbmcHome + "/assets").c_str(), 0);
  }
  setenv("KODI_BINADDON_PATH", (cacheDir + "/lib").c_str(), 0);

  std::string externalDir = CJNISystem::getProperty("xbmc.data", "");
  if (externalDir.empty())
  {
    CJNIFile androidPath = getExternalFilesDir("");
    if (!androidPath)
      androidPath = getDir(className, 1);

    if (androidPath)
      externalDir = androidPath.getAbsolutePath();
  }

  if (!externalDir.empty())
    setenv("HOME", externalDir.c_str(), 0);
  else
    setenv("HOME", getenv("KODI_TEMP"), 0);

  std::string pythonPath;
  if (xbmcHome.empty())
    pythonPath = cacheDir + "/apk/assets/python" + CCompileInfo::GetPythonVersion();
  else
    pythonPath = xbmcHome + "/assets/python" + CCompileInfo::GetPythonVersion();

  setenv("PYTHONHOME", pythonPath.c_str(), 1);
  setenv("PYTHONPATH", "", 1);
  setenv("PYTHONOPTIMIZE", "", 1);
  setenv("PYTHONNOUSERSITE", "1", 1);
}

std::string CXBMCApp::GetFilenameFromIntent(const CJNIIntent &intent)
{
    std::string ret;
    if (!intent)
      return ret;
    CJNIURI data = intent.getData();
    if (!data)
      return ret;
    std::string scheme = data.getScheme();
    StringUtils::ToLower(scheme);
    if (scheme == "content")
    {
      std::vector<std::string> filePathColumn;
      filePathColumn.push_back(CJNIMediaStoreMediaColumns::DATA);
      CJNICursor cursor = getContentResolver().query(data, filePathColumn, std::string(), std::vector<std::string>(), std::string());
      if(cursor.moveToFirst())
      {
        int columnIndex = cursor.getColumnIndex(filePathColumn[0]);
        ret = cursor.getString(columnIndex);
      }
      cursor.close();
    }
    else if(scheme == "file")
      ret = data.getPath();
    else
      ret = data.toString();
  return ret;
}

std::shared_ptr<CNativeWindow> CXBMCApp::GetNativeWindow(int timeout) const
{
  if (!m_window)
    m_mainView->waitForSurface(timeout);

  return m_window;
}

// The map must contain keys "id" and "color", both are integers
void CXBMCApp::SetViewBackgroundColorCallback(void* mapVariant)
{
  CVariant* mapV = static_cast<CVariant*>(mapVariant);
  int viewId = (*mapV)["id"].asInteger();
  int color = (*mapV)["color"].asInteger();

  delete mapV;

  CJNIView view = findViewById(viewId);
  if (view)
  {
    view.setBackgroundColor(color);
  }
}

void CXBMCApp::SetVideoLayoutBackgroundColor(const int color)
{
  CJNIResources resources = CJNIContext::getResources();
  if (resources)
  {
    int id = resources.getIdentifier("VideoLayout", "id", CJNIContext::getPackageName());
    if (id > 0)
    {
      // this object is deallocated in the callback
      CVariant* msg = new CVariant(CVariant::VariantTypeObject);
      (*msg)["id"] = id;
      (*msg)["color"] = color;

      runNativeOnUiThread(SetViewBackgroundColorCallback, msg);
    }
  }
}

void CXBMCApp::RegisterInputDeviceCallbacks(IInputDeviceCallbacks* handler)
{
  if (handler != nullptr)
    m_inputDeviceCallbacks = handler;
}

void CXBMCApp::UnregisterInputDeviceCallbacks()
{
  m_inputDeviceCallbacks = nullptr;
}

void CXBMCApp::onInputDeviceAdded(int deviceId)
{
  android_printf("Input device added: %d", deviceId);

  if (m_inputDeviceCallbacks != nullptr)
    m_inputDeviceCallbacks->OnInputDeviceAdded(deviceId);
}

void CXBMCApp::onInputDeviceChanged(int deviceId)
{
  android_printf("Input device changed: %d", deviceId);

  if (m_inputDeviceCallbacks != nullptr)
    m_inputDeviceCallbacks->OnInputDeviceChanged(deviceId);
}

void CXBMCApp::onInputDeviceRemoved(int deviceId)
{
  android_printf("Input device removed: %d", deviceId);

  if (m_inputDeviceCallbacks != nullptr)
    m_inputDeviceCallbacks->OnInputDeviceRemoved(deviceId);
}

void CXBMCApp::RegisterInputDeviceEventHandler(IInputDeviceEventHandler* handler)
{
  if (handler != nullptr)
    m_inputDeviceEventHandler = handler;
}

void CXBMCApp::UnregisterInputDeviceEventHandler()
{
  m_inputDeviceEventHandler = nullptr;
}

bool CXBMCApp::onInputDeviceEvent(const AInputEvent* event)
{
  if (m_inputDeviceEventHandler != nullptr)
    return m_inputDeviceEventHandler->OnInputDeviceEvent(event);

  return false;
}

void CXBMCApp::onDisplayAdded(int displayId)
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
}

void CXBMCApp::onDisplayChanged(int displayId)
{
  // CLog may not be up yet
  android_printf("CXBMCApp::%s: id: %d", __FUNCTION__, displayId);

  if (!g_application.IsInitialized())
    // Display mode has been changed during app startup; we want to reset audio engine on next ACTION_HDMI_AUDIO_PLUG event
    m_aeReset = true;

  // Update display modes
  CWinSystemAndroid* winSystemAndroid = dynamic_cast<CWinSystemAndroid*>(CServiceBroker::GetWinSystem());
  if (winSystemAndroid)
    winSystemAndroid->UpdateDisplayModes();

  m_displayChangeEvent.Set();
  m_inputHandler.setDPI(GetDPI());
  android_printf("CXBMCApp::%s", __FUNCTION__);
}

void CXBMCApp::onDisplayRemoved(int displayId)
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
}

void CXBMCApp::surfaceChanged(CJNISurfaceHolder holder, int format, int width, int height)
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
}

void CXBMCApp::surfaceCreated(CJNISurfaceHolder holder)
{
  android_printf("CXBMCApp::%s", __FUNCTION__);

  m_window = CNativeWindow::CreateFromSurface(holder);
  if (m_window == nullptr)
  {
    android_printf(" => invalid ANativeWindow object");
    return;
  }

  if (!m_firstrun)
    XBMC_SetupDisplay();

  auto& components = CServiceBroker::GetAppComponents();
  const auto appPower = components.GetComponent<CApplicationPowerHandling>();
  appPower->SetRenderGUI(true);
}

void CXBMCApp::surfaceDestroyed(CJNISurfaceHolder holder)
{
  android_printf("CXBMCApp::%s", __FUNCTION__);
  // If we have exited XBMC, it no longer exists.
  auto& components = CServiceBroker::GetAppComponents();
  const auto appPower = components.GetComponent<CApplicationPowerHandling>();
  appPower->SetRenderGUI(false);
  if (!m_exiting)
    XBMC_DestroyDisplay();

  m_window.reset();
}
