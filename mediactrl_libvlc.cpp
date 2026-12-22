///////////////////////////////////////////////////////////////////////////////
// Name:        mediactrl_libvlc.cpp
// Purpose:     wxMediaCtrl backend using libVLC
// Author:      PB
// Created:     2020-09-16
// Copyright:   (c) 2020-2026 PB
// Licence:     MIT licence
///////////////////////////////////////////////////////////////////////////////

//===========================================================================
//  DECLARATIONS
//===========================================================================

//---------------------------------------------------------------------------
// Pre-compiled header stuff
//---------------------------------------------------------------------------

// For compilers that support precompilation, includes "wx.h".
#include "wx/wxprec.h"

// define as 0 to leave the backend out of the build
#ifndef wxUSE_MEDIACTRL_LIBVLC
    #define wxUSE_MEDIACTRL_LIBVLC 1
#endif

// define as 1 to route libVLC's own (very verbose) log to wxLogTrace("libvlc")
#ifndef wxUSE_LIBVLC_LOG
    #define wxUSE_LIBVLC_LOG 0
#endif

#if wxUSE_MEDIACTRL

#include "wx/mediactrl.h"

#include "wx/utils.h"

#include "mediactrl_libvlc.h"

// Defined even when the backend is left out, so that the application's code
// binding it still links.
wxDEFINE_EVENT(wxEVT_MEDIA_LOAD_FAILED, wxMediaEvent);

void wxLibVLCUseX11()
{
#if wxUSE_MEDIACTRL_LIBVLC && !defined(__WINDOWS__) && !defined(__APPLE__)
  #if defined(__WXGTK__)
    const wxString name("GDK_BACKEND"), value("x11");
  #elif defined(__WXQT__)
    const wxString name("QT_QPA_PLATFORM"), value("xcb");
  #endif
  #if defined(__WXGTK__) || defined(__WXQT__)
    // Without an X server, the toolkit could not even start: leave its choice
    // alone then, CreateControl() reports the error.
    if ( !wxGetEnv(name, nullptr) && wxGetEnv("DISPLAY", nullptr) )
        wxSetEnv(name, value);
  #endif
#endif
}

#endif // wxUSE_MEDIACTRL

#if wxUSE_MEDIACTRL && wxUSE_MEDIACTRL_LIBVLC

#ifndef WX_PRECOMP
    #include "wx/app.h"
    #include "wx/log.h"
#endif

#include "wx/math.h"
#include "wx/module.h"

#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <thread>
#include <utility>
#include <vector>

// CallLibVLCSafely() depends on the operating system, not on the wxWidgets port
#ifdef __WINDOWS__
    #include "wx/msw/wrapwin.h"
#endif

#ifdef __APPLE__
    #include <CoreFoundation/CoreFoundation.h>
#endif


#if defined(__WXGTK__) && defined(__APPLE__)
    #error "wxLibVLCMediaBackend does not support wxGTK on macOS, use wxOSX"
#endif

#ifdef __WXOSX_IPHONE__
    #error "wxLibVLCMediaBackend does not support iOS"
#endif

#ifdef __WXGTK__
    #include <gtk/gtk.h>
    // libVLC 3 can only draw into an X11 window, see CreateControl()
    #ifdef GDK_WINDOWING_X11
        #include <gdk/gdkx.h>
    #endif
#endif

#ifdef __WXQT__
    #include <QtWidgets/QWidget>
    #if !defined(__WINDOWS__) && !defined(__APPLE__)
        #include <QtGui/QGuiApplication>
    #endif
#endif

#include <vlc/vlc.h>
#include <vlc/libvlc_version.h>

#include <atomic>

//---------------------------------------------------------------------------
// Other defines
//---------------------------------------------------------------------------

static const char* traceMaskCtrl = "mediactrllibvlc";

#if defined(__WXGTK__) && defined(GDK_WINDOWING_X11)
namespace
{

// libVLC requires XInitThreads() before any other Xlib call in the process
// (see libvlc_media_player_set_xwindow()), otherwise it does not use its Xlib
// based video outputs (e.g. OpenGL). libX11 1.8+ does it itself, older
// versions do not and neither does wxGTK (Qt 6 does). This runs before main(), so before
// GTK opens the display.
struct XlibThreadsInitializer
{
    XlibThreadsInitializer() { XInitThreads(); }
} s_xlibThreadsInitializer;

} // unnamed namespace
#endif // __WXGTK__ && GDK_WINDOWING_X11
#if wxUSE_LIBVLC_LOG
static const char* traceMaskLib = "libvlc";
#endif

/******************************************************************************
*
*  wxLibVLCMediaBackend declaration
*
******************************************************************************/

class wxLibVLCMediaBackend : public wxMediaBackendCommonBase
{
public:
    wxLibVLCMediaBackend();
    virtual ~wxLibVLCMediaBackend();

    virtual bool CreateControl(wxControl* ctrl, wxWindow* parent,
                               wxWindowID id,
                               const wxPoint& pos,
                               const wxSize& size,
                               long style,
                               const wxValidator& validator,
                               const wxString& name) override;

    virtual bool Play() override;
    virtual bool Pause() override;
    virtual bool Stop() override;

    virtual bool Load(const wxString& fileName) override;
    virtual bool Load(const wxURI& location) override;
    virtual bool Load(const wxURI& location, const wxURI& proxy) override;

    virtual wxMediaState GetState() override;

    virtual bool SetPosition(wxLongLong where) override;
    virtual wxLongLong GetPosition() override;
    virtual wxLongLong GetDuration() override;

    virtual wxSize GetVideoSize() const override;

    virtual double GetPlaybackRate() override;
    virtual bool SetPlaybackRate(double) override;

    virtual double GetVolume() override;
    virtual bool SetVolume(double) override;

    wxControl* GetControl() const { return m_ctrl; }
    bool IsMediaLoaded() const { return m_mediaLoaded; }

    // Set from libVLC's end or error notification. libVLC also reports "stopped"
    // when the input thread exits by itself and when we leave the ended or error
    // state with libvlc_media_player_stop(); both would only repeat what was already
    // reported, so they are ignored until Play(), Stop() or Load().
    void PrepareRewind() { m_rewinding = true; }
    bool IsRewinding() const { return m_rewinding; }

    // Calls func later on the GUI thread, unless another media was loaded meanwhile.
    // The handlers call libVLC, so if one comes while we wait for libVLC in
    // CallBlocking() (possible on macOS, see CallLibVLCSafely()), it is postponed
    // until the wait is over.
    void CallAfterForCurrentMedia(std::function<void()> func)
    {
        const unsigned generation = m_loadGeneration;

        m_ctrl->CallAfter([this, generation, func]()
        {
            if ( generation != m_loadGeneration )
                return;

            if ( m_inBlockingCall )
                m_postponedHandlers.push_back(func);
            else
                func();
        });
    }

    void FinishLoad();
    void LoadFailed(const wxString& reason);
    void MediaEnded();
    void PlaybackFailed();
    void PlaybackStarted();
    void PlaybackStopped();
    void VideoOutputChanged();
    void ApplyPendingVolume();
    void NoteEndReached() { m_endPending = true; }
    void NoteError() { m_errorPending = true; }
    void NoteVolume(double volume) { m_volume = wxClip(volume, 0., 1.); }
    void NoteAudioOutputDestroyed() { m_volumePending = true; }
    bool IsVolumePending() const { return m_volumePending; }

