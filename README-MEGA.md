# Kodi Mega

Megarushing's personal Kodi fork, for the bedroom NVIDIA Shield (Android 11, 32-bit userspace) and the LG webOS TVs (living room first).
It installs next to the Play Store Kodi and does not replace it.

- Base: upstream branch `Piers` (Kodi 22, merged up to `53c3a12197`, 2026-12-30). Branch: `mega`.
  Upstream updates: `git fetch upstream Piers` + `git merge upstream/Piers`.
- The 21.x line (Omega base, last at `a3974cc749`) is kept as branch `mega21`. On 2026-10-30 every local commit was
  replayed one by one onto Piers (cherry-pick -x, original message kept). A commit that needed porting ends with a
  `Ported to Piers:` line saying what changed; a fix upstream already made is kept as an empty commit saying so.
- Rule: when upstream already fixed the same problem, take upstream's fix and drop ours (Master, 2026-10-30).
- Package: `org.xbmc.kodimega`, launcher label "Kodi Mega". `APP_NAME` stays `Kodi`, so the data folder is still `.kodi`
  (`/sdcard/Android/data/org.xbmc.kodimega/files/.kodi`).
- Not an upstream PR. Every local change is listed below and has a `LOCAL PATCH (megarushing)` comment.

## HTTP cache starvation investigation

[HTTP false-EOF fix, cancellation policy and regressions](tools/mega/HTTP_CACHE_STARVATION.md).
HTTP cache reads now distinguish temporary starvation from real EOF and honour
configured patience with nonblocking cancellation. Host regression/build/live
acceptance status is tracked in that document; the demux deadline change alone
was insufficient. Living-room Shield is the only authorised deployment target.

## Local patches

