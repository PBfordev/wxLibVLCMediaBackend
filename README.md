# wxLibVLCMediaBackend

A [`wxMediaCtrl`](https://docs.wxwidgets.org/latest/classwx_media_ctrl.html) backend that plays media with
[libVLC](https://www.videolan.org/vlc/libvlc.html), the engine behind VLC media player. It lets a wxWidgets
application play practically any format and protocol VLC supports (MP4, MKV, WebM, HLS, DASH, HTTP(S)
streams, ...) through the standard `wxMediaCtrl` API.

---
**NOTE**

The code was originally written by hand but later it was much changed using Claude Code.

---

| | |
|---|---|
| **Files** | `mediactrl_libvlc.cpp`, `mediactrl_libvlc.h` |
| **wxWidgets** | 3.2 or newer, `media` library (developed with 3.3) |
| **libVLC** | 3.0.x (developed and tested with 3.0.23 and 3.0.24) |
| **Platforms** | wxMSW on Windows: tested. wxGTK (X11), wxOSX (macOS) and wxQt (Windows, macOS, X11): code present but **never compiled or tested**. |
| **Licence** | MIT licence, see [LICENSE](LICENSE). Note that libVLC itself is LGPL 2.1+. |

---

## Contents

1. [Adding the backend to your application](#adding-the-backend-to-your-application)
2. [Using it](#using-it)
3. [Events](#events)
4. [Behaviour you should know about](#behaviour-you-should-know-about)
5. [Deployment](#deployment)
6. [Debugging](#debugging)
7. [Known limitations](#known-limitations)
8. [The test application](#the-test-application)

---

## Adding the backend to your application

### 1. Get the libVLC SDK

On Windows the easiest source is the
[VideoLAN.LibVLC.Windows](https://www.nuget.org/packages/VideoLAN.LibVLC.Windows) NuGet package (rename `.nupkg`
to `.zip` and extract it). It contains, per architecture (`x64`, `x86`, `arm64`):

```
x64/
  include/vlc/*.h        headers
  libvlc.lib             import library
  libvlc.dll             runtime
  libvlccore.dll         runtime
  plugins/               runtime plugins (required!)
```

The VLC installer's `sdk` folder (`C:\Program Files\VideoLAN\VLC\sdk`) works as well.

On Linux use your distribution's development package, e.g. `libvlc-dev` (Debian/Ubuntu) or `vlc-devel` (Fedora).

On macOS (never tested), `VLC.app` contains libVLC: `Contents/MacOS/lib/libvlc.dylib`, its plugins in
`Contents/MacOS/plugins` and, in the official builds, the headers in `Contents/MacOS/include`.

### 2. Add the source files

Copy `mediactrl_libvlc.cpp` and `mediactrl_libvlc.h` to your project and compile the `.cpp` with your
application. The backend registers itself with wxWidgets' RTTI, so nothing needs to call it directly.

If you put the backend into a **static library**, the linker may discard the object file because nothing
references it. Force it to be linked by adding this to any source file of the application:

```cpp
#include <wx/link.h>
wxFORCE_LINK_MODULE(wxmediabackend_libvlc)
```

### 3. Build configuration

**With CMake** you can use the find module from this project (`cmake/FindlibVLC.cmake`):

```cmake
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

find_package(wxWidgets 3.2 COMPONENTS media core base REQUIRED)
include(${wxWidgets_USE_FILE})
find_package(libVLC 3.0...<4 REQUIRED)   # libVLC 4 changed the API

add_executable(MyApp WIN32 main.cpp mediactrl_libvlc.cpp mediactrl_libvlc.h)
target_link_libraries(MyApp PRIVATE ${wxWidgets_LIBRARIES} libVLC::libVLC)
```

Tell it where the SDK is with **one** of these (it picks the right architecture subfolder by itself):

| Hint | Example |
|---|---|
| CMake variable `libVLC_ROOT` | `cmake -DlibVLC_ROOT=E:/Lib/libvlc ...` |
| environment variable `libVLC_ROOT` or `vlcLIB_DIR` | `set vlcLIB_DIR=E:\Lib\libvlc` |
| CMake variable `VLC_SDK_DIR` | `cmake -DVLC_SDK_DIR=C:/VLC/sdk ...` |

The module provides the imported target `libVLC::libVLC` and the variables `libVLC_FOUND`, `libVLC_VERSION`,
`libVLC_INCLUDE_DIR`, `libVLC_LIBRARY` and `libVLC_DLL_DIR` (the folder with `libvlc.dll`, use it to copy the
runtime, see [Deployment](#deployment)).

On macOS the module also looks in `/Applications/VLC.app` and `~/Applications/VLC.app`. On Linux use pkg-config
instead:

```cmake
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBVLC REQUIRED IMPORTED_TARGET libvlc>=3.0)
if (LIBVLC_VERSION VERSION_GREATER_EQUAL 4)
  message(FATAL_ERROR "libVLC ${LIBVLC_VERSION} found, but only libVLC 3 is supported.")
endif()
target_link_libraries(MyApp PRIVATE PkgConfig::LIBVLC)
```

The backend also uses the port's own toolkit directly, so link it too: GTK with wxGTK, Qt Widgets with wxQt and
the CoreFoundation framework on macOS. See this project's `CMakeLists.txt`, which detects the port from
`wx-config`; on Windows, where there is no `wx-config`, set `-DWX_PORT=qt` for wxQt.

If you build the backend into a DLL, define `WXDLLIMPEXP_LIBVLC` as `WXEXPORT` there and as `WXIMPORT` in the code
using it, so that `wxEVT_MEDIA_LOAD_FAILED` is exported.

**Without CMake** (e.g. a hand-made Visual Studio project): add `<sdk>\x64\include` to the include directories,
`<sdk>\x64` to the library directories and `libvlc.lib` to the linker input.

---

## Using it

Create the `wxMediaCtrl` with the backend's class name as the last constructor argument. The header provides
the `wxMEDIABACKEND_LIBVLC` macro for it:

```cpp
#include <wx/mediactrl.h>
#include "mediactrl_libvlc.h"

wxMediaCtrl* media = new wxMediaCtrl(parent, wxID_ANY, wxString(),
                                     wxDefaultPosition, wxDefaultSize, 0,
                                     wxMEDIABACKEND_LIBVLC);

media->Bind(wxEVT_MEDIA_LOADED, [media](wxMediaEvent&) { media->Play(); });
media->Bind(wxEVT_MEDIA_LOAD_FAILED, [](wxMediaEvent&) { /* tell the user */ });

media->Load("C:\\Videos\\movie.mkv");                                 // local file
media->Load(wxURI("https://example.com/stream/master.m3u8"));         // network stream
media->Load(wxURI("http://example.com/video.mp4"),                   // via an HTTP proxy
            wxURI("http://proxy.example.com:8080"));
```

**Wait for `wxEVT_MEDIA_LOADED` before calling `Play()`**, as with other backends. Loading is asynchronous: `Load()`
returning `true` only means the media was created and parsing started.

Give the control an explicit minimum size. Its best size is the video size, which is not known until the video
starts, and a 4K video would otherwise blow up your layout:

```cpp
media->SetMinSize(FromDIP(wxSize(320, 180)));
sizer->Add(media, wxSizerFlags(1).Expand());
```

The supported `wxMediaCtrl` methods are `Load()`, `Play()`, `Pause()`, `Stop()`, `GetState()`, `Seek()`/`Tell()`,
`Length()`, `GetVolume()`/`SetVolume()`, `GetPlaybackRate()`/`SetPlaybackRate()` and `GetBestSize()` (video size).
`ShowPlayerControls()` is not supported: build your own controls (see the test application for an example).

Always pass the backend name: a `wxMediaCtrl` created without one tries all the backends linked into the
application, and may or may not pick this one.

---

## Events

All events are delivered **on the main (GUI) thread**, even though libVLC raises them on its own threads.
They are sent from the event loop, not queued, so once you call `Load()`, no event of the previous media
arrives any more. Replacing a playing media with `Load()` does not send `wxEVT_MEDIA_STOP`.

| Event | When |
|---|---|
| `wxEVT_MEDIA_LOADED` | The media was parsed and is ready to play. |
| `wxEVT_MEDIA_LOAD_FAILED` | **New, specific to this backend.** `Load()` returned `true` but the media could not be loaded later because parsing failed. `wxEVT_MEDIA_LOADED` is not sent then. An error is also logged with `wxLogError()`. `Play()` returns `false` for such a media until you load another one. |
| `wxEVT_MEDIA_PLAY` | Playback started. |
| `wxEVT_MEDIA_PAUSE` | Playback was paused. |
| `wxEVT_MEDIA_STOP` | Playback stopped, also after a playback error (an error is logged with `wxLogError()` and the media is rewound). Sent also when `Stop()` is called after `Play()` before the playback started (no `wxEVT_MEDIA_PLAY` was sent then). Not sent by `Stop()` when nothing was playing. When sent because the media reached its end, it can be vetoed, as with other backends: then the media is not rewound and `wxEVT_MEDIA_FINISHED` is not sent; a later `Play()` starts from the beginning, or from a position set with `Seek()`. You may call `Load()` in this handler, e.g. to play the next item of a playlist, or `Play()` to play the media again; `wxEVT_MEDIA_FINISHED` is not sent then. |
| `wxEVT_MEDIA_FINISHED` | The media played to its end (and was rewound, see below). |
| `wxEVT_MEDIA_STATECHANGED` | Sent once just before each `wxEVT_MEDIA_PLAY`, `wxEVT_MEDIA_PAUSE`, `wxEVT_MEDIA_FINISHED` and `wxEVT_MEDIA_STOP`, except the vetoable stop at the end of the media. Not sent for libVLC's intermediate states (opening, buffering). |

`wxEVT_MEDIA_LOAD_FAILED` is declared in `mediactrl_libvlc.h`, so include it where you bind the event.

---

## Behaviour you should know about

These are either differences from other backends or libVLC peculiarities the backend handles for you.

* **Loading.** The media is parsed (local and network) before `wxEVT_MEDIA_LOADED` is sent, so that the duration
  is known. If parsing **times out** (libVLC's default is 5 s, e.g. a slow server) or is skipped, the media is
  considered loaded anyway. `wxEVT_MEDIA_LOADED` does not guarantee the media is playable: some formats and playlists
  parse without any track information, so a media that cannot really be played is noticed only after `Play()`:
  either with a logged error and `wxEVT_MEDIA_STOP`, or it simply ends at once with `wxEVT_MEDIA_FINISHED`.
* **Length.** `Length()` returns 0 for live streams and for media whose duration is not known yet, e.g. after a parse
  timeout. Query it again after `wxEVT_MEDIA_PLAY` if it was 0 after loading.
* **State.** libVLC's *opening* and *buffering* states are reported as `wxMEDIASTATE_PLAYING`: they only happen
  after `Play()`.
* **Pause.** `Pause()` always pauses, calling it again does not resume (unlike `libvlc_media_player_pause()`).
  It returns `false` for a media which cannot be paused, e.g. a live stream, and that keeps playing. Called while
  the media is still opening after `Play()`, it returns `true` and `GetState()` reports paused; the media is
  paused as soon as it starts playing (you get `wxEVT_MEDIA_PLAY` and then `wxEVT_MEDIA_PAUSE`), or keeps
  playing if it turns out it cannot be paused.
* **End of media.** When the media finishes, the backend calls `Stop()`, i.e., rewinds to the start, as other
  `wxMediaCtrl` backends do. A subsequent `Play()` starts from the beginning.
* **Position.** `Tell()` returns 0 when nothing is playing, as other backends do. libVLC 3 updates the playback
  time only about every 250 ms, so between its updates the backend estimates the position from the elapsed time
  (a monotonic clock) and the playback rate, and `Tell()` advances smoothly. This also covers libVLC 3 not
  updating the time at all for a while although the video keeps playing (seen with some network MP4 files that
  are demuxed all at once). The estimate is replaced by libVLC's time whenever that changes, is frozen while
  paused or buffering, and is not used for media of unknown length, such as live streams. If a network stalls
  without libVLC reporting buffering, `Tell()` can run ahead by the length of the stall and then jump back.
* **Volume.** libVLC accepts volume changes only while it has an audio output: it destroys it whenever the
  playback stops and creates it again shortly after the next playback starts (never for media without audio).
  A volume set meanwhile is remembered and applied as soon as the audio output exists again, so `SetVolume()`
  always returns `true`, and `GetVolume()` returns the volume you set until it is applied. libVLC itself keeps
  the volume when it recreates the audio output.
* **Video size.** `GetBestSize()` returns the size of the video only once the video output exists, i.e., after
  playback starts. Before that it returns an empty size.
* **Mouse and keyboard.** libVLC's own handling of the mouse and keyboard in the video window is turned off, so
  that mouse events over the video go to the control.
* **Playback rate.** `SetPlaybackRate()` returns `false` for rates of 0 or less (libVLC 3 cannot play backwards).
  It succeeds even for media whose rate cannot be changed, such as live streams, which keep playing at the normal
  rate, and `GetPlaybackRate()` returns the rate you set, not the one the media plays at. As with all backends,
  `wxMediaCtrl` ignores both until a media is loaded.
* **Seeking** while stopped is remembered: `Seek(30000); Play();` starts at 30 s, and `Tell()` returns that position
  until then. `Stop()` and `Load()` forget it. Negative positions are treated as 0. Seeking in media of unknown length (live streams) does nothing useful,
  so disable your seek control when `Length()` is 0.
* **One libVLC instance** is shared by all controls and released when the application exits (in a `wxModule`).
  You do not need any initialization or cleanup code.

### Threading and the video window

libVLC's video output creates its window as a child of the control, but owned by a libVLC thread. When that
window is destroyed (when the player is released, stopped or the media replaced), the libVLC thread sends
messages to the control's window and waits for the GUI thread to process them. If the GUI thread was blocked in a
libVLC call at that moment, the application would deadlock, typically **when closing the window during
playback**.

The backend avoids this: the blocking libVLC calls (`libvlc_media_player_release()`, `_stop()`, `_set_media()` and
`libvlc_media_parse_stop()`) run in a worker thread while the GUI thread processes only messages *sent* to its windows. Posted messages, and
therefore timers, input and queued wx events, are not processed in the meantime.

Sent messages can still become wx events (`wxEVT_SIZE`, `wxEVT_ACTIVATE`, focus changes, ...), so such handlers of
yours may run during `Stop()`, `Load()` or the control's destructor. While that lasts, the backend does not touch
libVLC: getters return the last known or a neutral value (for example `wxMEDIASTATE_STOPPED`) and the
methods changing the state return `false`.

This applies to any wxWidgets port on Windows (e.g. wxQt), as it is a matter of Windows' windows.

On **macOS** (never tested), libVLC's video output does some of its work on the main thread and waits for it, e.g.
when it closes. The backend therefore calls the same libVLC functions in a worker thread there too, while the main
thread keeps running its run loop. Unlike on Windows, this also handles user input, so any of your handlers may run
meanwhile, with the same backend behaviour as above; the backend's own handling of libVLC's notifications is
postponed until libVLC returns. Even wxWidgets' delayed destruction of closed windows may run
then, so if the control is destroyed meanwhile (e.g. the user closes the window just as the media is being
stopped), the application would crash. This is a known, untested risk of the macOS code.

With X11 (wxGTK, wxQt on Linux), libVLC's video output talks to the X server over its own connection, so libVLC is
called directly.

If you add code that calls libVLC directly, call any function that may destroy the video output the same way
(see `CallLibVLCSafely()` in `mediactrl_libvlc.cpp`).

---

## Deployment

libVLC needs its runtime next to your executable (or anywhere on the DLL search path, with the `plugins` folder
next to `libvlc.dll`):

```
MyApp.exe
libvlc.dll
libvlccore.dll
plugins/          <- the whole folder, with its subfolders
  plugins.dat     <- the plugin cache, see below
```

Without `plugins` libVLC initializes but cannot open anything. You may remove plugins you do not need (e.g.
`plugins/gui`, `plugins/control`, `plugins/lua`) to reduce the size, but test the formats you need afterwards.

**Ship the plugin cache.** The libVLC SDK has no `plugins/plugins.dat`. Without it, libVLC loads every plugin DLL
(over 300) each time it is initialized, only to read their descriptions. That slows down the start and loads
libraries your application never uses, e.g. Windows' smart card library, whose start-up throws (and catches) a C++
exception you may notice in the debugger. With the cache, libVLC loads only the plugins it needs (about 50 for
playing an MP4 file).

Generate the cache with `tools/libvlc-cache-gen.cpp`: build it against the same SDK as your application and run it
from the folder with the deployed runtime. It writes `plugins/plugins.dat` and does what VLC's `vlc-cache-gen.exe`
does, but always matches the architecture and version of your libVLC (a 32-bit VLC's `vlc-cache-gen.exe` cannot read
64-bit plugins). Generate it again whenever you add or remove plugins: libVLC ignores the entries of missing
plugins and loads the plugins missing in the cache the slow way, so a stale cache works, it is just slower.

With CMake you can copy the runtime after each build:

```cmake
if (WIN32 AND libVLC_DLL_DIR)
  add_custom_command(TARGET MyApp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${libVLC_DLL_DIR}/libvlc.dll" "${libVLC_DLL_DIR}/libvlccore.dll"
            "$<TARGET_FILE_DIR:MyApp>"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${libVLC_DLL_DIR}/plugins" "$<TARGET_FILE_DIR:MyApp>/plugins")
endif()
```

The test application's `CMakeLists.txt` also builds `libvlc-cache-gen` into the application's folder and, after
copying the runtime, runs it through `cmake/LibVLCPluginCache.cmake`, which generates the cache only when it is
missing or older than a plugin in the SDK (loading all the plugins takes a few seconds).

Make sure the architecture of libVLC matches your executable (x64 libVLC for an x64 build).

---

## Debugging

The backend logs with `wxLogTrace()` using two trace masks. Enable them at startup:

```cpp
wxLog::AddTraceMask("mediactrllibvlc"); // backend: events received from libVLC, errors, state changes
wxLog::AddTraceMask("libvlc");          // libVLC's own log, see below
```

libVLC's own log is not hooked up by default because it is very verbose. To enable it, compile
`mediactrl_libvlc.cpp` with `wxUSE_LIBVLC_LOG=1` defined.

Notes for working with libVLC on Windows:

* libVLC is built with MinGW against `msvcrt.dll`, while MSVC applications use the UCRT. **Never pass C runtime
  objects** such as `FILE*` to libVLC (e.g. `libvlc_log_set_file()`): the two runtimes do not share them and
  the application asserts or crashes. Use the `libvlc_log_set()` callback and write the file yourself.
* Command-line options such as `--file-logging` do nothing with libVLC, interfaces are not started.
* libVLC options can be passed to `libvlc_new()` in `InitializeLibVLC()`, e.g. `"--verbose=2"`, or per media
  with `libvlc_media_add_option()`.

---

## Known limitations

* **wxGTK, wxOSX and wxQt** support was written blind: never compiled or tested, and probably needs work (see
  `CreateControl()` and `CallLibVLCSafely()`). Other ports stop the compilation with `#error`. Define
  `wxUSE_MEDIACTRL_LIBVLC=0` to leave the backend out of a build; `wxEVT_MEDIA_LOAD_FAILED` is still defined
  then, so code binding it links.
* **libVLC 4** is not supported: it changed many of the APIs used here, and the code will not compile against it.
* `Load(uri, proxy)` passes the proxy to libVLC as the `:http-proxy` media option. This is **untested**, and
  libVLC 3's newer HTTP(S) module may ignore it and use the system proxy settings. Proxies with authentication
  are not supported.
* With wxGTK and wxQt on Linux, the backend uses X11 window IDs, so it does not work on Wayland. Run the
  application with XWayland: `GDK_BACKEND=x11` (wxGTK) or `QT_QPA_PLATFORM=xcb` (wxQt). With wxGTK on Wayland
  the backend logs an error saying so.
* No subtitle, audio track, chapter or snapshot API: `wxMediaCtrl` does not have one. Use libVLC directly if you
  need these (you would need access to the backend's `libvlc_media_player_t`).
* Errors are reported with `wxLogError()`, which shows a message box in GUI applications. Install your own
  `wxLog` target if you do not want that.

---

## The test application

This folder also contains a small test application (`libvlc-app.cpp`, `libvlc-frame.cpp/.h`) that exercises
the backend:

* **File** menu: Open File, Open URI (with a list of public test streams), recent media, Clear Log.
* **Playback** menu: play/pause (Ctrl+P or Space), stop (S), jump +/-10 s (Ctrl+Left/Right),
  volume (Ctrl+Up/Down), mute (M), playback speed from 0.25x to 4x (faster/slower with
  Ctrl+Shift+Up/Down, normal with Backspace). The speed is kept for the next media and shown in the status bar.
  Clicking the video plays or pauses; turn this off with **Click on Video Plays/Pauses** (the choice is saved).
* **Backend** menu: switch between all `wxMediaCtrl` backends linked into the application (on Windows libVLC,
  DirectShow and Windows Media Player), to compare their behaviour. The control is recreated with the new backend
  and the current media is reopened from the start. **Default** creates the control without a backend name, so
  `wxMediaCtrl` chooses one itself (DirectShow in our tests on Windows); the caption and the log show the backend
  it chose. The choice is saved; a backend that cannot be created is disabled in the menu. Clicking the video
  to play/pause was tested only with libVLC; the other backends' video windows may keep the clicks.
* Seek bar; buttons for play/pause, stop and jumping 10 s back and forward; a speed slider; a volume slider; a status
  bar and a log of all media events.
* Files can be dropped on the window, or passed on the command line: `wxTestLibVLC.exe <file-or-URI>`.