    // Sends wxEVT_MEDIA_STATECHANGED and then the given event right away. Called
    // from the event loop (see CallAfterForCurrentMedia()), so unlike queued
    // events, these cannot arrive after the application has loaded another media.
    void SendStateEventsNow(wxEventType type);
    // Intervals are measured with the monotonic clock: the wall clock may jump
    // when the system time is adjusted, which would make the estimate jump too.
    using Clock = std::chrono::steady_clock;
    static std::int64_t NowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                    Clock::now().time_since_epoch()).count();
    }

    void NoteBuffering() { m_lastBufferingMs = NowMs(); }

#ifdef __WXGTK__
    void XWindowRealized();
#endif

    static void Uninitialize();

    wxDECLARE_DYNAMIC_CLASS(wxLibVLCMediaBackend);
private:
    static libvlc_instance_t* ms_libVLCInstance;
    libvlc_media_player_t*    m_player{nullptr};
    // media we attached our media events to (retained), so we can detach them
    libvlc_media_t*           m_eventMedia{nullptr};
    // our callback is attached to m_eventMedia's libvlc_MediaParsedChanged
    // (detaching a callback that is not attached makes libVLC 3 abort)
    bool                      m_mediaEventAttached{false};
    // how many of PlayerEventTypes our callback is attached to, in that order
    size_t                    m_playerEventsAttached{0};

    // read on libVLC event threads, written on the main thread
    std::atomic<bool>         m_mediaLoaded{false};
    // set on libVLC event threads (end or error), cleared and read on the main
    // thread, also read on the thread calling libVLC's stop
    std::atomic<bool>         m_rewinding{false};
    // libVLC reported the end, MediaEnded() has not handled it and Play() was
    // not called since; set on libVLC event threads
    std::atomic<bool>         m_endPending{false};
    // the same for a playback error and PlaybackFailed()
    std::atomic<bool>         m_errorPending{false};
    // incremented for each loaded media and when the backend is being destroyed,
    // read on libVLC event threads
    std::atomic<unsigned>     m_loadGeneration{0};
    // last volume set by the application, or by the user in the system's audio
    // mixer; also written on libVLC event threads
    std::atomic<double>       m_volume{1.0};
    // m_volume could not be applied yet, libVLC has no audio output at the moment;
    // see ApplyPendingVolume(). Written on the main thread, also read on libVLC
    // event threads.
    // Starts true and is set again whenever libVLC destroys its audio output: a new
    // one starts at the volume last set by any of the application's controls
    // (DirectSound) or restored by the system's audio mixer (PulseAudio), while
    // GetVolume() returns m_volume.
    std::atomic<bool>         m_volumePending{true};

    // last rate set by the user, reported while in CallBlocking()
    double                    m_rate{1.0};

    // true while the GUI thread waits for libVLC in CallBlocking()
    bool                      m_inBlockingCall{false};
    // handlers which came while m_inBlockingCall was true, see CallAfterForCurrentMedia()
    std::vector<std::function<void()>> m_postponedHandlers;
    wxLongLong                m_lastDuration{0};
    // parsing the current media failed, see LoadFailed()
    bool                      m_loadFailed{false};
    // position requested while there was nothing playing, -1 if none
    wxLongLong                m_pendingStartPosition{-1};
    // Play() was called, but libVLC has not reported playing yet
    bool                      m_playRequested{false};
    // Pause() was called before libVLC reported playing, see PlaybackStarted()
    bool                      m_pendingPause{false};

    // position interpolation, see GetPosition(); a double, so that frequent
    // calls do not lose the fractions of milliseconds
    libvlc_time_t             m_lastLibVLCTime{-1};
    double                    m_positionMs{-1};
    Clock::time_point         m_positionStamp{};
    bool                      m_libVLCTimeAdvanced{false};
    // NowMs() of the last buffering notification, set on libVLC event threads
    std::atomic<std::int64_t> m_lastBufferingMs{std::numeric_limits<std::int64_t>::min()};

    void CallBlocking(const std::function<void()>& func);
    void StopLibVLC();
    bool HasInput() const;
    void SendEventNow(wxEventType type);

    void ResetPositionInterpolation()
    {
        m_lastLibVLCTime = -1;
        m_positionMs = -1;
        m_libVLCTimeAdvanced = false;
    }

    wxLongLong GetEstimatedPosition() const
    {
        return m_positionMs > 0 ? static_cast<wxLongLong_t>(m_positionMs) : 0;
    }

    bool AttachLibVLCEvents();
    void DetachLibVLCEvents();
    bool AttachMediaEvents(libvlc_media_t* media);
    // only stops the notifications, DetachMediaEvents() also releases the media
    void DetachMediaEventCallback();
    void DetachMediaEvents();

    bool DoLoad(const wxString& source, bool sourceIsLocalPath,
                const wxString& proxy = wxEmptyString);

#ifdef __WXGTK__
    // our "realize" handler of the control's widget, see CreateControl()
    unsigned long             m_realizeHandler{0};

    bool EnsureXWindow();
#endif

    static bool InitializeLibVLC();
};

wxIMPLEMENT_DYNAMIC_CLASS(wxLibVLCMediaBackend, wxMediaBackend);


libvlc_instance_t* wxLibVLCMediaBackend::ms_libVLCInstance{nullptr};


