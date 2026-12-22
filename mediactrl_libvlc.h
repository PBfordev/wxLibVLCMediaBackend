///////////////////////////////////////////////////////////////////////////////
// Name:        mediactrl_libvlc.h
// Purpose:     Public declarations of wxLibVLCMediaBackend
// Author:      PB
// Created:     2026-11-06
// Copyright:   (c) 2026 PB
// Licence:     MIT licence
///////////////////////////////////////////////////////////////////////////////

#ifndef MEDIACTRL_LIBVLC_H
#define MEDIACTRL_LIBVLC_H

#include <wx/mediactrl.h>

#if wxUSE_MEDIACTRL

#define wxMEDIABACKEND_LIBVLC wxT("wxLibVLCMediaBackend")

// Define as WXEXPORT / WXIMPORT when building / using the backend in a DLL.
#ifndef WXDLLIMPEXP_LIBVLC
    #define WXDLLIMPEXP_LIBVLC
#endif

// Sent by wxLibVLCMediaBackend when wxMediaCtrl::Load() returned true
// but the media could not be loaded later, while being parsed.
// wxEVT_MEDIA_LOADED is not sent in that case. Defined (but never sent) also
// when the backend is left out with wxUSE_MEDIACTRL_LIBVLC=0.
wxDECLARE_EXPORTED_EVENT(WXDLLIMPEXP_LIBVLC, wxEVT_MEDIA_LOAD_FAILED, wxMediaEvent);

// Call it in the constructor of your wxApp (later is too late), so that the
// backend works also for users with a Wayland desktop: libVLC 3 can show the video
// only in an X11 window. Makes GTK or Qt use X11 (i.e. XWayland there) by setting
// GDK_BACKEND or QT_QPA_PLATFORM, unless it is already set or there is no X server.
// Programs started by the application inherit the variable.
// Does nothing on Windows and macOS and when the backend is left out.
WXDLLIMPEXP_LIBVLC void wxLibVLCUseX11();

#endif // wxUSE_MEDIACTRL

#endif // MEDIACTRL_LIBVLC_H
