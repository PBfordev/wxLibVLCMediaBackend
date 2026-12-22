///////////////////////////////////////////////////////////////////////////////
// Name:        libvlc-app.cpp
// Purpose:     Test application for wxLibVLCMediaBackend
// Author:      PB
// Created:     2020-09-16
// Copyright:   (c) 2020-2026 PB
// Licence:     MIT licence
///////////////////////////////////////////////////////////////////////////////

#include <wx/wx.h>
#include "libvlc-frame.h"
#include "mediactrl_libvlc.h"


class MyApp : public wxApp
{
public:
    MyApp()
    {
        // the libVLC backend needs X11 on Linux
        wxLibVLCUseX11();
    }

    bool OnInit() override
    {
        // used by wxConfig to store the recent media list
        SetVendorName("PB");
        SetAppName("wxTestLibVLC");

        wxLog::AddTraceMask("mediactrllibvlc");
        // libVLC's own log, only if the backend is built with wxUSE_LIBVLC_LOG=1
        wxLog::AddTraceMask("libvlc");

        LibVLCFrame* frame = new LibVLCFrame(nullptr, "wxLibVLCMediaBackend Test");

        frame->Show();

        // optional media file or URI to open on startup
        if ( argc > 1 )
        {
            const wxString media = argv[1];

            frame->CallAfter([frame, media]() { frame->OpenMedia(media); });
        }
        return true;
    }
};

wxIMPLEMENT_APP(MyApp);