namespace
{

/******************************************************************************
*
* Callback for libVLC events
*
******************************************************************************/

void LibVLCEventCallBack(const libvlc_event_t* p_event, void* p_data)
{
    wxLibVLCMediaBackend* backend = reinterpret_cast<wxLibVLCMediaBackend*>(p_data);

    switch ( p_event->type )
    {
        // the backend's handlers send wxEVT_MEDIA_STATECHANGED before the event
        case libvlc_MediaPlayerPlaying:
            backend->CallAfterForCurrentMedia([backend]() {
                backend->PlaybackStarted();
            });
            break;
        case libvlc_MediaPlayerPaused:
            backend->CallAfterForCurrentMedia([backend]() {
                backend->SendStateEventsNow(wxEVT_MEDIA_PAUSE);
            });
            break;
        case libvlc_MediaPlayerStopped:
            // the end of the media or an error was already reported
            if ( backend->IsRewinding() )
                break;

            backend->CallAfterForCurrentMedia([backend]() {
                backend->PlaybackStopped();
            });
            break;
        case libvlc_MediaPlayerEndReached:
            backend->PrepareRewind();
            backend->NoteEndReached();
            backend->CallAfterForCurrentMedia([backend]() {
                backend->MediaEnded();
            });
            break;
        case libvlc_MediaPlayerEncounteredError:
            backend->PrepareRewind();
            backend->NoteError();
            backend->CallAfterForCurrentMedia([backend]() {
                backend->PlaybackFailed();
            });
            break;
        case libvlc_MediaPlayerBuffering:
            // the event, not the libvlc_Buffering state, which libVLC 3 does not use
            if ( p_event->u.media_player_buffering.new_cache < 100.f )
                backend->NoteBuffering();
            break;
        case libvlc_MediaPlayerVout:
            if ( p_event->u.media_player_vout.new_count > 0 )
            {
                backend->CallAfterForCurrentMedia([backend]() {
                    backend->VideoOutputChanged();
                });
            }
            break;
        case libvlc_MediaPlayerAudioVolume:
            // Also sent when libVLC creates its audio output, which it destroys
            // whenever the playback stops: the volume can be set again now.
            // -1 when the audio output is destroyed.
            if ( p_event->u.media_player_audio_volume.volume < 0.f )
            {
                backend->NoteAudioOutputDestroyed();
            }
            else if ( !backend->IsVolumePending() )
            {
                // may be changed also by the user in the system's audio mixer
                backend->NoteVolume(p_event->u.media_player_audio_volume.volume);
            }
            else
            {
                backend->CallAfterForCurrentMedia([backend]() {
                    backend->ApplyPendingVolume();
                });
            }
            break;
        case libvlc_MediaParsedChanged:
            if ( !backend->IsMediaLoaded() )
            {
                switch ( p_event->u.media_parsed_changed.new_status )
                {
                    case libvlc_media_parsed_status_done:
                    case libvlc_media_parsed_status_timeout:
                    case libvlc_media_parsed_status_skipped:
                        // After a timeout (e.g. a slow network stream) the media
                        // can still play, we just do not know its duration yet.
                        backend->CallAfterForCurrentMedia([backend]() {
                            backend->FinishLoad();
                        });
                        break;
                    case libvlc_media_parsed_status_failed:
                        backend->CallAfterForCurrentMedia([backend]() {
                            backend->LoadFailed(_("Could not parse the media."));
                        });
                        break;
                    default:
                        break;
                }
            }
            break;
    }
    wxLogTrace(traceMaskCtrl, "LibVLCEventCallBack: %s", libvlc_event_type_name(p_event->type));

}



/******************************************************************************
*
* Calls a libVLC function which may close the video output, without deadlocking.
*
* On Windows, libVLC's video output creates its window as a child of our control,
* but in its own thread. When the video output closes, that thread sends
* (i.e., synchronously) messages to our window, so if the GUI thread is blocked
* waiting for libVLC (e.g., in libvlc_media_player_release()), both threads wait
* for each other forever. Therefore we call libVLC from a worker thread and
* meanwhile process only the messages sent to the GUI thread's windows.
*
* Posted messages (timers, input, wx pending events) are not processed, but sent
* ones are, and wxWidgets turns some of them (WM_SIZE, WM_ACTIVATE, ...) into wx
* events, so application handlers can run here. The worker may hold libVLC's locks
* meanwhile, so the backend must not call libVLC from such a handler, which is
* what CallBlocking() and the m_inBlockingCall checks are for. This depends on
* Windows only, so it is used with any wxWidgets port there (e.g. wxQt).
*
* On macOS (never tested), libVLC's video output does some of its work on the
* main thread and waits for it, e.g. when it closes, which is why VLCKit stops
* the player from a background thread. So we call libVLC from a worker thread
* and keep running the main run loop meanwhile. Unlike on Windows, this handles
* all the run loop's sources, including user input and possibly queued wx events,
* so any application code may run meanwhile; the m_inBlockingCall checks still
* protect the backend, and its own queued handlers are postponed until the call
* is over (see CallAfterForCurrentMedia()), but nothing protects it from being
* destroyed meanwhile (e.g. by wxWidgets' delayed destruction of a closed window).
*
* Elsewhere (X11), libVLC's video output uses its own connection to the X server
* and does not need our thread, so libVLC is called directly.
*
******************************************************************************/

void CallLibVLCSafely(const std::function<void()>& func)
{
#if defined(__WINDOWS__)
    // Signalled by the worker when it is done. The thread's own handle cannot be
    // used: std::thread::native_handle() is not a HANDLE with every standard
    // library (e.g. it is a pthread_t with libstdc++ using winpthreads).
    HANDLE const doneEvent = ::CreateEvent(nullptr, TRUE, FALSE, nullptr);

    if ( !doneEvent )
    {
        wxLogLastError("CreateEvent");
        func();
        return;
    }

    std::thread worker([&func, doneEvent]()
    {
        func();
        ::SetEvent(doneEvent);
    });

    for ( ;; )
    {
        const DWORD result = ::MsgWaitForMultipleObjects(1, &doneEvent, FALSE, INFINITE, QS_SENDMESSAGE);

        if ( result != WAIT_OBJECT_0 + 1 )
            break; // the worker finished (or the wait failed)

        // dispatches pending sent messages only, removes nothing from the queue
        MSG msg;
        ::PeekMessage(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }

    worker.join();
    ::CloseHandle(doneEvent);
#elif defined(__APPLE__)
    // set by the worker, which also wakes up our run loop
    std::atomic<bool> done{false};
    CFRunLoopRef const runLoop = CFRunLoopGetCurrent();

    std::thread worker([&func, &done, runLoop]()
    {
        func();
        done = true;
        CFRunLoopWakeUp(runLoop);
    });

    // the timeout only covers a wake-up sent just before we started waiting
    while ( !done )
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.1, true);

    worker.join();
#else
    func();
#endif
}


#if wxUSE_LIBVLC_LOG
void LibVLCLog(void* WXUNUSED(data), int WXUNUSED(level),
               const libvlc_log_t* WXUNUSED(ctx), const char* fmt, va_list args)
{
    // libVLC logs a lot, do not format messages nobody sees
    if ( !wxLog::IsAllowedTraceMask(traceMaskLib) )
        return;

    // Not wxString::FormatV(): it may format with the wide CRT function
    // (e.g. on Windows), where "%s" would take libVLC's UTF-8 char* strings
    // for wchar_t* ones.
    char buf[1024];
    va_list argsCopy;
    va_copy(argsCopy, args);
    const int len = std::vsnprintf(buf, sizeof(buf), fmt, argsCopy);
    va_end(argsCopy);
    if ( len < 0 )
        return;

    wxString message;
    if ( static_cast<size_t>(len) < sizeof(buf) )
    {
        message = wxString::FromUTF8(buf, len);
    }
    else
    {
        std::vector<char> longBuf(len + 1);
        std::vsnprintf(longBuf.data(), longBuf.size(), fmt, args);
        message = wxString::FromUTF8(longBuf.data(), len);
    }

    // the message must not be used as a format string, it may contain '%'
    wxLogTrace(traceMaskLib, "%s", message);
}
#endif // wxUSE_LIBVLC_LOG

} // unnamed namespace



/******************************************************************************
*
* Needed to set the window for media player which can be done only
* after GTK widget for m_mediaCtrl was realized.
*
******************************************************************************/

#ifdef __WXGTK__
namespace
{

// tested with wxGTK 3 (GTK 3) on X11 (XWayland), never with wxGTK 2
void SetPlayerXWindow(GtkWidget* widget, libvlc_media_player_t* mediaPlayer)
{
    GdkWindow* window = gtk_widget_get_window(widget);
    wxCHECK_RET(window, "The libVLC backend's widget has no GdkWindow.");

#ifndef GDK_WINDOWING_X11
    wxUnusedVar(mediaPlayer);
#else
#ifdef __WXGTK3__
    // CreateControl() checked that the display is an X11 one
    wxCHECK_RET(GDK_IS_X11_WINDOW(window), "The libVLC backend's widget has no X11 window.");
#endif

    // libVLC opens its own connection to the X server, it must see the window
    gdk_display_flush(gtk_widget_get_display(widget));
    libvlc_media_player_set_xwindow(mediaPlayer, GDK_WINDOW_XID(window));
#endif // GDK_WINDOWING_X11
}

} // unnamed namespace

