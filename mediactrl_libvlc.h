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

#endif // wxUSE_MEDIACTRL

#endif // MEDIACTRL_LIBVLC_H