| File | Change | Why |
|---|---|---|
| `xbmc/platform/android/MemUtils.cpp`, `xbmc/interfaces/info/InfoExpression.cpp` | **Dropped 2026-12-30:** upstream has the same fixes (`fbf748fc3b` null on failed aligned allocation, `e5b3389628` read-only InfoBool evaluation) | Were our #29091 image crash fix and our double-free fix. |
| `xbmc/guilib/Texture.cpp` | `LoadPaletted` returns `false` when allocation failed | Same failure would otherwise write through a null pointer. |
| `version.txt` | `APP_PACKAGE org.xbmc.kodimega` | Installs next to the Play Store Kodi. A Play-signed app cannot be updated by a self-signed APK. |
| `tools/android/packaging/xbmc/strings.xml.in` | `app_name` = `@APP_NAME@ Mega` | Launcher shows "Kodi Mega". |
| `xbmc/platform/android/activity/XBMCApp.cpp` (`onNewIntent`) | Ignore intents while Kodi is not initialized | Null logger SIGSEGV (fault addr 0x14), 2 crashes. |
| `xbmc/platform/android/activity/JNIXBMCJsonHandler.cpp`, `xbmc/application/Application.cpp` | `_requestJSON` behind a gate: `CApplication` opens it once initialized, closes it at the top of `Stop()` and waits (2 s max) for the requests in flight; closed = "not running" answer | Java `XBMCJsonRPC` (TV-channel sync job) called JSON-RPC with Kodi stopped (SIGSEGV in `CLog::CanLogComponent`, 2 crashes) and while it started (null settings in `GetAdvancedSettings`, bedroom Shield 2026-10-20, first start after an install). |
| `xbmc/platform/android/activity/XBMCApp.cpp` (`onReceive`, `Quit`, `onDestroy`, `onDisplayChanged`, `Initialize`) | Cherry-pick of upstream master `1f2078f06b` (not in Piers on 2026-12-30), without its window lock: Android callbacks check Kodi's services before using them | HDMI plug broadcast while Kodi was still starting: null audio engine, SIGSEGV at address 0 (bedroom Shield 2026-12-30). Evidence `kodi-customizations/crash-evidence/2026-12-30-1329-startup-segv-after-lmk/`. Drop when Piers has it. |
| `XBMCApp.cpp` (`onStart`, `run`) | Restart a finished run thread instead of assigning over it | `run()` gives up after 30 s without a window and leaves an unjoined thread; next `onStart` -> `std::terminate`, 4+ crashes. |
| `xbmc/dialogs/GUIDialogBusy.cpp` | Nested busy wait reuses the open dialog | Upstream throws `std::logic_error` ("known issue, the application will exit"), 1 crash during nested plugin resolve. |
| `XBMCApp.cpp` (`MemoryGuardProcess`) + `GUILargeTextureManager` stats | **Memory guard**: every 2 s reads MemAvailable, SwapFree, VmSize; under pressure frees unused images/textures at once and purges the heap (`mallopt(M_PURGE)`); logs `MemoryGuard:` lines with undrawn-image bytes. During video: at most every 30 s, no purge. | Android's low-memory killer killed Kodi with no warning; Kodi ignored memory pressure (`onLowMemory` was a no-op). |
| `xbmc/guilib/GUIControlGroupList.cpp`, `GUIControlGroup`, `GUIBaseContainer` | Rows more than one viewport off screen are not processed or drawn, and their item images are released once (items stay, no refetch) | Kodi processed every row of a long home screen, decoding posters it never drew: 595 undrawn images = 274 MB, then a low-memory kill. After: ~20 MB. |
| `xbmc/guilib/listproviders/DirectoryProvider.cpp`, `IListProvider.h`, `GUIBaseContainer.cpp` | Leaving a window cancels its unfinished widget fetches; non-plugin lists (addons://, library) fetch at NORMAL priority | Fetches of tabs already left kept running; local lists waited behind them (LOW jobs only start while < 3 jobs run). Add-ons hub icons: Play Store Kodi still empty at 40 s, Kodi Mega full at 2 s. |
| `xbmc/video/windows/GUIWindowVideoNav.cpp`, `xbmc/video/guilib/VideoNextUnwatched.h` | "Select first unwatched season / episode" also in add-on (plugin://) season and episode lists (node type taken from the list content), and it now picks the first unwatched season / episode **after the last watched or started one** (falls back to the first unwatched). TMDb Helper's show-wide "Groups" folder (type tvshow) is ignored | The setting only worked for library (videodb) lists, based on abandoned upstream [xbmc/xbmc#26105](https://github.com/xbmc/xbmc/pull/26105). Master wants a show to open where he left off, not at an old gap. Regression: `python3 tools/mega/tests/test_video_next_unwatched.py -v`. |
| `xbmc/guilib/listproviders/DirectoryProvider.cpp`, `IListProvider.h`, `GUIBaseContainer.cpp` | A widget that gets a new list holding one season of one show selects its first unwatched episode after the last watched one (same setting and rule; a fully watched season starts at its first episode); a refresh of the same list keeps the selection | Arctic Fuse shows the episodes under the season tabs as a widget (container 531), which the window patch above does not reach: Aqua Teen S1 (6/18 watched) opened at 1x01. |
| `xbmc/jobs/JobManager.cpp` (`GetMaxWorkers`) | Job slots 5 -> 8: LOW (plugin widget fetches) 3 -> 6, NORMAL 4 -> 7, HIGH 5 -> 8; order between priorities unchanged | Living Shield 2026-10-31, fresh start, 11 Home plugin rows: each waited 15-35 s in the queue behind 3 LOW slots while each fetch took 3-10 s (Python start + add-on code). Measure with `WidgetTiming` wait/fetch. |
| `tools/android/packaging/xbmc/src/Splash.java.in` | **Superseded on Piers:** upstream writes an `.unpacked` stamp after the last entry. Ours dropped. Unpack completeness = marker file written after the last file | A start-up unpack cut short counted as done (folder mtime) -> "Unable to load settings definitions" + SIGSEGV at every start. |
| `DVDVideoCodecAndroidMediaCodec.cpp` (`SignalEndOfStream`), `XBMCApp.cpp` (`android_printf`) | **Superseded on Piers:** upstream has both fixes. Log format fixes | `"{}"` without argument / formatted text used as format -> `fmt::format_error` -> terminate when the decoder service dies. Upstream master has the codec fix. |
| `AESinkAUDIOTRACK.cpp/.h` | Float PCM written through one persistent direct `ByteBuffer` | `write(float[])` allocated a Java array + native copy per 32 ms period; that allocation failing aborted Kodi (2 crashes). |
| `xbmc/threads/Thread.cpp` | `CThread::Create` retries 2x, then logs instead of terminating | `std::system_error` from `pthread_create` (no memory for a stack) aborted Kodi. |
| `XBMCApp.cpp` (emergency reserve) | 24 MB address-space reserve + `std::set_new_handler`: a failing `operator new` gets the reserve once; re-armed when memory is fine | Uncaught `std::bad_alloc` aborts. |
| `GUIWindowManager.cpp` (`UnloadHiddenKeptWindows`) + memory guard | During video under critical memory, unload hidden kept-in-memory windows once (properties stay) | Frees menu memory during 4K playback; measured: Kodi RSS 419 -> 392 MB, did NOT remove Remux hitches. |
| `DVDVideoCodecAndroidMediaCodec.cpp` (DV profile 8) | Dolby Vision profile 8.1 (compat id 1) whose base layer is labelled BT.709 decodes as plain HEVC | Such a stream sent to NVIDIA's DOVI decoder crashed the graphics composer within seconds (Android soft reboot; 3x on 2026-10-18). Verified playing after the fix. |
| `PeripheralBusAndroid.cpp` (`ConvertToPeripheralScanResult`), `PeripheralBus.cpp` | Gamepad-flagged keyboards without joystick axes (virtual remotes: `virtual-remote`, `virtual-search`, NVIDIA `shield-ask-remote`) are not registered as joysticks; slow device scans (> 50 ms) are logged as `PeripheralTiming:` | Android kills and restarts those remote services under memory pressure; every re-registration as a joystick froze video 100-450 ms. Measured 2026-10-18: fake device via `hid` 5 of 5 stutters before, 0 after. Keys still use the normal key path. |
| `Application.cpp` (`PlayFile`) + `XBMCApp.cpp` (`PrepareMemoryForPlayback`) | Before a video starts with < 600 MB free: unload hidden menus, free unused images/textures, purge heap | 4K Dolby Vision start-up burst after browsing -> low-memory kill. Reduces but does not remove it. |
| `XBMCApp.cpp` (`stallwatch`) | Main-loop watchdog: on > 5 s heartbeat gap, logs `StallWatch:` lib+offset samples of the main thread (thread joined at exit) | Diagnose navigation freezes / ANR kills without root. Each sample ends with `| kodi:` = the first 24 libkodi.so addresses on the stack, collected apart from the 48-address list (2026-11-19: stale libc/scudo words filled the 48 before any Kodi frame). |
| `xbmc/guilib/listproviders/DirectoryProvider.cpp` | Cherry-pick of samurihl/xbmc `eedb1ef4a3` (pannal/xbmc#64): never take the GfxContext lock while holding `m_section` | Fixes the GUI deadlock right after playback stops, xbmc/xbmc#29298 (bedroom Shield 2026-11-19 20:41, evidence kodi-customizations `crash-evidence/2026-11-19-bedroom-crash-2048/`). Not upstream yet; drop when Piers has it. Kept our LOW/NORMAL job priority. |
| `tools/android/packaging/xbmc/AndroidManifest.xml.in` | `<profileable android:shell="true"/>` | Lets perfetto heapprofd profile native memory from adb (no runtime change, unlike debuggable). |
| `xbmc/guilib/GUIVideoControl.cpp` | Always run the GUI render pass after clearing a hardware-layer video window; keep the non-GUI video pass in `RenderEx` | Android MediaCodec Surface rendered the trailer video but skipped subtitle overlays in Arctic Fuse's embedded/enlarged trailer window. Host dispatch regression: `python3 tools/mega/tests/test_video_control_render.py -v`; device acceptance requires Surface decoding and captions in both trailer sizes plus normal fullscreen. |
| `xbmc/video/VideoDatabase.cpp` | Check linked show folders even after their hash is cleared; retain missing folders when their source is unavailable/unknown | Removes stale zero-episode show cards without removing legitimate empty folders. Host regression: `python3 tools/mega/tests/test_video_library_cleanup.py -v`; behavior, canary and rollback: `tools/mega/VIDEO_LIBRARY_CLEANUP.md`. |
| `tools/mega/build-android.sh` | Build script | Reproducible build (below). |
| `xbmc/platform/linux/MemUtils.cpp` | `AlignedMalloc` returns `nullptr` on out-of-memory (was: uncaught exception) | Same #29091 image fix for the webOS (Linux) build; the Android fix lives in the Android-only file. |
| `tools/webOS/packaging/appinfo.json.in`, `icon.png`, `largeIcon.png` | Title "Kodi Mega", icons from `tools/mega/branding/icon-master.png` | Tells it apart from the official Kodi in the LG launcher. |
| `xbmc/interfaces/generic/{ScriptInvocationManager.cpp,LanguageInvokerThread.h}`, `xbmc/interfaces/python/{PythonInvoker.cpp,XBPython.cpp,XBPython.h}` | **webOS only:** request cooperative script termination without async exceptions during Quit; do not wait on an already-busy invoker mutex; bound final invoker joins to shared 5 s / failed-script 1 s deadlines; retain blocked invokers, hold the GIL and skip Python finalization when orphan scripts/interpreters remain | Living LG Quit during startup reproduced frozen after `Unloaded skin`: main joined an invoker while all Python invokers waited on an orphaned import lock. Upstream #29954 (Piers backport #30444, merged 2026-11) now gives the bounded joins, async SystemExit and GIL quarantine on all platforms; these webOS blocks remain for what it lacks: one shared Quit deadline across scripts, no SystemExit into imports during Quit, no wait on a busy invoker lock (checked 2026-11-28). Normal scripts still clean up; fallback applies only at process shutdown. Test: `python3 tools/mega/tests/test_webos_script_shutdown.py -v`. If a native extension holds the GIL forever, taking the GIL can still block; no claim of universal forced-exit protection. Rollback requires reinstalling the retained prior IPK; source revert alone does not change TVs. |
| `xbmc/application/Application.cpp`, `xbmc/interfaces/generic/ScriptInvocationManager.{cpp,h}`, `xbmc/interfaces/python/PythonInvoker.cpp` | **Piers has #30058 itself** (`870f12e49a`, all platforms); only our shared 5 s deadline remains. **webOS only:** broadcast abort to all language handlers before stopping individual services (upstream #30058, merged 2026-10-24); service-stop waits consume one shared cooperative deadline instead of renewing a per-script timeout | Keeps the existing orphan-invoker/GIL quarantine fallback. The cooperative timeout is owned by `SCRIPT_STOP_TIMEOUT` in `ScriptInvocationManager.cpp`; native calls/GIL acquisition and unrelated core teardown are not a hard total-exit bound. Regression: `python3 tools/mega/tests/test_webos_parallel_abort.py -v`; ordinary standalone script stopping is unchanged. |
| `xbmc/interfaces/generic/ScriptRunner.cpp`, `xbmc/weather/WeatherJob.cpp` | **webOS only:** plugin-directory and weather job waits stop promptly when Quit begins; normal completion/cancellation remains unchanged | Live GDB showed the main thread spinning in `CJobManager::CancelJobs`, with workers awaiting widget script results and weather Python completion. Returning the workers allows the existing manager joins and subsequent Python shutdown to finish; no live worker is detached. Directory handles are removed by the existing caller, so late plugin result callbacks cannot retain the departed directory. Regression: `python3 tools/mega/tests/test_webos_job_shutdown.py -v`. |
| `xbmc/windowing/wayland/WinEventsWayland.cpp` | **webOS only:** dispatch roundtrips directly when already on the Wayland pump, before acquiring the delegation mutex | Registry/seat initialization in a pump callback waited for that same pump to dispatch its roundtrip, while the main thread joined it during window teardown. GDB matched the joined pthread to the blocked callback LWP. Foreign-thread delegation is preserved; no thread is detached. Regression: `python3 tools/mega/tests/test_webos_wayland_roundtrip.py -v`. |
| `xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecStarfish.cpp`, `system/settings/settings.xml`, webOS dependency make/CMake files | ****Superseded on Piers:** upstream replaced the webOS player (`3903e93bb3`, Starfish codec gone) and builds libdovi for webOS itself. Ours dropped; re-test Profile 7 on the LG. webOS Profile 7 compatibility canary:** enable real RPU conversion and enhancement-layer discard, then advertise Profile 8/single-layer to Starfish; expose the compatibility setting on webOS | Matches upstream conversion policy (#27144): EL forces conversion; otherwise the compatibility toggle controls it. Existing HDR10 fallback, HDR10+ stripping and native Profile 8 remain unchanged. Pinned libdovi is now a REQUIRED webOS dependency; incremental builds provision the existing pinned Rust/cargo-c/libdovi packages with webOS's Rust target, rather than silently stripping EL without converting RPU. Experimental at implementation time; Master's subsequent bedroom playback test succeeded. Authorised deployment remains bedroom LG only. The setting schema now permits webOS, but its optional toggle returned InvalidParams through JSON-RPC on the TV (which can mean absent or not visible); GUI visibility is not accepted as verified. Automatic EL conversion is verified and needs no toggle. The main HEVC image is not re-encoded and the source file is untouched, but the EL is discarded. Toggle-off is not a rollback for EL content; reinstall the verified prior IPK to undo the canary. Regression: `python3 tools/mega/tests/test_webos_dovi_conversion.py -v`. |
| `tools/mega/tests/check_dovi_rpu.c` | Manual native libdovi smoke test, cross-built with the webOS SDK and the same static library as Kodi | Run with a single RPU NAL and optional output path, outside Kodi. Native TV checks converted direct FEL, direct MEL and FEL-via-MEL inputs from Profile 7 to 8; the latter two matched the pinned upstream golden byte streams. Direct FEL mode 2 removes mapping, so do not compare it with the mapping-preserved/sequential `fel_to_81.bin` fixture. This proves metadata conversion, not full-video rendering. No automatic trigger or listener. |
| `tools/mega/build-webos.sh` | webOS build script | Reproducible LG build (below). |
| `xbmc/platform/linux/PlatformWebOS.cpp` (`InitStageTwo`) | **Superseded on Piers:** upstream disables them unconditionally. Core dumps always off (upstream master does the same) | The log-level check left them on: a crash at quit wrote a ~470 MB `core.<pid>` into the app dir and filled the bedroom LG (2026-10-19). |
| `xbmc/utils/log.{h,cpp}`, `xbmc/cores/VideoPlayer/VideoPlayer.cpp`, `xbmc/PlayListPlayer.cpp`, `xbmc/interfaces/generic/LanguageInvokerThread.{h,cpp}`, `xbmc/interfaces/python/PythonInvoker.cpp`, `xbmc/application/{ApplicationPlayerCallback,ApplicationMessageHandling}.cpp`, `xbmc/filesystem/File.cpp` | Error boxes show the reason instead of "check the log". `CLog` error capture: a thread keeps the ERROR lines it logs (first 3, 200 chars; a Python exception becomes `Type: contents`); an add-on script started from that thread logs into the same capture. Covered: (1) VideoPlayer open fails (`26e9295bf7`) -> `GUI_MSG_PLAYBACK_ERROR` box; (2) playlist player gives up after a failed `PlayFile` (plugin resolve, add-on exception, file open) -> its 16026 box; (3) add-on script error toast shows `Type: contents` instead of string 2104. `CFile::Open` names a `std::exception` (`what()`). No box is added where Kodi showed none (single-item `PlayFile` failures stay silent, e.g. a cancelled source pick). | Master 2026-11-24: the box never said why (bedroom 2026-11-23 18:25: `Open - Unhandled exception` under MemoryGuard CRITICAL). (1) tested on the living Shield 2026-11-24 (closed-port URL: box listed the 3 curl/cache errors). (2) tested there with `5958ba2902` (test plugin raising after 21 s in a playlist: box showed `RuntimeError: test failure...` + `ResolvePath` line). (3) not seen on screen. |
| Review fixes 2026-10-18 (`d0699505d8`, `867b976763`, `dd0f991d95`) | Far-off rows/window leave: `dynamic_cast` (EPG grid is no `CGUIBaseContainer`), children with window/visibility animations keep processing; memory-guard unload skips Python/add-on windows and the TV/radio guides; `CThread::Create` rethrows after its retries (object left stoppable); DV p8 fallback only for compat id 1 + BT.709; StallWatch joined before logging teardown; `m_runActive` set before the run thread starts; no logging inside the new_handler; AudioTrack direct-buffer JNI refs; Splash marker only after every file copied | Each one a crash, hang or wrong behaviour in the earlier local patches, confirmed by source tracing (Codex + own). Installed and smoke-tested on the bedroom Shield 2026-10-18 (start, tabs, SMB play, clean quit without tombstone). Not yet in the webOS build. |
| `xbmc/interfaces/generic/ScriptInvocationManager.{cpp,h}`, `xbmc/platform/android/activity/XBMCApp.cpp` | Warm plugin invoker pool (`reuselanguageinvoker` add-ons): at most 4 interpreters per script; a run that finds the pool full runs once and ends. The Android memory guard releases idle pooled interpreters before playback and under critical memory | 2026-11-27 living Shield: a Home reload kept 7 TMDb Helper + 2 other interpreters (~21 MB each, 758 -> 566 MB heap when they expired 5 min later). Bedroom Shield then failed to open a stream with `std::bad_alloc`. Evidence `kodi-customizations/crash-evidence/2026-11-27-pool-memory/`. |
| `xbmc/interfaces/generic/LanguageInvokerThread.cpp` | Since the 2026-12-30 merge the pool runs on upstream's reservation logic (`6050b29de1`): a pooled thread is reserved for each run, its state is reset in `execute()` under the mutex | Both changes touched the same code; a reserved thread is never reused or released in the middle of a run. |
| `xbmc/interfaces/python/PythonInvoker.cpp` | `onExecutionDone()` empties each module's dict (not only `sys.modules`) before `Py_EndInterpreter`; `builtins`, `sys` and the `xbmc*` binding modules are left to Python | Upstream `976dbc35a2` (Kodi 22) clears only `sys.modules`, so `Py_EndInterpreter` no longer wipes the modules: one object still referenced after a script ended kept its whole module graph. 2026-11-27 living Shield: ~20 MB kept per POV play; `script.memtest` `modalself` (WindowXMLDialog `doModal()`) +17 MB per run. Evidence `kodi-customizations/crash-evidence/2026-11-27-pool-memory/`. |
| `tools/depends/native/swig/{Makefile,01-release-type-reference.patch}` | Native SWIG 4.5.0 gets swig/swig@1a165547f6 (Lib/python only): every `-builtin` wrapper releases the reference it holds on its type when freed | Root cause of [xbmc/xbmc#30869](https://github.com/xbmc/xbmc/issues/30869) (found by kel-mo): without it each binding instance leaks one type reference, so a Python subclass of a binding class (a `WindowXMLDialog` subclass) and the script globals it holds are never freed. The `PythonInvoker` row above only shrinks that leak. Host test 2026-12-02 (Python 3.15, `-builtin` module, 1000 subclass instances): stock refcount +1000 and subclass never freed, patched +0 and freed. Takes effect only after `make -C tools/depends/native/swig` in a build worktree (megabuild skips depends); the wrappers then regenerate (`DEPENDS SWIG::SWIG`). Drop when the SWIG pin includes that commit. |

## HTTP demux deadline candidate

LOCAL PATCH (megarushing): `DVDDemuxFFmpeg.cpp` uses `DemuxReadDeadline.h` to
allow `max(20, network/curllowspeedtime)` seconds per `av_read_frame` **only** for
`DVDSTREAM_TYPE_FILE` with an input `GetURL()` of HTTP/HTTPS. `GetURL()` reads
`m_item.GetDynURL()`; `CDVDInputStreamFile::Open()` opens that same dynamic path,
not the plugin/history identity. SMB, local files, direct FFmpeg inputs, the
30-second open deadline, EOF/error classification and explicit `Abort()` expiry
are unchanged. No FFmpeg or dependency changes.

Experimental until a controlled old-20s versus configured-600s live comparison:
the standalone FFmpeg 6.0.1 custom-AVIO probe demonstrates the mechanism, not
that the observed live early EOF was AVERROR_EXIT. With a 20.2-second delayed
read, budget 20 produced EXIT after 5 packets/10,240 payload bytes; budget 600
preserved all 517 packets/1,058,400 bytes and genuine EOF, like the control.
Explicit cancellation still returned EXIT immediately with budget 600.

Run manually: `python3 tools/mega/tests/test_http_demux_deadline.py -v` (compiled
pure production policy; first run against the old read expression failed
`configured=600 expected=600 actual=20`). Defaults retain 20 seconds; increased
HTTP patience can delay failure of a stalled source, not extend cancel waits
beyond the existing input cancellation implementation. No new retries or AVIO
error clearing. Debug logging emits `[MegaDemuxRead]` on at most eight negative
reads per demuxer lifetime: numeric/string result, waited milliseconds, deadline,
expiry/aborted state and input EOF; no URLs. `expired`/`aborted` are snapshots,
not independent explicit-cancel reasons (VFS Abort expires the same timer).
Enable debug logging for the live comparison. Roll back by reinstalling the
retained pre-candidate ARM64 APK; source revert alone does not change devices.
Lowering `curllowspeedtime` to its default 20 disables only the extended patience.

## Tags

- `mega-v1-imagefix` = the first Kodi Mega (#29091 image fix + build tooling), before the 2026-10-18 crash-fixing night.

## Build (MegaServer)

Needs: apt packages from `docs/README.Android.md` §2, JDK 17+, Android SDK at `~/Android/Sdk` with
`ndk;28.2.13676358` (r28c, Kodi 22; Omega/`mega21` used `ndk;21.4.7075529`), `platforms;android-34`, `build-tools;37.0.0`.
Signing key: `~/.config/kodimega/signing.properties` + `kodimega.keystore` (not in git; master copy in 1Password).
Losing the key means the installed app can never be updated in place.

Folders: `~/personal/kodi` is source only, never build in it. Kodi's depends setup is written inside the
source tree and holds one target, so each device type has its own git worktree under `~/kodi-mega-builds/`
(`android32`, `android64`, `webos`), building into its own `dist/` (git-ignored). Symbols and the webOS
toolchain live beside them (`symbols/<device>/<commit>/`, `toolchains/`), outside `dist/`.
Never `git clean -x` a build worktree: it deletes `dist/` and the depends setup (hours to rebuild).

```sh
cd ~/kodi-mega-builds/android32 && git checkout --detach origin/mega   # android64: ABI=arm64-v8a
tmux new -s kodimega 'tools/mega/build-android.sh all 2>&1 | tee dist/build.log'
# steps can run alone: depends | kodi | apk
```

Output: the signed APK in the worktree root (`kodiapp-armeabi-v7a-release.apk`), and the unstripped
`libkodi.so` (with debug info) in `~/kodi-mega-builds/symbols/android32/<commit>/`. It is a release build on purpose:
a debug build uses more memory and changes the memory crashes this fork exists to fix.

First full build on MegaServer (4 cores, 2026-10-17): about 1 h 50 min. Later builds only recompile what changed.

## Build for LG webOS (MegaServer)

```sh
cd ~/kodi-mega-builds/webos && git checkout --detach origin/mega
tmux new -s kodiwebos 'tools/mega/build-webos.sh all 2>&1 | tee dist/build.log'
# steps: toolchain | depends | kodi | ipk
```

- Toolchain: openlgtv/buildroot-nc4 release `webos-b17b4cc` (GCC 12.2, glibc 2.12 sysroot, runs on webOS 6+). The 2026.08 release (GCC 16) is too new for this Omega code.
- Packaging needs `ares-package` (`npm i -g @webos-tools/cli`). Output: `~/kodi-mega-builds/webos/dist/build/org.xbmc.kodimega_<ver>_arm.ipk` (~74 MB, stripped); the unstripped `kodi-webos` (debug info) is archived to `~/kodi-mega-builds/symbols/webos/<commit>/` for crash reading (toolchain `arm-webos-linux-gnueabi-addr2line`).
- First full build (2026-10-18): depends ~1 h, Kodi ~35 min.
- Shared code must build on old glibc: no `gettid()` (use `syscall(SYS_gettid)`).
- NOT active on webOS: the Android-only fixes (memory guard, MediaCodec/DV, AudioTrack, JNI, splash, stall watch).
- Install / test on the TVs (rooted, Homebrew Channel): my-skills `lg-webos-tv` (`lgtv.sh living install <ipk>`, `shot`, `kodi <method>`). Installs next to the official Kodi (`org.xbmc.kodi`), data in the app folder's `.kodi`.

## Read a crash

```sh
adb logcat -d -b crash > crash.txt
~/Android/Sdk/ndk/28.2.13676358/ndk-stack -sym ~/kodi-mega-builds/symbols/android32/<commit> -dump crash.txt
```

## Install on the Shield

```sh
adb connect <shield>:5555
adb install -r -f kodiapp-armeabi-v7a-*.apk   # -f = internal storage; without it an update moves to the adopted SD card
```

The version string Kodi reports (`Application.GetProperties version.revision`) is set at cmake configure time, so an incremental build keeps the old commit id. Match crash symbols by build id / the `symbols/<commit>` folder printed by the build, not by that string.

## Memory diagnosis tools (bedroom Shield, 2026-10-18)

- `MemoryGuard:` lines in kodi.log: free RAM, swap, address space, RSS, images held / undrawn.
- `script.mega.memdump` add-on (in `kodi-customizations/crash-evidence/2026-10-18-0015-lmk-ram-growth/`): copies `/proc/self/{maps,smaps,status}` from inside Kodi (adb cannot read them); `vsum.py` groups the address space.
- perfetto heapprofd: config + analysis recipe in that evidence folder's README. MegaServer's CPU has no AVX2: use perfetto **v25.0** `trace_processor_shell`; resolve Kodi frames with the NDK `addr2line`/symbol names in the trace.

First install only: copy the data of the old Kodi into the new package folder
(`/sdcard/Android/data/org.xbmc.kodi/files/.kodi` → `/sdcard/Android/data/org.xbmc.kodimega/files/.kodi`), with both apps stopped.