extern "C" {
static void realize_callback(GtkWidget* WXUNUSED(widget), wxLibVLCMediaBackend* backend)
{
    backend->XWindowRealized();
}

} // extern "C"

#endif // #ifdef __WXGTK__

/******************************************************************************
*
*  wxLibVLCMediaBackend implementation
*
******************************************************************************/

wxLibVLCMediaBackend::wxLibVLCMediaBackend()
{
}

wxLibVLCMediaBackend::~wxLibVLCMediaBackend()
{
#ifdef __WXGTK__
    // the handler has a pointer to us
    if ( m_realizeHandler && m_ctrl )
        g_signal_handler_disconnect(m_ctrl->m_wxwindow, m_realizeHandler);
#endif

    // No new notifications from now on: detaching waits for those being
    // delivered right now.
    if ( m_player )
        DetachLibVLCEvents();
    DetachMediaEventCallback();

    // Callbacks still queued for the control must do nothing now: they may be
    // processed while we wait for libVLC below (on macOS, see CallLibVLCSafely()).
    // Only now, a notification delivered before would have queued its callback
    // with the new value.
    ++m_loadGeneration;

    // nothing must use the player after it is released
    m_volumePending = false;

    DetachMediaEvents();

    if ( m_player )
    {
        // Not CallBlocking(): it would queue the handlers postponed meanwhile
        // again, for a backend that no longer exists then.
        libvlc_media_player_t* player = m_player;
        m_inBlockingCall = true;
        CallLibVLCSafely([player]() { libvlc_media_player_release(player); });
        m_postponedHandlers.clear();
    }
}

void wxLibVLCMediaBackend::CallBlocking(const std::function<void()>& func)
{
    m_inBlockingCall = true;
    CallLibVLCSafely(func);
    m_inBlockingCall = false;

    // queue the handlers postponed meanwhile again, in their original order
    std::vector<std::function<void()>> postponed;
    postponed.swap(m_postponedHandlers);
    for ( auto& handler : postponed )
        CallAfterForCurrentMedia(std::move(handler));

    // SetVolume() may have been called meanwhile (see CallLibVLCSafely())
    if ( m_volumePending )
        CallAfterForCurrentMedia([this]() { ApplyPendingVolume(); });
}

void wxLibVLCMediaBackend::StopLibVLC()
{
    // synchronous, may close the video output
    libvlc_media_player_t* player = m_player;
    CallBlocking([player]() { libvlc_media_player_stop(player); });
}

bool wxLibVLCMediaBackend::HasInput() const
{
    const libvlc_state_t state = libvlc_media_player_get_state(m_player);

    return state == libvlc_Opening || state == libvlc_Buffering
           || state == libvlc_Playing || state == libvlc_Paused;
}

void wxLibVLCMediaBackend::SendEventNow(wxEventType type)
{
    wxMediaEvent event(type, m_ctrl->GetId());

    m_ctrl->GetEventHandler()->ProcessEvent(event);
}

void wxLibVLCMediaBackend::SendStateEventsNow(wxEventType type)
{
    const unsigned generation = m_loadGeneration;

    SendEventNow(wxEVT_MEDIA_STATECHANGED);

    // the handler may have loaded another media
    if ( generation == m_loadGeneration )
        SendEventNow(type);
}

namespace
{

wxString GetLibVLCErrorMessage()
{
    // set per thread, NULL if there was no error
    const char* message = libvlc_errmsg();

    return message ? wxString::FromUTF8(message) : wxString(_("unknown error"));
}

// Returns the path in the form libVLC understands.
wxString GetPathForLibVLC(const wxString& path)
{
#ifdef __WINDOWS__
    // Unlike Windows itself, libVLC 3 takes only backslashes for separators
    // there: it refuses "C:/dir/file" and "C:file" and makes a wrong URL from
    // "/dir/file" and "\dir\file". A full path has none of these forms.
    const DWORD size = ::GetFullPathNameW(path.wc_str(), 0, nullptr, nullptr);
    if ( size )
    {
        std::vector<wchar_t> fullPath(size);
        const DWORD length = ::GetFullPathNameW(path.wc_str(), size, fullPath.data(), nullptr);
        if ( length && length < size )
            return wxString(fullPath.data(), length);
    }
#endif
    return path;
}

} // unnamed namespace

bool wxLibVLCMediaBackend::CreateControl(wxControl* ctrl, wxWindow* parent,
                                         wxWindowID id,
                                         const wxPoint& pos,
                                         const wxSize& size,
                                         long style,
                                         const wxValidator& validator,
                                         const wxString& name)
{
    // Do what can fail first: when returning false, wxMediaCtrl may try
    // another backend and the control's window must not exist yet.

    // libVLC 3 can only draw into an X11 window (on Linux and other Unix
    // systems), it has no way to draw into a Wayland surface of ours
#if defined(__WXGTK__)
  #ifdef GDK_WINDOWING_X11
    #ifdef __WXGTK3__
    const bool isX11 = GDK_IS_X11_DISPLAY(gtk_widget_get_display(parent->m_widget));
    #else
    const bool isX11 = true; // GTK 2 only supports X11 here
    #endif
  #else
    const bool isX11 = false;
  #endif
    if ( !isX11 )
    {
        wxLogError(_("The libVLC media backend needs X11, run the application with GDK_BACKEND=x11."));
        return false;
    }
#elif defined(__WXQT__) && !defined(__WINDOWS__) && !defined(__APPLE__)
    if ( QGuiApplication::platformName() != QLatin1String("xcb") )
    {
        wxLogError(_("The libVLC media backend needs X11, run the application with QT_QPA_PLATFORM=xcb."));
        return false;
    }
#endif

    // logs the reason itself
    if ( !InitializeLibVLC() )
        return false;

    m_player = libvlc_media_player_new(ms_libVLCInstance);
    if ( !m_player )
    {
        wxLogError(_("Could not create a libVLC media player."));
        return false;
    }

#ifdef __WINDOWS__
    // The volume of libVLC's default audio output on Windows (mmdevice) is that
    // of the whole application: setting it for one control would change it for
    // all of them and for the application's other sounds too. DirectSound has
    // a volume for each player, like the audio outputs on the other platforms.
    // If its plugin was not deployed, the default one is used.
    if ( libvlc_audio_output_set(m_player, "directsound") != 0 )
        wxLogTrace(traceMaskCtrl, "libVLC has no DirectSound audio output, the volume is shared by the whole application.");
#endif

    // The notifications use it and may come, from libVLC's threads, as soon as
    // they are attached, e.g. the one about the volume.
    m_ctrl = wxStaticCast(ctrl, wxMediaCtrl);

    if ( !AttachLibVLCEvents() )
    {
        libvlc_media_player_release(m_player);
        m_player = nullptr;
        return false;
    }

    // Otherwise libVLC handles the mouse and keyboard in its video window
    // itself and the application never gets them while a video is shown.
    libvlc_video_set_mouse_input(m_player, 0);
    libvlc_video_set_key_input(m_player, 0);

    if ( !ctrl->wxControl::Create(parent, id, pos, size,
                            (style & ~(wxBORDER_MASK | wxHSCROLL | wxVSCROLL))
                                | wxBORDER_NONE | wxCLIP_CHILDREN,
                            validator, name) )
    {
        return false;
    }

    m_ctrl->SetBackgroundColour(*wxBLACK);

#if defined(__WXMSW__)
    libvlc_media_player_set_hwnd(m_player, m_ctrl->GetHandle());
#elif defined(__WXGTK__)
    // tested with wxGTK 3 (GTK 3) on X11 (XWayland), never with wxGTK 2

#ifndef __WXGTK3__
    // deprecated and without effect for native windows in GTK 3
    gtk_widget_set_double_buffered(m_ctrl->m_wxwindow, FALSE);
#endif

    // The X window exists only once the widget is realized, and it changes if
    // the widget is realized again (e.g. reparented). Disconnected in our dtor.
    m_realizeHandler = g_signal_connect(m_ctrl->m_wxwindow, "realize",
                                        G_CALLBACK(realize_callback), this);
    if ( gtk_widget_get_realized(m_ctrl->m_wxwindow) )
        SetPlayerXWindow(m_ctrl->m_wxwindow, m_player);
#elif defined(__WXOSX__)
    // !!! never tested !!!

    // GetHandle() is the control's NSView (UIView on iOS), libVLC adds its
    // video view to it as a subview
    libvlc_media_player_set_nsobject(m_player, m_ctrl->GetHandle());
#elif defined(__WXQT__)
    // tested with wxQt 6 on X11 (XWayland), never on Windows and macOS

    // libVLC needs the platform's native window, winId() creates it if needed.
    // Unlike with wxGTK, it stays the same when the control is reparented.
    QWidget* const widget = m_ctrl->GetHandle();
    const WId nativeWindow = widget->winId();

    #if defined(__WINDOWS__)
        libvlc_media_player_set_hwnd(m_player, reinterpret_cast<void*>(nativeWindow));
    #elif defined(__APPLE__)
        libvlc_media_player_set_nsobject(m_player, reinterpret_cast<void*>(nativeWindow));
    #else
        // X11 only: on Wayland there is no X window, run the application
        // with QT_QPA_PLATFORM=xcb (XWayland) there
        libvlc_media_player_set_xwindow(m_player, static_cast<uint32_t>(nativeWindow));
    #endif
#else
    #error "This wxWidgets port is not supported by wxLibVLCMediaBackend"
#endif

    return true;
}

bool wxLibVLCMediaBackend::Load(const wxString& fileName)
{
    return DoLoad(fileName, true);
}

bool wxLibVLCMediaBackend::Load(const wxURI& location)
{
    return DoLoad(location.BuildURI(), false);
}

bool wxLibVLCMediaBackend::Load(const wxURI& location,
                                const wxURI& proxy)
{
    return DoLoad(location.BuildURI(), false, proxy.BuildURI());
}

bool wxLibVLCMediaBackend::DoLoad(const wxString& source, bool sourceIsLocalPath,
                                  const wxString& proxy)
{
    wxCHECK(m_player, false);

    if ( m_inBlockingCall )
        return false;

    static const libvlc_media_parse_flag_t parseFlags = libvlc_media_parse_flag_t(libvlc_media_parse_local | libvlc_media_parse_network);

    // Create the new media first: if that fails, the current one stays loaded.
    libvlc_media_t* media = nullptr;

    if ( sourceIsLocalPath )
    {
        media = libvlc_media_new_path(ms_libVLCInstance, GetPathForLibVLC(source).ToUTF8());
    }
    else
    {
        media = libvlc_media_new_location(ms_libVLCInstance, source.ToUTF8());
        // untested, libVLC 3's HTTPS module may use only the system proxy
        if ( media && !proxy.empty() )
            libvlc_media_add_option(media, wxString::Format(":http-proxy=%s", proxy).ToUTF8());
    }

    if ( !media )
    {
        wxLogError(_("Could not create a libVLC media.\nlibVLC error message: %s"),
                   GetLibVLCErrorMessage());
        return false;
    }

    m_mediaLoaded = false;
    m_loadFailed = false;
    m_endPending = false;
    m_errorPending = false;
    m_pendingStartPosition = -1;
    m_playRequested = false;
    m_pendingPause = false;
    ResetPositionInterpolation();
    DetachMediaEvents();

    // Replacing the media stops the current one, which may close the video output.
    // libVLC's notifications for the old media are dropped, see below.
    libvlc_media_player_t* player = m_player;
    CallBlocking([player, media]() { libvlc_media_player_set_media(player, media); });
    libvlc_media_release(media);

    // from now on, anything still queued for the previous media is obsolete
    ++m_loadGeneration;
    m_rewinding = false;

    // the notification of the audio output, if queued, was dropped just now
    ApplyPendingVolume();

    media = libvlc_media_player_get_media(m_player);
    if ( !media )
    {
        wxLogTrace(traceMaskCtrl, "libvlc_media_player_get_media() returned nullptr.");
        return false;
    }

    // AttachMediaEvents() takes over the reference from libvlc_media_player_get_media()
    if ( !AttachMediaEvents(media) )
        return false;

    // we need to parse to have duration accessible
    // and we also use the parsed event to consider the media loaded
    if ( libvlc_media_parse_with_options(media, parseFlags, -1) == -1 )
    {
        wxLogTrace(traceMaskCtrl, "libvlc_media_parse_with_options() returned -1.");
        return false;
    }

    return true;
}

void wxLibVLCMediaBackend::DetachMediaEventCallback()
{
    if ( !m_eventMedia || !m_mediaEventAttached )
        return;

    // the event manager exists, we attached the callback to it
    libvlc_event_detach(libvlc_media_event_manager(m_eventMedia),
                        libvlc_MediaParsedChanged, LibVLCEventCallBack, this);
    m_mediaEventAttached = false;
}

bool wxLibVLCMediaBackend::AttachMediaEvents(libvlc_media_t* media)
{
    wxASSERT(!m_eventMedia);

    libvlc_event_manager_t* em = libvlc_media_event_manager(media);
    if ( !em )
    {
        wxLogTrace(traceMaskCtrl, "libvlc_media_event_manager() returned nullptr, cannot attach the media events.");
        libvlc_media_release(media);
        return false;
    }

    m_eventMedia = media;

    if ( libvlc_event_attach(em, libvlc_MediaParsedChanged, LibVLCEventCallBack, this) != 0 )
    {
        wxLogTrace(traceMaskCtrl, "libvlc_event_attach() failed for libvlc_MediaParsedChanged.");
        return false;
    }

    m_mediaEventAttached = true;
    return true;
}

void wxLibVLCMediaBackend::DetachMediaEvents()
{
    if ( !m_eventMedia )
        return;

    DetachMediaEventCallback();

    // A slow (network) parse would keep libVLC's preparser busy and delay
    // parsing the next media. 0 means that the parsing has not finished.
    if ( libvlc_media_get_parsed_status(m_eventMedia) == 0 )
    {
        libvlc_media_t* media = m_eventMedia;
        CallBlocking([media]() { libvlc_media_parse_stop(media); });
    }

    libvlc_media_release(m_eventMedia);
    m_eventMedia = nullptr;
}

void wxLibVLCMediaBackend::FinishLoad()
{
    // already loaded (e.g. a duplicate parsed notification)
    if ( m_mediaLoaded )
        return;

    if ( !m_eventMedia || libvlc_media_get_state(m_eventMedia) == libvlc_Error )
    {
        wxLogTrace(traceMaskCtrl, "The media could not be loaded, there is no media or it is in the error state.");
        LoadFailed(_("Could not load the media."));
        return;
    }

    // Do not check the media's tracks here: for some formats and for playlists,
    // parsing succeeds without providing any. If the media really cannot be
    // played, libVLC reports an error after Play(), see PlaybackFailed().

    m_mediaLoaded = true;
    NotifyMovieSizeChanged();

    // We are already called from the event loop. Unlike a queued event, this
    // one cannot arrive only after the application has loaded another media.
    SendEventNow(wxEVT_MEDIA_LOADED);
}

void wxLibVLCMediaBackend::LoadFailed(const wxString& reason)
{
    m_mediaLoaded = false;
    // wxMediaCtrl still considers the media loaded, as Load() returned true,
    // and would let Play() try it, only to fail with another error
    m_loadFailed = true;
    wxLogError("%s", reason);
    SendEventNow(wxEVT_MEDIA_LOAD_FAILED);
}

void wxLibVLCMediaBackend::MediaEnded()
{
    // Play() was called after libVLC reported the end, e.g. the user pressed
    // Play just then: the media is playing again, so it has not ended for us.
    if ( !m_endPending )
        return;

    m_playRequested = false;
    m_pendingPause = false;

    const unsigned generation = m_loadGeneration;

    // Vetoable, like in the other backends. If vetoed, libVLC stays in its ended
    // state, which Play() and Stop() take care of, and m_rewinding stays set, so
    // that libVLC's own "stopped" notification is not reported.
    if ( !SendStopEvent() )
        return;

    // the handler loaded another media, e.g. the next one in a playlist
    if ( generation != m_loadGeneration )
        return;

    // the handler played the media again, e.g. to loop it: do not stop it
    if ( !m_endPending )
        return;

    m_endPending = false;

    // like other wxMediaCtrl backends, rewind to the start:
    // libVLC would stay at the end position otherwise
    Stop();
    SendStateEventsNow(wxEVT_MEDIA_FINISHED);
}

void wxLibVLCMediaBackend::PlaybackFailed()
{
    // Play() was called after libVLC reported the error and started a new
    // playback, which must not be stopped now
    if ( !m_errorPending )
        return;

    m_errorPending = false;

    wxLogError(_("Could not play the media."));

    // leave libVLC's error state, so that the media can be played again
    Stop();
    SendStateEventsNow(wxEVT_MEDIA_STOP);
}

void wxLibVLCMediaBackend::PlaybackStarted()
{
    m_playRequested = false;

    // usually too early, libVLC creates its audio output only a bit later
    ApplyPendingVolume();

    if ( m_pendingStartPosition >= 0 )
    {
        wxLongLong where = m_pendingStartPosition;

        // libVLC 3 seeking to the very end (or past it) when the playback has
        // just started plays from the start without a picture and never ends,
        // just before the end it ends the playback as it should
        const wxLongLong length = GetDuration();
        if ( length > 0 && where >= length )
            where = length - 1;

        m_pendingStartPosition = -1;
        ResetPositionInterpolation();
        libvlc_media_player_set_time(m_player, where.GetValue());
    }

    if ( m_pendingPause )
    {
        m_pendingPause = false;

        // only now libVLC knows whether the media can be paused
        if ( libvlc_media_player_can_pause(m_player) )
            libvlc_media_player_set_pause(m_player, 1);
        else
            wxLogTrace(traceMaskCtrl, "This media cannot be paused, ignoring the earlier Pause().");
    }

    SendStateEventsNow(wxEVT_MEDIA_PLAY);
}

void wxLibVLCMediaBackend::ApplyPendingVolume()
{
    if ( !m_volumePending || m_inBlockingCall )
        return;

    // pending again once libVLC destroys the audio output
    if ( libvlc_audio_set_volume(m_player, wxRound(m_volume * 100)) == 0 )
    {
        m_volumePending = false;
        wxLogTrace(traceMaskCtrl, "The volume set while there was no audio output was applied.");
    }
}

void wxLibVLCMediaBackend::PlaybackStopped()
{
    // e.g. stopped while it was still opening
    m_playRequested = false;
    m_pendingPause = false;

    SendStateEventsNow(wxEVT_MEDIA_STOP);
}

void wxLibVLCMediaBackend::VideoOutputChanged()
{
    // the size of the video becomes known only now
    NotifyMovieSizeChanged();
}

#ifdef __WXGTK__
// The control has its X window only once its widget is realized, which GTK does
// when it is first shown, e.g. not on a notebook page not selected yet. Without
// the window, libVLC would show the video in a top level window of its own.
// The other ports have the native window since the control was created.
bool wxLibVLCMediaBackend::EnsureXWindow()
{
    GtkWidget* const widget = m_ctrl->m_wxwindow;

    if ( gtk_widget_get_realized(widget) )
        return true;

    // GTK can realize only widgets inside a top level window
    if ( !gtk_widget_is_toplevel(gtk_widget_get_toplevel(widget)) )
        return false;

    // realizes the parents too, realize_callback() gives the window to libVLC
    gtk_widget_realize(widget);
    return gtk_widget_get_realized(widget) != FALSE;
}

// The control got its X window: the first one or, when it was reparented (e.g.
// a floated wxAUI pane), a new one, the previous one was destroyed then.
void wxLibVLCMediaBackend::XWindowRealized()
{
    SetPlayerXWindow(m_ctrl->m_wxwindow, m_player);

    // libVLC uses the new window only for a new video output. If a video is
    // being played, turn its track off and on again to get one.
    if ( m_playRequested || !HasInput() )
        return;

    const int track = libvlc_video_get_track(m_player);
    if ( track < 0 )
        return; // no video

    const wxLongLong position = GetPosition();

    libvlc_video_set_track(m_player, -1);
    libvlc_video_set_track(m_player, track);

    // Otherwise the picture would appear only with the next key frame and, when
    // paused, not at all.
    if ( libvlc_media_player_is_seekable(m_player) )
        SetPosition(position);
}
#endif // __WXGTK__

bool wxLibVLCMediaBackend::Play()
{
    wxCHECK(m_player, false);

    if ( m_inBlockingCall )
        return false;

    // wxEVT_MEDIA_LOAD_FAILED was sent, playing would only fail again
    if ( m_loadFailed )
    {
        wxLogTrace(traceMaskCtrl, "Play() ignored, the media could not be loaded.");
        return false;
    }

#ifdef __WXGTK__
    if ( !EnsureXWindow() )
    {
        wxLogTrace(traceMaskCtrl, "Play() ignored, the control is not in a top level window.");
        return false;
    }
#endif

    // Playing again needs a new input thread, but libVLC keeps the old one in
    // these states, e.g. when the application vetoed the stop at the end.
    // Keeps the pending start position.
    const libvlc_state_t state = libvlc_media_player_get_state(m_player);
    if ( state == libvlc_Ended || state == libvlc_Error )
    {
        m_rewinding = true;
        StopLibVLC();
    }

    // The end or the error, if any, is over: report the new playback's stop.
    // An end or error not handled yet is not reported at all, see MediaEnded()
    // and PlaybackFailed().
    m_rewinding = false;
    m_endPending = false;
    m_errorPending = false;

    m_pendingPause = false;
    if ( !HasInput() )
        m_playRequested = true;

    // time spent paused or stopped must not count, see GetPosition()
    m_positionStamp = Clock::now();

    const int result = libvlc_media_player_play(m_player);

    if ( result == 0 )
        return true;

    m_playRequested = false;
    wxLogTrace(traceMaskCtrl, "libvlc_media_player_play() returned %d.", result);
    return false;
}

bool wxLibVLCMediaBackend::Pause()
{
    wxCHECK(m_player, false);

    if ( m_inBlockingCall )
        return false;

    // Still opening: libVLC does not know yet whether the media can be paused,
    // so pause when it starts playing, see PlaybackStarted().
    if ( m_playRequested )
    {
        m_pendingPause = true;
        return true;
    }

    // libVLC would stop a media which cannot be paused, e.g. a live stream
    if ( !libvlc_media_player_can_pause(m_player) )
    {
        wxLogTrace(traceMaskCtrl, "This media cannot be paused.");
        return false;
    }

    GetPosition(); // bring the estimated position up to date

    // libvlc_media_player_pause() toggles, this always pauses
    libvlc_media_player_set_pause(m_player, 1);
    return true;
}

bool wxLibVLCMediaBackend::Stop()
{
    wxCHECK(m_player, false);

    if ( m_inBlockingCall )
        return false;

    const bool playRequested = m_playRequested;

    m_pendingStartPosition = -1;
    m_playRequested = false;
    m_pendingPause = false;
    ResetPositionInterpolation();

    const libvlc_state_t state = libvlc_media_player_get_state(m_player);

    if ( playRequested && !m_rewinding )
    {
        // Play() was called, but libVLC has not reported playing yet. Its state
        // may not even say "opening" yet (libVLC's input thread sets it), so
        // it cannot tell whether there is anything to stop: stop it anyway.
        // libVLC reports "stopped" only if its state was not "stopped" already,
        // so ignore its notification and report the stop ourselves, the same
        // way as when it is stopped while opening.
        m_rewinding = true;
        StopLibVLC();
        CallAfterForCurrentMedia([this]() { PlaybackStopped(); });
    }
    else if ( state != libvlc_NothingSpecial && state != libvlc_Stopped )
    {
        StopLibVLC();
    }
    // Otherwise there is nothing to stop. libVLC would still report "stopped" for
    // a media that was loaded but never played, while no other backend sends a
    // stop event then.

    // a stop after the end or an error, already reported, is over now
    m_rewinding = false;
    return true;
}

bool wxLibVLCMediaBackend::SetPosition(wxLongLong where)
{
    wxCHECK(m_player, false);

    if ( m_inBlockingCall )
        return false;

    // e.g. wxMediaCtrl::Seek() relative to the current position
    if ( where < 0 )
        where = 0;

    // libVLC ignores seeking when nothing is playing: do it when the playback
    // starts, see PlaybackStarted(). If it is already being started for an
    // earlier request, only the latest request counts.
    if ( m_pendingStartPosition >= 0 || !HasInput() )
    {
        m_pendingStartPosition = where;
        return true;
    }

    // keeps m_libVLCTimeAdvanced: the playback is running, so we may need
    // to keep estimating the position after the seek as well
    m_lastLibVLCTime = -1;
    libvlc_media_player_set_time(m_player, where.GetValue());
    return true;
}

// libVLC 3 updates the playback time only about every 250 ms, so between the
// updates we estimate the position from the elapsed time, which makes it advance
// smoothly. This also covers libVLC 3 not updating the time at all for a while
// although the media keeps playing, e.g. for some network MP4s: the whole file is
// demuxed early and the input clock, which the time is taken from, no longer
// advances. The estimate is replaced with libVLC's time whenever that changes.
wxLongLong wxLibVLCMediaBackend::GetPosition()
{
    wxCHECK(m_player, 0);

    if ( m_inBlockingCall )
        return GetEstimatedPosition();

    if ( m_pendingStartPosition >= 0 )
        return m_pendingStartPosition;

    const libvlc_time_t vlcTime = libvlc_media_player_get_time(m_player);
    const Clock::time_point now = Clock::now();

    // -1 when nothing is playing, other backends return 0 then
    if ( vlcTime < 0 )
    {
        ResetPositionInterpolation();
        return 0;
    }

    if ( vlcTime != m_lastLibVLCTime )
    {
        if ( m_lastLibVLCTime >= 0 )
            m_libVLCTimeAdvanced = true;

        m_lastLibVLCTime = vlcTime;
        m_positionMs = static_cast<double>(vlcTime);
        m_positionStamp = now;
        return vlcTime;
    }

    const std::chrono::duration<double, std::milli> elapsed = now - m_positionStamp;
    m_positionStamp = now;

    // Do not estimate before the playback really started (the time stays at 0
    // while the media is opening), while paused or while buffering.
    if ( !m_libVLCTimeAdvanced
         || libvlc_media_player_get_state(m_player) != libvlc_Playing
         || m_lastBufferingMs > NowMs() - 500 ) // not "now - last", it overflows for the initial value
        return GetEstimatedPosition();

    // nor for live streams, nothing would limit the estimate
    const libvlc_time_t length = libvlc_media_player_get_length(m_player);
    if ( length <= 0 )
        return GetEstimatedPosition();

    m_positionMs += elapsed.count() * libvlc_media_player_get_rate(m_player);
    if ( m_positionMs > length )
        m_positionMs = static_cast<double>(length);

    return GetEstimatedPosition();
}

double wxLibVLCMediaBackend::GetVolume()
{
    wxCHECK(m_player, 0.);

    if ( m_inBlockingCall || m_volumePending )
        return m_volume;

    // libvlc volume is in percents, -1 means there is no audio output (yet)
    const int volume = libvlc_audio_get_volume(m_player);

    if ( volume < 0 )
        return m_volume;

    return volume / 100.;
}

bool wxLibVLCMediaBackend::SetVolume(double dVolume)
{
    wxCHECK(m_player, false);

    m_volume = wxClip(dVolume, 0., 1.);

    // libVLC has an audio output only while playing (and in a player that has
    // not played yet), its volume can be set only then. Otherwise remember the
    // volume and set it as soon as libVLC creates the audio output again,
    // see the libvlc_MediaPlayerAudioVolume notification.
    m_volumePending = true;
    ApplyPendingVolume();

    return true;
}

wxLongLong wxLibVLCMediaBackend::GetDuration()
{
    wxCHECK(m_player, 0);

    if ( m_inBlockingCall )
        return m_lastDuration;

    libvlc_time_t length = libvlc_media_player_get_length(m_player);

    // the player knows the length only while playing, the parsed media always
    if ( length <= 0 && m_eventMedia )
        length = libvlc_media_get_duration(m_eventMedia);

    m_lastDuration = length > 0 ? length : 0;
    return m_lastDuration;
}

wxMediaState wxLibVLCMediaBackend::GetState()
{
    wxCHECK(m_player, wxMEDIASTATE_STOPPED);

    if ( m_inBlockingCall )
        return wxMEDIASTATE_STOPPED;

    // paused while opening, see Pause()
    if ( m_pendingPause )
        return wxMEDIASTATE_PAUSED;

    // Play() was called, libVLC may not even report opening yet
    if ( m_playRequested )
        return wxMEDIASTATE_PLAYING;

    const libvlc_state_t state = libvlc_media_player_get_state(m_player);

    // opening and buffering happen after Play(), report them as playing
    // so that the user can pause and the UI does not flip to "stopped"
    if ( state == libvlc_Playing || state == libvlc_Opening || state == libvlc_Buffering )
        return wxMEDIASTATE_PLAYING;

    if ( state == libvlc_Paused )
        return wxMEDIASTATE_PAUSED;

    return wxMEDIASTATE_STOPPED;
}

double wxLibVLCMediaBackend::GetPlaybackRate()
{
    wxCHECK(m_player, 1);

    if ( m_inBlockingCall )
        return m_rate;

    // the requested rate, libVLC does not tell whether the media really uses it
    return libvlc_media_player_get_rate(m_player);
}

bool wxLibVLCMediaBackend::SetPlaybackRate(double dRate)
{
    wxCHECK(m_player, false);

    // libVLC 3 cannot play backwards
    if ( dRate <= 0 || m_inBlockingCall )
        return false;

    GetPosition(); // the time estimated so far was at the old rate

    // Succeeds even for media whose rate cannot be changed (e.g. live streams),
    // libVLC then keeps playing at the normal rate.
    if ( libvlc_media_player_set_rate(m_player, static_cast<float>(dRate)) != 0 )
        return false;

    m_rate = dRate;
    return true;
}

wxSize wxLibVLCMediaBackend::GetVideoSize() const
{
    wxCHECK(m_player, wxSize());

    if ( !IsMediaLoaded() || m_inBlockingCall )
        return wxSize();

    unsigned width = 0, height = 0;
    const int result = libvlc_video_get_size(m_player, 0, &width, &height);

    // fails while there is no video (yet), e.g. for audio-only media
    // One pixel of the video is one pixel of the screen with all ports, also
    // with those where wxWidgets' sizes are in larger units on a high DPI display
    if ( result == 0 )
        return m_ctrl->FromPhys(wxSize(width, height));

    return wxSize();
}

namespace
{

// the media player's notifications LibVLCEventCallBack() handles
const libvlc_event_type_t PlayerEventTypes[] =
{
    libvlc_MediaPlayerPlaying,
    libvlc_MediaPlayerPaused,
    libvlc_MediaPlayerStopped,
    libvlc_MediaPlayerEndReached,
    libvlc_MediaPlayerEncounteredError,
    libvlc_MediaPlayerBuffering,
    libvlc_MediaPlayerVout,
    libvlc_MediaPlayerAudioVolume,
};

} // unnamed namespace

bool wxLibVLCMediaBackend::AttachLibVLCEvents()
{
    wxCHECK(m_player, false);

    libvlc_event_manager_t* libVLCEventManger = libvlc_media_player_event_manager(m_player);
    if ( !libVLCEventManger )
    {
        wxLogTrace(traceMaskCtrl, "libvlc_media_player_event_manager() returned nullptr, cannot attach the events.");
        wxLogError(_("Could not set up the libVLC media player events."));
        return false;
    }

    for ( const libvlc_event_type_t type : PlayerEventTypes )
    {
        // fails only when out of memory
        if ( libvlc_event_attach(libVLCEventManger, type, LibVLCEventCallBack, this) != 0 )
        {
            wxLogTrace(traceMaskCtrl, "libvlc_event_attach() failed for %s.", libvlc_event_type_name(type));
            wxLogError(_("Could not set up the libVLC media player events."));
            DetachLibVLCEvents(); // the ones attached so far
            return false;
        }

        ++m_playerEventsAttached;
    }

    wxLogTrace(traceMaskCtrl, "libVLC events were attached.");
    return true;
}

void wxLibVLCMediaBackend::DetachLibVLCEvents()
{
    wxCHECK_RET(m_player, "Cannot detach libVLC events with null m_player");

    libvlc_event_manager_t* libVLCEventManger = libvlc_media_player_event_manager(m_player);
    if ( !libVLCEventManger )
    {
        wxLogTrace(traceMaskCtrl, "libvlc_media_player_event_manager() returned nullptr, cannot detach the events.");
        return;
    }

    // only those attached: detaching a callback that is not attached makes libVLC 3 abort
    for ( size_t i = 0; i < m_playerEventsAttached; ++i )
        libvlc_event_detach(libVLCEventManger, PlayerEventTypes[i], LibVLCEventCallBack, this);
    m_playerEventsAttached = 0;

    wxLogTrace(traceMaskCtrl, "libVLC events were detached.");
}

void wxLibVLCMediaBackend::Uninitialize()
{
    if ( ms_libVLCInstance )
    {
        libvlc_release(ms_libVLCInstance);
        wxLogTrace(traceMaskCtrl, "libVLC instance was released.");
        ms_libVLCInstance = nullptr;
    }
}

bool wxLibVLCMediaBackend::InitializeLibVLC()
{
    if ( ms_libVLCInstance )
        return true;

    ms_libVLCInstance = libvlc_new(0, nullptr);
    if ( !ms_libVLCInstance )
    {
        wxLogError(_("Could not initialize libVLC."));
        return false;
    }

    // The name the system's audio mixer shows for the application's sound on
    // Linux, "VLC media player" otherwise. The HTTP user agent stays libVLC's.
    if ( wxTheApp )
        libvlc_set_user_agent(ms_libVLCInstance, wxTheApp->GetAppDisplayName().ToUTF8(), nullptr);

    // libvlc_new() succeeds also when libVLC finds none of its plugins, but
    // then every media fails to load as if it were not valid. With the plugins,
    // there is always an audio output or a video filter.
    libvlc_audio_output_t* outputs = libvlc_audio_output_list_get(ms_libVLCInstance);
    libvlc_module_description_t* filters = outputs ? nullptr : libvlc_video_filter_list_get(ms_libVLCInstance);
    const bool hasPlugins = outputs || filters;
    if ( outputs )
        libvlc_audio_output_list_release(outputs);
    if ( filters )
        libvlc_module_description_list_release(filters);
    if ( !hasPlugins )
    {
        libvlc_release(ms_libVLCInstance);
        ms_libVLCInstance = nullptr;
        wxLogError(_("libVLC found none of its plugins, check that they are installed with it."));
        return false;
    }

    // build time: the SDK headers; run time: the DLL actually loaded, e.g. "3.0.23 Vetinari"
    wxLogTrace(traceMaskCtrl, "libVLC instance was created (libVLC version: built with %d.%d.%d.%d, running %s).",
               LIBVLC_VERSION_MAJOR, LIBVLC_VERSION_MINOR, LIBVLC_VERSION_REVISION, LIBVLC_VERSION_EXTRA,
               wxString::FromUTF8(libvlc_get_version()));
#if wxUSE_LIBVLC_LOG
    libvlc_log_set(ms_libVLCInstance, LibVLCLog, nullptr);
#endif

    return true;
}


class wxLibVLCMediaBackendModule : public wxModule
{
public:
    // No dependency on wxOleInitModule: libVLC initializes COM itself in the
    // threads that need it, and the dependency would make the application fail
    // to start with wxUSE_OLE=0.

    virtual bool OnInit() override
    {
        return true;
    }

    virtual void OnExit() override
    {
        wxLibVLCMediaBackend::Uninitialize();
    }

private:
    wxDECLARE_DYNAMIC_CLASS(wxLibVLCMediaBackendModule);
};

wxIMPLEMENT_DYNAMIC_CLASS(wxLibVLCMediaBackendModule, wxModule);


// Allow the user code to use wxFORCE_LINK_MODULE() to ensure that this object
// file is not discarded by the linker.
#include "wx/link.h"
wxFORCE_LINK_THIS_MODULE(wxmediabackend_libvlc)

#endif // wxUSE_MEDIACTRL