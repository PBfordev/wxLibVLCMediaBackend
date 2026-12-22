///////////////////////////////////////////////////////////////////////////////
// Name:        libvlc-frame.cpp
// Purpose:     Implementation of test frame for wxLibVLCMediaBackend
// Author:      PB
// Created:     2020-09-16
// Copyright:   (c) 2020-2026 PB
// Licence:     MIT licence
///////////////////////////////////////////////////////////////////////////////

#include <wx/wx.h>
#include <wx/aboutdlg.h>
#include <wx/artprov.h>
#include <wx/bmpbuttn.h>
#include <wx/choicdlg.h>
#include <wx/config.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/math.h>
#include <wx/mediactrl.h>
#include <wx/slider.h>
#include <wx/splitter.h>
#include <wx/textdlg.h>
#include <wx/uri.h>
#include <wx/utils.h>

#include <algorithm>

#ifdef __WXMSW__
    #include <wx/msw/wrapcctl.h>
#endif

#include "libvlc-frame.h"
#include "mediactrl_libvlc.h"

namespace
{

// speeds offered in the Playback Speed menu, Faster/Slower step through them
const double PlaybackRates[] = { 0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 4.0 };

wxString FormatRate(double rate)
{
    return wxString::Format("%gx", rate);
}

// Simple monochrome icons, 24x24 viewbox
const char* const svgPlay =
    R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">)"
    R"(<path d="M7 4.5v15l12.5-7.5z" fill="#303030"/></svg>)";

const char* const svgPause =
    R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">)"
    R"(<path d="M6 4.5h4.5v15H6zM13.5 4.5H18v15h-4.5z" fill="#303030"/></svg>)";

const char* const svgStop =
    R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">)"
    R"(<path d="M5.5 5.5h13v13h-13z" fill="#303030"/></svg>)";

const char* const svgJumpBack =
    R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">)"
    R"(<path d="M11.5 6v12L3.5 12zM20.5 6v12l-8-6z" fill="#303030"/></svg>)";

const char* const svgJumpForward =
    R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">)"
    R"(<path d="M12.5 6v12l8-6zM3.5 6v12l8-6z" fill="#303030"/></svg>)";

const char* const svgVolume =
    R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">)"
    R"(<path d="M3 9h4l5-5v16l-5-5H3z" fill="#303030"/>)"
    R"(<path d="M15 8.5a5 5 0 0 1 0 7M17.5 5.5a9 9 0 0 1 0 13" stroke="#303030" stroke-width="2" fill="none" stroke-linecap="round"/></svg>)";

const char* const svgMuted =
    R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">)"
    R"(<path d="M3 9h4l5-5v16l-5-5H3z" fill="#303030"/>)"
    R"(<path d="M15.5 9l6 6M21.5 9l-6 6" stroke="#c03030" stroke-width="2" fill="none" stroke-linecap="round"/></svg>)";

wxBitmapBundle IconFromSVG(const char* svg)
{
    return wxBitmapBundle::FromSVG(svg, wxSize(20, 20));
}

const char* const configRecentGroup = "/RecentMedia";

// wxMediaCtrl does not tell which backend it uses, which matters when it was
// created without a backend name and chose one itself
class BackendAwareMediaCtrl : public wxMediaCtrl
{
public:
    wxString GetBackendClassName() const
    {
        return m_imp ? wxString(m_imp->GetClassInfo()->GetClassName()) : wxString();
    }
};

} // unnamed namespace


/******************************************************************************
*
*  Construction
*
******************************************************************************/

LibVLCFrame::LibVLCFrame(wxWindow* parent, const wxString& title)
    : wxFrame(parent, wxID_ANY, title), m_frameTitle(title)
{
#ifdef __WXMSW__
    SetIcon(wxICON(appIcon));
#endif

    m_playBmp   = IconFromSVG(svgPlay);
    m_pauseBmp  = IconFromSVG(svgPause);
    m_stopBmp   = IconFromSVG(svgStop);
    m_jumpBackBmp    = IconFromSVG(svgJumpBack);
    m_jumpForwardBmp = IconFromSVG(svgJumpForward);
    m_volumeBmp = IconFromSVG(svgVolume);
    m_mutedBmp  = IconFromSVG(svgMuted);

    CreateMenuBar();
    CreateControls();
    SyncRadioMenuItems();
    UpdateTitle();

    CreateStatusBar(2);
    const int statusWidths[] = { FromDIP(120), -1 };
    SetStatusWidths(2, statusWidths);
    // menu help goes to the second field, the timer keeps updating the first one
    SetStatusBarPane(1);

    m_updatePositionInfoTimer.Bind(wxEVT_TIMER, &LibVLCFrame::OnUpdatePositionInfo, this);

#ifdef __WXQT__
    // wxQt never sends wxEVT_CHAR_HOOK. Instead, Qt passes the keys a control
    // does not use to its parents, up to the frame. The log uses Space to scroll.
    Bind(wxEVT_KEY_DOWN, &LibVLCFrame::OnCharHook, this);
    m_logCtrl->Bind(wxEVT_KEY_DOWN, &LibVLCFrame::OnCharHook, this);
#else
    Bind(wxEVT_CHAR_HOOK, &LibVLCFrame::OnCharHook, this);
#endif

    DragAcceptFiles(true);
    Bind(wxEVT_DROP_FILES, &LibVLCFrame::OnDropFiles, this);

    LoadRecentMedia();

    SetClientSize(FromDIP(wxSize(1024, 720)));

    ClearMediaInfo();
    UpdateStatusBar();
    LogMessage("Ready. Open media from the File menu or drop a file on the window.");
}

LibVLCFrame::~LibVLCFrame()
{
    // The media control is destroyed after us, and the libVLC backend may run
    // the event loop meanwhile (on macOS), so the timer must not use it then.
    m_updatePositionInfoTimer.Stop();
}

void LibVLCFrame::CreateMenuBar()
{
    wxMenu* fileMenu = new wxMenu;

    wxMenuItem* item = fileMenu->Append(wxID_OPEN, "&Open File...\tCtrl+O", "Open a local media file");
    item->SetBitmap(wxArtProvider::GetBitmapBundle(wxART_FILE_OPEN, wxART_MENU));
    fileMenu->Append(ID_OPEN_URI, "Open &URI...\tCtrl+U", "Open a network stream");

    m_recentMenu = new wxMenu;
    fileMenu->AppendSubMenu(m_recentMenu, "&Recent Media", "Reopen recently played media");

    fileMenu->AppendSeparator();
    fileMenu->Append(ID_CLEAR_LOG, "Clear &Log\tCtrl+L", "Clear the event log");
    fileMenu->AppendSeparator();
    item = fileMenu->Append(wxID_EXIT, "E&xit\tAlt+F4", "Quit the application");
    item->SetBitmap(wxArtProvider::GetBitmapBundle(wxART_QUIT, wxART_MENU));

    wxMenu* playbackMenu = new wxMenu;

    // Space is handled in OnCharHook() instead of being an accelerator,
    // so that it still presses a focused button
    playbackMenu->Append(ID_PLAY_PAUSE, "&Play/Pause\tCtrl+P", "Play or pause (also Space)");
    playbackMenu->Append(ID_STOP, "&Stop\tS");
    playbackMenu->AppendSeparator();
    playbackMenu->Append(ID_JUMP_BACK, "Jump &Back 10 s\tCtrl+Left");
    playbackMenu->Append(ID_JUMP_FORWARD, "Jump &Forward 10 s\tCtrl+Right");
    playbackMenu->AppendSeparator();
    playbackMenu->Append(ID_VOLUME_UP, "Volume &Up\tCtrl+Up");
    playbackMenu->Append(ID_VOLUME_DOWN, "Volume &Down\tCtrl+Down");
    playbackMenu->AppendCheckItem(ID_MUTE, "&Mute\tM");
    playbackMenu->AppendSeparator();

    // Ctrl+Shift+arrows rather than VLC's [ and ], which need AltGr on many keyboard layouts
    static_assert(ID_RATE_LAST - ID_RATE_FIRST + 1 == WXSIZEOF(PlaybackRates),
                  "one menu ID per playback rate");
    wxMenu* rateMenu = new wxMenu;
    rateMenu->Append(ID_RATE_FASTER, "&Faster\tCtrl+Shift+Up");
    rateMenu->Append(ID_RATE_SLOWER, "&Slower\tCtrl+Shift+Down");
    rateMenu->Append(ID_RATE_NORMAL, "&Normal Speed\tBackspace");
    rateMenu->AppendSeparator();
    for ( size_t i = 0; i < WXSIZEOF(PlaybackRates); ++i )
        rateMenu->AppendRadioItem(ID_RATE_FIRST + static_cast<int>(i), FormatRate(PlaybackRates[i]));
    playbackMenu->AppendSubMenu(rateMenu, "Playback Sp&eed");
    playbackMenu->AppendSeparator();

    m_clickPlayPause = wxConfigBase::Get()->ReadBool(ClickPlayPauseConfigKey, true);
    playbackMenu->AppendCheckItem(ID_CLICK_PLAY_PAUSE, "&Click on Video Plays/Pauses",
                                  "Clicking the video toggles playback")->Check(m_clickPlayPause);

    m_backends = FindMediaBackends();
    wxMenu* backendMenu = new wxMenu;
    // no separator after it, it would start a new radio group
    backendMenu->AppendRadioItem(ID_BACKEND_DEFAULT, "&Default",
                                 "Let wxMediaCtrl choose the backend, as when it is created without a backend name");
    for ( size_t i = 0; i < m_backends.size(); ++i )
    {
        backendMenu->AppendRadioItem(ID_BACKEND_FIRST + static_cast<int>(i),
                                     GetBackendDisplayName(m_backends[i]),
                                     wxString::Format("Play media with %s", m_backends[i]));
    }

    wxMenu* helpMenu = new wxMenu;
    helpMenu->Append(wxID_ABOUT, "&About...");

    wxMenuBar* menuBar = new wxMenuBar;
    menuBar->Append(fileMenu, "&File");
    menuBar->Append(playbackMenu, "&Playback");
    menuBar->Append(backendMenu, "&Backend");
    menuBar->Append(helpMenu, "&Help");
    SetMenuBar(menuBar);

    // GTK does not take a letter without modifiers as a menu accelerator (see
    // gtk_accelerator_valid()), so "S" and "M" from the menu would do nothing
    // there. The frame's own accelerators work the same with all ports but wxQt:
    // Qt takes the letters from the menu, and a key assigned twice is ambiguous
    // for it and does nothing.
#ifndef __WXQT__
    wxAcceleratorEntry accels[] =
    {
        { wxACCEL_NORMAL, 'S', ID_STOP },
        { wxACCEL_NORMAL, 'M', ID_MUTE },
    };
    SetAcceleratorTable(wxAcceleratorTable(WXSIZEOF(accels), accels));
#endif // !__WXQT__

    Bind(wxEVT_MENU, &LibVLCFrame::OnFileOpen, this, wxID_OPEN);
    Bind(wxEVT_MENU, &LibVLCFrame::OnURIOpen, this, ID_OPEN_URI);
    Bind(wxEVT_MENU, &LibVLCFrame::OnRecentMedia, this, ID_RECENT_FIRST, ID_RECENT_LAST);
    Bind(wxEVT_MENU, &LibVLCFrame::OnClearRecentMedia, this, ID_CLEAR_RECENT);
    Bind(wxEVT_MENU, &LibVLCFrame::OnClearLog, this, ID_CLEAR_LOG);
    Bind(wxEVT_MENU, &LibVLCFrame::OnExit, this, wxID_EXIT);
    Bind(wxEVT_MENU, &LibVLCFrame::OnAbout, this, wxID_ABOUT);

    Bind(wxEVT_MENU, &LibVLCFrame::OnPlayPause, this, ID_PLAY_PAUSE);
    Bind(wxEVT_MENU, &LibVLCFrame::OnStop, this, ID_STOP);
    Bind(wxEVT_MENU, &LibVLCFrame::OnJump, this, ID_JUMP_BACK, ID_JUMP_FORWARD);
    Bind(wxEVT_MENU, &LibVLCFrame::OnVolumeStep, this, ID_VOLUME_UP, ID_VOLUME_DOWN);
    Bind(wxEVT_MENU, &LibVLCFrame::OnMute, this, ID_MUTE);
    Bind(wxEVT_MENU, &LibVLCFrame::OnToggleClickPlayPause, this, ID_CLICK_PLAY_PAUSE);
    Bind(wxEVT_MENU, &LibVLCFrame::OnRateStep, this, ID_RATE_FASTER, ID_RATE_SLOWER);
    Bind(wxEVT_MENU, &LibVLCFrame::OnRateNormal, this, ID_RATE_NORMAL);
    Bind(wxEVT_MENU, &LibVLCFrame::OnRatePreset, this, ID_RATE_FIRST, ID_RATE_LAST);

    Bind(wxEVT_MENU, &LibVLCFrame::OnSelectBackend, this, ID_BACKEND_DEFAULT, ID_BACKEND_LAST);

    Bind(wxEVT_UPDATE_UI, &LibVLCFrame::OnUpdatePlaybackUI, this, ID_PLAY_PAUSE, ID_RATE_LAST);
    Bind(wxEVT_UPDATE_UI, &LibVLCFrame::OnUpdateBackendUI, this, ID_BACKEND_DEFAULT, ID_BACKEND_LAST);
}

void LibVLCFrame::CreateControls()
{
    m_splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                      wxSP_LIVE_UPDATE | wxSP_3DSASH);
    m_splitter->SetMinimumPaneSize(FromDIP(80));
    // when the frame is resized, the video gets the extra space
    m_splitter->SetSashGravity(1.0);

    // Top pane: video and the playback controls

    wxPanel*    playerPanel = new wxPanel(m_splitter);
    wxBoxSizer* playerSizer = new wxBoxSizer(wxVERTICAL);

    // the backend chosen last time (empty for the default), or libVLC, or any other that works
    wxArrayString candidates;
    // logged once the log exists, to see what the start was based on
    const bool hasSavedChoice = wxConfigBase::Get()->HasEntry(BackendConfigKey);
    const wxString savedChoice = wxConfigBase::Get()->Read(BackendConfigKey, wxMEDIABACKEND_LIBVLC);
    candidates.push_back(savedChoice);
    candidates.push_back(wxMEDIABACKEND_LIBVLC);
    for ( const wxString& backend : m_backends )
        candidates.push_back(backend);

    for ( const wxString& backend : candidates )
    {
        if ( m_failedBackends.Index(backend) != wxNOT_FOUND )
            continue;

        m_mediaCtrl = CreateMediaCtrl(playerPanel, backend, m_backendName);
        if ( m_mediaCtrl )
        {
            m_backendChoice = backend;
            break;
        }

        // logged once the log exists
        m_failedBackends.push_back(backend);
    }
    if ( !m_mediaCtrl )
        wxLogFatalError("No wxMediaCtrl backend could be created.");

    playerSizer->Add(m_mediaCtrl, wxSizerFlags(1).Expand());

    // position row: elapsed time, seek slider, length
    wxBoxSizer* positionSizer = new wxBoxSizer(wxHORIZONTAL);
    const wxSize timeLabelSize = playerPanel->GetTextExtent("00:00:00") + FromDIP(wxSize(8, 0));

    m_mediaPosInfo = new wxStaticText(playerPanel, wxID_ANY, "", wxDefaultPosition, timeLabelSize,
                                      wxALIGN_CENTRE_HORIZONTAL | wxST_NO_AUTORESIZE);
    positionSizer->Add(m_mediaPosInfo, wxSizerFlags().CenterVertical().Border(wxLEFT));

    m_mediaPosSlider = new wxSlider(playerPanel, wxID_ANY, 0, 0, 1);
    m_mediaPosSlider->SetToolTip("Seek");
    m_mediaPosSlider->Bind(wxEVT_SCROLL_THUMBTRACK, &LibVLCFrame::OnSeekTrack, this);
    m_mediaPosSlider->Bind(wxEVT_SCROLL_CHANGED, &LibVLCFrame::OnSeekChanged, this);
    m_mediaPosSlider->Bind(wxEVT_LEFT_DOWN, &LibVLCFrame::OnSeekMouseDown, this);
    m_mediaPosSlider->Bind(wxEVT_LEFT_UP, &LibVLCFrame::OnSeekMouseUp, this);
    positionSizer->Add(m_mediaPosSlider, wxSizerFlags(1).CenterVertical().Border(wxLEFT | wxRIGHT));

    m_mediaLenInfo = new wxStaticText(playerPanel, wxID_ANY, "", wxDefaultPosition, timeLabelSize,
                                      wxALIGN_CENTRE_HORIZONTAL | wxST_NO_AUTORESIZE);
    positionSizer->Add(m_mediaLenInfo, wxSizerFlags().CenterVertical().Border(wxRIGHT));

    playerSizer->Add(positionSizer, wxSizerFlags().Expand().Border(wxTOP, FromDIP(4)));

    // buttons row: play/pause, stop, jump back/forward, speed ... mute, volume
    wxBoxSizer* buttonsSizer = new wxBoxSizer(wxHORIZONTAL);

    m_playPauseBtn = new wxBitmapButton(playerPanel, ID_PLAY_PAUSE, m_playBmp);
    m_playPauseBtn->Bind(wxEVT_BUTTON, &LibVLCFrame::OnPlayPause, this);
    buttonsSizer->Add(m_playPauseBtn, wxSizerFlags().Border(wxLEFT | wxRIGHT));

    m_stopBtn = new wxBitmapButton(playerPanel, ID_STOP, m_stopBmp);
    m_stopBtn->SetToolTip("Stop (S)");
    m_stopBtn->Bind(wxEVT_BUTTON, &LibVLCFrame::OnStop, this);
    buttonsSizer->Add(m_stopBtn, wxSizerFlags().Border(wxRIGHT));

    // the same IDs as the menu items, so OnUpdatePlaybackUI() enables them too
    m_jumpBackBtn = new wxBitmapButton(playerPanel, ID_JUMP_BACK, m_jumpBackBmp);
    m_jumpBackBtn->SetToolTip("Jump back 10 s (Ctrl+Left)");
    m_jumpBackBtn->Bind(wxEVT_BUTTON, &LibVLCFrame::OnJump, this);
    buttonsSizer->Add(m_jumpBackBtn, wxSizerFlags().Border(wxLEFT, FromDIP(8)));

    m_jumpForwardBtn = new wxBitmapButton(playerPanel, ID_JUMP_FORWARD, m_jumpForwardBmp);
    m_jumpForwardBtn->SetToolTip("Jump forward 10 s (Ctrl+Right)");
    m_jumpForwardBtn->Bind(wxEVT_BUTTON, &LibVLCFrame::OnJump, this);
    buttonsSizer->Add(m_jumpForwardBtn, wxSizerFlags().Border(wxLEFT | wxRIGHT));

    // playback speed: one slider position per PlaybackRates entry
    buttonsSizer->Add(new wxStaticText(playerPanel, wxID_ANY, "Speed:"),
                      wxSizerFlags().CenterVertical().Border(wxLEFT, FromDIP(8)));
    m_rateSlider = new wxSlider(playerPanel, wxID_ANY, 0, 0, static_cast<int>(WXSIZEOF(PlaybackRates)) - 1,
                                wxDefaultPosition, FromDIP(wxSize(100, -1)));
    m_rateSlider->SetToolTip("Playback speed (Ctrl+Shift+Up / Ctrl+Shift+Down, Backspace for normal)");
    m_rateSlider->SetPageSize(1);
    m_rateSlider->Bind(wxEVT_SLIDER, &LibVLCFrame::OnRateSlider, this);
    buttonsSizer->Add(m_rateSlider, wxSizerFlags().CenterVertical());

    m_rateInfo = new wxStaticText(playerPanel, wxID_ANY, "", wxDefaultPosition,
                                  playerPanel->GetTextExtent(FormatRate(0.25)) + FromDIP(wxSize(4, 0)),
                                  wxST_NO_AUTORESIZE);
    buttonsSizer->Add(m_rateInfo, wxSizerFlags().CenterVertical().Border(wxRIGHT));
    UpdateRateControls();

    buttonsSizer->AddStretchSpacer(1);

    m_muteBtn = new wxBitmapButton(playerPanel, ID_MUTE, m_volumeBmp, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    m_muteBtn->SetToolTip("Mute (M)");
    m_muteBtn->Bind(wxEVT_BUTTON, &LibVLCFrame::OnMute, this);
    buttonsSizer->Add(m_muteBtn, wxSizerFlags().CenterVertical());

    m_volumeSlider = new wxSlider(playerPanel, wxID_ANY, 80, 0, 100, wxDefaultPosition, FromDIP(wxSize(140, -1)));
    m_volumeSlider->SetToolTip("Volume (Ctrl+Up / Ctrl+Down)");
    m_volumeSlider->Bind(wxEVT_SLIDER, &LibVLCFrame::OnUserChangeVolume, this);
    buttonsSizer->Add(m_volumeSlider, wxSizerFlags().CenterVertical());

    m_volumeInfo = new wxStaticText(playerPanel, wxID_ANY, "", wxDefaultPosition,
                                    playerPanel->GetTextExtent("100%") + FromDIP(wxSize(4, 0)),
                                    wxALIGN_RIGHT | wxST_NO_AUTORESIZE);
    buttonsSizer->Add(m_volumeInfo, wxSizerFlags().CenterVertical().Border(wxRIGHT));

    playerSizer->Add(buttonsSizer, wxSizerFlags().Expand().Border(wxTOP | wxBOTTOM, FromDIP(4)));

    playerPanel->SetSizer(playerSizer);

    // Bottom pane: event log

    m_logCtrl = new wxTextCtrl(m_splitter, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                               wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2 | wxTE_DONTWRAP);
    m_logCtrl->SetFont(wxFontInfo().Family(wxFONTFAMILY_TELETYPE));
#if wxCHECK_VERSION(3, 3, 4)
    // A text control keeps keys like S, M or Backspace for editing, so the menu
    // shortcuts using them would not work while it has focus. The log is
    // read-only, so let the menu have them.
    m_logCtrl->Bind(wxEVT_ACCELERATOR_KEY, [](wxAcceleratorKeyEvent& evt) { evt.UseAccelerator(); });
#endif

    // negative position is measured from the bottom
    m_splitter->SplitHorizontally(playerPanel, m_logCtrl, -FromDIP(170));

    UpdateVolumeInfo();

    if ( hasSavedChoice )
    {
        LogMessage(wxString::Format("Saved backend choice: %s (%s)", GetBackendDisplayName(savedChoice),
                                    savedChoice.empty() ? wxString("empty") : savedChoice));
    }
    else
    {
        LogMessage("No saved backend choice, trying libVLC first.");
    }

    for ( const wxString& backend : m_failedBackends )
        LogMessage(wxString::Format("The %s could not be created.", DescribeBackend(backend)));
    LogMessage(wxString::Format("Using the %s", DescribeBackend(m_backendName)));
}


/******************************************************************************
*
*  Media backends
*
******************************************************************************/

wxArrayString LibVLCFrame::FindMediaBackends()
{
    // the same classes wxMediaCtrl tries when created without a backend name
    wxArrayString backends;

    for ( auto it = wxClassInfo::begin_classinfo(); it != wxClassInfo::end_classinfo(); ++it )
    {
        const wxClassInfo* classInfo = *it;

        if ( classInfo->IsKindOf(wxCLASSINFO(wxMediaBackend))
             && classInfo != wxCLASSINFO(wxMediaBackend)
             && classInfo->IsDynamic() )
        {
            backends.push_back(classInfo->GetClassName());
        }
    }

    std::sort(backends.begin(), backends.end(), [](const wxString& a, const wxString& b)
        { return GetBackendDisplayName(a).CmpNoCase(GetBackendDisplayName(b)) < 0; });

    // the menu has a limited number of IDs
    const size_t maxBackends = ID_BACKEND_LAST - ID_BACKEND_FIRST + 1;
    if ( backends.size() > maxBackends )
        backends.resize(maxBackends);

    return backends;
}

wxString LibVLCFrame::GetBackendDisplayName(const wxString& className)
{
    static const struct
    {
        const char* className;
        const char* displayName;
    } names[] =
    {
        { "wxLibVLCMediaBackend",     "libVLC" },
        { "wxAMMediaBackend",         "DirectShow" },
        { "wxWMP10MediaBackend",      "Windows Media Player" },
        { "wxQTMediaBackend",         "QuickTime" },
        { "wxMCIMediaBackend",        "MCI" },
        { "wxGStreamerMediaBackend",  "GStreamer" },
        { "wxRealPlayerMediaBackend", "RealPlayer" },
    };

    // only in messages about the menu choice, a created control knows its backend
    if ( className.empty() )
        return "default";

    for ( const auto& name : names )
    {
        if ( className == name.className )
            return name.displayName;
    }

    return className;
}

wxString LibVLCFrame::DescribeBackend(const wxString& className)
{
    if ( className.empty() )
        return "default backend";

    return wxString::Format("%s backend (%s)", GetBackendDisplayName(className), className);
}

wxMediaCtrl* LibVLCFrame::CreateMediaCtrl(wxWindow* parent, const wxString& backend, wxString& backendUsed)
{
    BackendAwareMediaCtrl* ctrl = new BackendAwareMediaCtrl;

    // with an empty backend name, wxMediaCtrl tries the backends until one works
    if ( !ctrl->Create(parent, wxID_ANY, wxString(), wxDefaultPosition, wxDefaultSize,
                       wxFULL_REPAINT_ON_RESIZE, backend) )
    {
        delete ctrl;
        return nullptr;
    }

    backendUsed = ctrl->GetBackendClassName();

    // do not let the video size dictate the window layout
    ctrl->SetMinSize(FromDIP(wxSize(320, 180)));
    ctrl->Bind(wxEVT_PAINT, &LibVLCFrame::OnPaintMediaCtrl, this);
    // The libVLC backend turns off libVLC's own mouse handling, so clicks on the
    // video arrive here. Other backends may show the video in a window of their
    // own, which keeps the clicks.
    ctrl->Bind(wxEVT_LEFT_DOWN, &LibVLCFrame::OnMediaCtrlLeftDown, this);
    ctrl->Bind(wxEVT_LEFT_DCLICK, &LibVLCFrame::OnMediaCtrlLeftDown, this);
    ctrl->Bind(wxEVT_MEDIA_LOADED, &LibVLCFrame::OnMediaLoaded, this);
    ctrl->Bind(wxEVT_MEDIA_STOP, &LibVLCFrame::OnMediaStop, this);
    ctrl->Bind(wxEVT_MEDIA_FINISHED, &LibVLCFrame::OnMediaFinished, this);
    ctrl->Bind(wxEVT_MEDIA_STATECHANGED, &LibVLCFrame::OnMediaStateChanged, this);
    ctrl->Bind(wxEVT_MEDIA_PLAY, &LibVLCFrame::OnMediaPlay, this);
    ctrl->Bind(wxEVT_MEDIA_PAUSE, &LibVLCFrame::OnMediaPause, this);
    // sent only by the libVLC backend
    ctrl->Bind(wxEVT_MEDIA_LOAD_FAILED, &LibVLCFrame::OnMediaLoadFailed, this);

    return ctrl;
}

void LibVLCFrame::SwitchBackend(const wxString& backend)
{
    if ( backend == m_backendChoice )
        return;

    // a wxMediaCtrl cannot change its backend, so replace the whole control
    wxWindow* const parent = m_mediaCtrl->GetParent();
    wxString backendUsed;
    wxMediaCtrl* const ctrl = CreateMediaCtrl(parent, backend, backendUsed);

    if ( !ctrl )
    {
        m_failedBackends.push_back(backend);
        LogMessage(wxString::Format("The %s could not be created, keeping the %s.",
                                    DescribeBackend(backend), DescribeBackend(m_backendName)));
        SyncRadioMenuItems();
        wxLogError("Could not create a media control with the %s backend.", GetBackendDisplayName(backend));
        return;
    }

    m_updatePositionInfoTimer.Stop();

    wxMediaCtrl* const oldCtrl = m_mediaCtrl;
    oldCtrl->GetContainingSizer()->Replace(oldCtrl, ctrl);
    m_mediaCtrl = ctrl;
    oldCtrl->Destroy();
    parent->Layout();

    m_backendChoice = backend;
    m_backendName = backendUsed;
    wxConfigBase::Get()->Write(BackendConfigKey, backend);
    SyncRadioMenuItems();
    UpdateTitle();
    LogMessage(wxString::Format("Switched to the %s", DescribeBackend(m_backendName)));

    // play the current media with the new backend, from the start
    if ( !m_currentMedia.empty() )
    {
        OpenMedia(m_currentMedia);
    }
    else
    {
        ClearMediaInfo();
        UpdateStatusBar();
    }
}

void LibVLCFrame::UpdateTitle()
{
    // "[backend] media - application" or "[backend] application"
    wxString title = wxString::Format("[%s] ", GetBackendDisplayName(m_backendName));

    if ( !m_currentMedia.empty() )
        title += GetMediaDisplayName(m_currentMedia) + " - ";

    SetTitle(title + m_frameTitle);
}

void LibVLCFrame::OnSelectBackend(wxCommandEvent& evt)
{
    SwitchBackend(evt.GetId() == ID_BACKEND_DEFAULT ? wxString() : m_backends[evt.GetId() - ID_BACKEND_FIRST]);
}

void LibVLCFrame::SyncRadioMenuItems()
{
    // wxMSW ignores the command from a radio item that is already checked, and a
    // radio group starts with its first item checked. wxEVT_UPDATE_UI fixes the
    // checks only when a menu is opened, so keep them right at all times.
    wxMenuBar* const menuBar = GetMenuBar();

    if ( m_backendChoice.empty() )
    {
        menuBar->Check(ID_BACKEND_DEFAULT, true);
    }
    else
    {
        const int backend = m_backends.Index(m_backendChoice);
        if ( backend != wxNOT_FOUND )
            menuBar->Check(ID_BACKEND_FIRST + backend, true);
    }

    for ( size_t i = 0; i < WXSIZEOF(PlaybackRates); ++i )
    {
        if ( PlaybackRates[i] == m_playbackRate )
            menuBar->Check(ID_RATE_FIRST + static_cast<int>(i), true);
    }
}

void LibVLCFrame::OnUpdateBackendUI(wxUpdateUIEvent& evt)
{
    const wxString backend = evt.GetId() == ID_BACKEND_DEFAULT ? wxString() : m_backends[evt.GetId() - ID_BACKEND_FIRST];

    evt.Check(backend == m_backendChoice);
    evt.Enable(m_failedBackends.Index(backend) == wxNOT_FOUND);
}


/******************************************************************************
*
*  Helpers
*
******************************************************************************/

void LibVLCFrame::OpenMedia(const wxString& pathOrURI)
{
    wxString path = pathOrURI;

    // a relative path (e.g. from the command line) would be useless in the recent list
    if ( !IsURI(path) )
    {
        wxFileName fn(path);

        fn.MakeAbsolute();
        path = fn.GetFullPath();
    }

    m_updatePositionInfoTimer.Stop();
    ClearMediaInfo();

    m_currentMedia = path;
    m_loadFailed = false;

    UpdateTitle();
    SetStatusText("Loading...", 0);
    SetStatusText(path, 1);
    m_mediaCtrl->Refresh();

    LogMessage(wxString::Format("Attempting to open '%s'", path));

    const bool result = IsURI(path) ? m_mediaCtrl->Load(wxURI(path)) : m_mediaCtrl->Load(path);

    if ( !result )
    {
        m_loadFailed = true;
        SetStatusText("Failed", 0);
        wxLogError("Could not load '%s'", path);
    }
}

void LibVLCFrame::ClearMediaInfo()
{
    m_mediaLoaded = false;
    m_mediaLength = -1; // not determined yet
    m_isUserSeeking = false;

    m_mediaPosInfo->SetLabel(FormatTime(0, false));
    m_mediaLenInfo->SetLabel("--:--");
    m_mediaPosSlider->SetRange(0, 1);
    m_mediaPosSlider->SetValue(0);

    UpdatePlayPauseButton();
    EnablePlayControls(false);
}

void LibVLCFrame::EnablePlayControls(bool enable)
{
    m_mediaPosInfo->Enable(enable);
    m_mediaPosSlider->Enable(enable && m_mediaLength > 0);
    m_mediaLenInfo->Enable(enable);

    m_playPauseBtn->Enable(enable);
    m_stopBtn->Enable(enable);
    m_jumpBackBtn->Enable(enable && m_mediaLength > 0);
    m_jumpForwardBtn->Enable(enable && m_mediaLength > 0);
}

void LibVLCFrame::UpdateLength()
{
    // 0 for live streams or when the length is not known (yet)
    const wxLongLong length = m_mediaCtrl->Length();

    if ( length == m_mediaLength )
        return;

    m_mediaLength = length;

    // live streams or media with unknown length cannot be seeked
    if ( m_mediaLength > 0 )
    {
        const int maxValue = wxMax(1, static_cast<int>((m_mediaLength / SliderUnitMs).GetValue()));

        m_mediaPosSlider->SetRange(0, maxValue);
        // wxSlider does not adjust the page size (PageUp/PageDown) to the new range
        m_mediaPosSlider->SetPageSize(wxMax(1, maxValue / 10));
        m_mediaLenInfo->SetLabel(FormatTime(m_mediaLength, m_mediaLength >= 3600000));
    }
    else
    {
        m_mediaPosSlider->SetRange(0, 1);
        m_mediaLenInfo->SetLabel("live");
    }
    m_mediaPosSlider->Enable(m_mediaLoaded && m_mediaLength > 0);
    m_jumpBackBtn->Enable(m_mediaLoaded && m_mediaLength > 0);
    m_jumpForwardBtn->Enable(m_mediaLoaded && m_mediaLength > 0);
}

void LibVLCFrame::UpdatePlayPauseButton()
{
    const bool playing = m_mediaLoaded && m_mediaCtrl->GetState() == wxMEDIASTATE_PLAYING;

    m_playPauseBtn->SetBitmap(playing ? m_pauseBmp : m_playBmp);
    m_playPauseBtn->SetToolTip(playing ? "Pause (Space)" : "Play (Space)");
}

void LibVLCFrame::UpdateVolumeInfo()
{
    m_volumeInfo->SetLabel(wxString::Format("%d%%", m_muted ? 0 : m_volumeSlider->GetValue()));
    m_muteBtn->SetBitmap(m_muted ? m_mutedBmp : m_volumeBmp);
    m_muteBtn->SetToolTip(m_muted ? "Unmute (M)" : "Mute (M)");
}

void LibVLCFrame::UpdateStatusBar()
{
    wxString state;

    if ( !m_mediaLoaded )
        state = m_currentMedia.empty() ? "No media" : m_loadFailed ? "Failed" : "Loading...";
    else
    {
        switch ( m_mediaCtrl->GetState() )
        {
            case wxMEDIASTATE_PLAYING: state = "Playing"; break;
            case wxMEDIASTATE_PAUSED:  state = "Paused";  break;
            case wxMEDIASTATE_STOPPED: state = "Stopped"; break;
        }
    }

    if ( m_playbackRate != 1.0 )
        state += wxString::Format(" (%s)", FormatRate(m_playbackRate));

    if ( GetStatusBar()->GetStatusText(0) != state )
        SetStatusText(state, 0);
}

void LibVLCFrame::ApplyVolume()
{
    const double volume = m_muted ? 0. : m_volumeSlider->GetValue() / 100.;

    // wxMediaCtrl ignores the volume until a media is loaded, OnMediaLoaded() applies it.
    // The libVLC backend applies a volume set while libVLC cannot accept it later.
    if ( m_mediaLoaded && !m_mediaCtrl->SetVolume(volume) )
        LogMessage("Could not change the volume");
}

void LibVLCFrame::LogMessage(const wxString& message)
{
    m_logCtrl->AppendText(wxString::Format("%s: %s\n", wxDateTime::Now().FormatISOTime(), message));
}

bool LibVLCFrame::IsURI(const wxString& path)
{
    return path.Find("://") != wxNOT_FOUND;
}

wxString LibVLCFrame::GetMediaDisplayName(const wxString& path)
{
    if ( !IsURI(path) )
        return wxFileName(path).GetFullName();

    const wxURI uri(path);
    const wxString uriPath = uri.GetPath();
    const wxString lastSegment = uriPath.AfterLast('/');

    if ( lastSegment.empty() )
        return uri.GetServer();

    return wxString::Format("%s (%s)", lastSegment, uri.GetServer());
}

wxString LibVLCFrame::FormatTime(wxLongLong ms, bool withHours)
{
    if ( ms < 0 )
        ms = 0;

    const long totalSecs = static_cast<long>((ms / 1000).GetValue());
    const long hours = totalSecs / 3600;
    const long mins  = (totalSecs / 60) % 60;
    const long secs  = totalSecs % 60;

    if ( withHours || hours > 0 )
        return wxString::Format("%ld:%02ld:%02ld", hours, mins, secs);

    return wxString::Format("%02ld:%02ld", totalSecs / 60, secs);
}


/******************************************************************************
*
*  Recent media
*
******************************************************************************/

void LibVLCFrame::LoadRecentMedia()
{
    m_recentMedia.clear();

    wxConfigBase* config = wxConfigBase::Get();

    {
        // changes to the group (everything before the last slash) and restores
        // the previous path when it goes out of scope
        wxConfigPathChanger pathChanger(config, wxString(configRecentGroup) + "/");

        for ( size_t i = 0; i < MaxRecentMedia; ++i )
        {
            wxString path;

            if ( config->Read(wxString::Format("Item%zu", i), &path) && !path.empty() )
                m_recentMedia.push_back(path);
        }
    }

    UpdateRecentMediaMenu();
}

void LibVLCFrame::SaveRecentMedia()
{
    wxConfigBase* config = wxConfigBase::Get();

    config->DeleteGroup(configRecentGroup);

    {
        // see LoadRecentMedia()
        wxConfigPathChanger pathChanger(config, wxString(configRecentGroup) + "/");

        for ( size_t i = 0; i < m_recentMedia.size(); ++i )
            config->Write(wxString::Format("Item%zu", i), m_recentMedia[i]);
    }

    config->Flush();
}

void LibVLCFrame::AddToRecentMedia(const wxString& path)
{
    // Windows paths are case-insensitive, URIs are not
    const int existing = m_recentMedia.Index(path, IsURI(path));

    if ( existing != wxNOT_FOUND )
        m_recentMedia.RemoveAt(existing);

    m_recentMedia.Insert(path, 0);
    if ( m_recentMedia.size() > MaxRecentMedia )
        m_recentMedia.resize(MaxRecentMedia);

    UpdateRecentMediaMenu();
    SaveRecentMedia();
}

void LibVLCFrame::UpdateRecentMediaMenu()
{
    while ( m_recentMenu->GetMenuItemCount() > 0 )
        m_recentMenu->Destroy(m_recentMenu->FindItemByPosition(0));

    if ( m_recentMedia.empty() )
    {
        m_recentMenu->Append(wxID_ANY, "(empty)")->Enable(false);
        return;
    }

    for ( size_t i = 0; i < m_recentMedia.size(); ++i )
    {
        const wxString& path = m_recentMedia[i];
        // URIs often contain '&' which would be taken for a mnemonic
        const wxString label = wxString::Format("&%zu  %s", (i + 1) % 10,
                                                wxControl::EscapeMnemonics(path));

        m_recentMenu->Append(ID_RECENT_FIRST + static_cast<int>(i), label, path);
    }

    m_recentMenu->AppendSeparator();
    m_recentMenu->Append(ID_CLEAR_RECENT, "&Clear Recent List");
}


/******************************************************************************
*
*  Menu handlers
*
******************************************************************************/

void LibVLCFrame::OnFileOpen(wxCommandEvent&)
{
    wxString defaultDir, defaultFile;

    // start in the folder of the most recent local file
    for ( const auto& path : m_recentMedia )
    {
        if ( !IsURI(path) )
        {
            const wxFileName fn(path);

            defaultDir = fn.GetPath();
            defaultFile = fn.GetFullName();
            break;
        }
    }

    const wxString fileName =
        wxFileSelector("Choose Media to Open", defaultDir, defaultFile, "",
                       "Media files|*.mp4;*.mkv;*.avi;*.mov;*.webm;*.wmv;*.mpg;*.mpeg;*.ts;*.m3u8;*.mp3;*.flac;*.ogg;*.opus;*.wav;*.m4a;*.aac"
                       "|Video files|*.mp4;*.mkv;*.avi;*.mov;*.webm;*.wmv;*.mpg;*.mpeg;*.ts"
                       "|Audio files|*.mp3;*.flac;*.ogg;*.opus;*.wav;*.m4a;*.aac"
                       "|All files (*.*)|*.*",
                       wxFD_OPEN | wxFD_FILE_MUST_EXIST, this);

    if ( !fileName.empty() )
        OpenMedia(fileName);
}

void LibVLCFrame::OnURIOpen(wxCommandEvent&)
{
    struct TestStream
    {
        const char* description;
        const char* URI;
    };

    static const TestStream testStreams[] =
    {
        { "HLS, VOD",                  R"(https://devstreaming-cdn.apple.com/videos/streaming/examples/img_bipbop_adv_example_ts/master.m3u8)" },
        { "HLS, VOD",                  R"(https://devstreaming-cdn.apple.com/videos/streaming/examples/bipbop_16x9/bipbop_16x9_variant.m3u8)" },
        { "HLS, VOD",                  R"(https://test-streams.mux.dev/x36xhzz/x36xhzz.m3u8)" },
        { "HLS, VOD",                  R"(https://demo.unified-streaming.com/k8s/features/stable/video/tears-of-steel/tears-of-steel.ism/.m3u8)" },
        { "HLS, live",                 R"(https://cph-p2p-msl.akamaized.net/hls/live/2000341/test/master.m3u8)" },
        { "HLS, live",                 R"(https://demo.unified-streaming.com/k8s/live/stable/live.isml/.m3u8)" },
        { "DASH",                      R"(https://dash.akamaized.net/akamai/bbb_30fps/bbb_30fps.mpd)" },
        { "DASH",                      R"(https://dash.akamaized.net/envivio/EnvivioDash3/manifest.mpd)" },
        { "MP4 over HTTP",             R"(https://download.blender.org/durian/trailer/sintel_trailer-480p.mp4)" },
        { "MP4 over HTTP",             R"(https://test-videos.co.uk/vids/bigbuckbunny/mp4/h264/720/Big_Buck_Bunny_720_10s_30MB.mp4)" },
        { "MP4 over HTTP",             R"(https://test-videos.co.uk/vids/jellyfish/mp4/h264/1080/Jellyfish_1080_10s_30MB.mp4)" },
        { "Audio only, live",          R"(https://stream.radioparadise.com/aac-128)" },
        { "Should fail (HTTP 403)",    R"(https://commondatastorage.googleapis.com/gtv-videos-bucket/sample/BigBuckBunny.mp4)" },
        { "Should fail (bad host)",    R"(http://nonexistent.invalid/x.m3u8)" },
    };

    static int      lastChoice{1}; // first test stream
    static wxString lastCustomURI{testStreams[0].URI};

    wxArrayString choices;

    choices.push_back("Enter a custom URI...");
    for ( const auto& stream : testStreams )
        choices.push_back(wxString::Format("[%s]  %s", stream.description, stream.URI));

    wxSingleChoiceDialog dlg(this, "Choose a media URI", "Open URI", choices);

    dlg.SetSelection(lastChoice);
    if ( dlg.ShowModal() != wxID_OK )
        return;

    lastChoice = dlg.GetSelection();

    wxString URI;

    if ( lastChoice == 0 )
    {
        URI = wxGetTextFromUser("URI", "Media URI", lastCustomURI, this).Strip(wxString::both);
        if ( URI.empty() )
            return;
        lastCustomURI = URI;
    }
    else
    {
        URI = testStreams[lastChoice - 1].URI;
    }

    OpenMedia(URI);
}

void LibVLCFrame::OnRecentMedia(wxCommandEvent& evt)
{
    const size_t index = static_cast<size_t>(evt.GetId() - ID_RECENT_FIRST);

    wxCHECK_RET(index < m_recentMedia.size(), "Invalid recent media index");

    const wxString path = m_recentMedia[index];

    if ( !IsURI(path) && !wxFileName::FileExists(path) )
    {
        if ( wxMessageBox(wxString::Format("File '%s' no longer exists.\n\nRemove it from the recent list?", path),
                          "Recent Media", wxYES_NO | wxICON_QUESTION, this) == wxYES )
        {
            m_recentMedia.RemoveAt(index);
            UpdateRecentMediaMenu();
            SaveRecentMedia();
        }
        return;
    }

    OpenMedia(path);
}

void LibVLCFrame::OnClearRecentMedia(wxCommandEvent&)
{
    m_recentMedia.clear();
    UpdateRecentMediaMenu();
    SaveRecentMedia();
}

void LibVLCFrame::OnClearLog(wxCommandEvent&)
{
    m_logCtrl->Clear();
}

void LibVLCFrame::OnExit(wxCommandEvent&)
{
    Close();
}

void LibVLCFrame::OnAbout(wxCommandEvent&)
{
    wxAboutDialogInfo info;

    info.SetName(m_frameTitle);
    info.SetDescription("Test application for wxMediaCtrl with the libVLC backend.");
    info.SetCopyright("(c) 2020-2026 PB");
    wxAboutBox(info, this);
}

void LibVLCFrame::OnDropFiles(wxDropFilesEvent& evt)
{
    if ( evt.GetNumberOfFiles() > 0 )
        OpenMedia(evt.GetFiles()[0]);
}


/******************************************************************************
*
*  Playback control handlers
*
******************************************************************************/

void LibVLCFrame::OnPlayPause(wxCommandEvent&)
{
    if ( !m_mediaLoaded )
        return;

    if ( m_mediaCtrl->GetState() == wxMEDIASTATE_PLAYING )
    {
        LogMessage("User: pause");
        if ( !m_mediaCtrl->Pause() )
            LogMessage("This media cannot be paused");
    }
    else
    {
        LogMessage("User: play");
        m_mediaCtrl->Play();
    }
}

void LibVLCFrame::OnStop(wxCommandEvent&)
{
    if ( !m_mediaLoaded )
        return;

    LogMessage("User: stop");
    m_mediaCtrl->Stop();
    m_mediaPosInfo->SetLabel(FormatTime(0, m_mediaLength >= 3600000));
    m_mediaPosSlider->SetValue(0);
}

void LibVLCFrame::OnJump(wxCommandEvent& evt)
{
    if ( !m_mediaLoaded || m_mediaLength <= 0 )
        return;

    const wxLongLong offset = evt.GetId() == ID_JUMP_FORWARD ? 10000 : -10000;
    wxLongLong target = m_mediaCtrl->Tell() + offset;

    if ( target < 0 )
        target = 0;
    if ( target > m_mediaLength )
        target = m_mediaLength;

    LogMessage(wxString::Format("User: jump to %s", FormatTime(target, m_mediaLength >= 3600000)));
    SeekTo(target);
}

void LibVLCFrame::OnVolumeStep(wxCommandEvent& evt)
{
    const int step = evt.GetId() == ID_VOLUME_UP ? 5 : -5;

    m_volumeSlider->SetValue(wxClip(m_volumeSlider->GetValue() + step, 0, 100));

    wxCommandEvent dummy;
    OnUserChangeVolume(dummy);
}

void LibVLCFrame::OnToggleClickPlayPause(wxCommandEvent& evt)
{
    m_clickPlayPause = evt.IsChecked();
    wxConfigBase::Get()->Write(ClickPlayPauseConfigKey, m_clickPlayPause);
}

void LibVLCFrame::OnMediaCtrlLeftDown(wxMouseEvent& evt)
{
    evt.Skip();

    // On each press (the second press of a double-click is a separate event,
    // bound to this handler too), so that every click toggles exactly once.
    if ( m_clickPlayPause && m_mediaLoaded )
    {
        wxCommandEvent dummy;
        OnPlayPause(dummy);
    }
}

void LibVLCFrame::OnMute(wxCommandEvent&)
{
    m_muted = !m_muted;
    LogMessage(m_muted ? "User: mute" : "User: unmute");
    UpdateVolumeInfo();
    ApplyVolume();
}

void LibVLCFrame::OnRateStep(wxCommandEvent& evt)
{
    if ( evt.GetId() == ID_RATE_FASTER )
    {
        for ( double rate : PlaybackRates )
        {
            if ( rate > m_playbackRate )
            {
                SetRate(rate);
                return;
            }
        }
    }
    else
    {
        for ( size_t i = WXSIZEOF(PlaybackRates); i > 0; --i )
        {
            if ( PlaybackRates[i - 1] < m_playbackRate )
            {
                SetRate(PlaybackRates[i - 1]);
                return;
            }
        }
    }
}

void LibVLCFrame::OnRateNormal(wxCommandEvent&)
{
    SetRate(1.0);
}

void LibVLCFrame::OnRatePreset(wxCommandEvent& evt)
{
    SetRate(PlaybackRates[evt.GetId() - ID_RATE_FIRST]);
}

void LibVLCFrame::SetRate(double rate)
{
    if ( rate == m_playbackRate )
        return;

    LogMessage(wxString::Format("User: speed %s", FormatRate(rate)));

    // wxMediaCtrl ignores the rate until a media is loaded, OnMediaLoaded() applies it
    if ( !m_mediaLoaded || m_mediaCtrl->SetPlaybackRate(rate) )
        m_playbackRate = rate;
    else
        LogMessage("Could not change the playback speed");

    SyncRadioMenuItems();
    UpdateRateControls();
    UpdateStatusBar();
}

void LibVLCFrame::OnRateSlider(wxCommandEvent&)
{
    SetRate(PlaybackRates[m_rateSlider->GetValue()]);
}

void LibVLCFrame::UpdateRateControls()
{
    for ( size_t i = 0; i < WXSIZEOF(PlaybackRates); ++i )
    {
        if ( PlaybackRates[i] == m_playbackRate )
            m_rateSlider->SetValue(static_cast<int>(i));
    }

    m_rateInfo->SetLabel(FormatRate(m_playbackRate));
}

void LibVLCFrame::OnUpdatePlaybackUI(wxUpdateUIEvent& evt)
{
    if ( evt.GetId() >= ID_RATE_FIRST && evt.GetId() <= ID_RATE_LAST )
    {
        evt.Check(PlaybackRates[evt.GetId() - ID_RATE_FIRST] == m_playbackRate);
        return;
    }

    switch ( evt.GetId() )
    {
        case ID_PLAY_PAUSE:
        case ID_STOP:
            evt.Enable(m_mediaLoaded);
            break;
        case ID_JUMP_BACK:
        case ID_JUMP_FORWARD:
            evt.Enable(m_mediaLoaded && m_mediaLength > 0);
            break;
        case ID_MUTE:
            evt.Check(m_muted);
            break;
        case ID_RATE_FASTER:
            evt.Enable(m_playbackRate < PlaybackRates[WXSIZEOF(PlaybackRates) - 1]);
            break;
        case ID_RATE_SLOWER:
            evt.Enable(m_playbackRate > PlaybackRates[0]);
            break;
        case ID_RATE_NORMAL:
            evt.Enable(m_playbackRate != 1.0);
            break;
        default:
            break;
    }
}

int LibVLCFrame::GetSeekSliderValueAt(const wxPoint& pt) const
{
    int left = 0;
    int right = m_mediaPosSlider->GetClientSize().x;

#ifdef __WXMSW__
    const HWND hwnd = static_cast<HWND>(m_mediaPosSlider->GetHWND());
    RECT thumb, channel;

    ::SendMessage(hwnd, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
    if ( pt.x >= thumb.left && pt.x < thumb.right )
        return wxNOT_FOUND;

    // the centre of the thumb never gets closer than half of its width to the channel's ends
    ::SendMessage(hwnd, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&channel));
    const int halfThumb = (thumb.right - thumb.left) / 2;

    left = channel.left + halfThumb;
    right = channel.right - halfThumb;
#endif

    if ( right <= left )
        return wxNOT_FOUND;

    const int minValue = m_mediaPosSlider->GetMin();
    const int maxValue = m_mediaPosSlider->GetMax();
    const double ratio = wxClip(static_cast<double>(pt.x - left) / (right - left), 0., 1.);

    return minValue + wxRound(ratio * (maxValue - minValue));
}

void LibVLCFrame::OnSeekMouseDown(wxMouseEvent& evt)
{
    // the position timer must not move the thumb until the button is released
    m_isUserSeeking = true;

    // A native slider only moves one small step towards the click, so move the
    // thumb under the mouse ourselves. As the event is not consumed, the slider
    // then sees a click on its thumb: holding the button continues as a drag and
    // releasing it sends wxEVT_SCROLL_CHANGED, which does the seeking.
    const int value = GetSeekSliderValueAt(evt.GetPosition());

    m_seekClickMovedThumb = value != wxNOT_FOUND;
    if ( m_seekClickMovedThumb )
    {
        m_mediaPosSlider->SetValue(value);
        m_mediaPosInfo->SetLabel(FormatTime(wxLongLong(value) * SliderUnitMs, m_mediaLength >= 3600000));
    }

    evt.Skip();
}

void LibVLCFrame::OnSeekMouseUp(wxMouseEvent& evt)
{
    // The slider processes the release after this handler. It does not send
    // wxEVT_SCROLL_CHANGED if the press was not on its thumb after all, e.g. when
    // it was above or below it: seek here then and resume the position updates.
    CallAfter([this]()
    {
        if ( !m_isUserSeeking )
            return;

        m_isUserSeeking = false;
        if ( m_seekClickMovedThumb && m_mediaLoaded && m_mediaLength > 0 )
            SeekToSliderValue(m_mediaPosSlider->GetValue());
    });

    evt.Skip();
}

void LibVLCFrame::OnSeekTrack(wxScrollEvent& evt)
{
    // while the user drags the thumb, only preview the position
    m_isUserSeeking = true;
    m_mediaPosInfo->SetLabel(FormatTime(wxLongLong(evt.GetPosition()) * SliderUnitMs, m_mediaLength >= 3600000));
}

void LibVLCFrame::OnSeekChanged(wxScrollEvent& evt)
{
    m_isUserSeeking = false;

    if ( !m_mediaLoaded || m_mediaLength <= 0 )
        return;

    SeekToSliderValue(evt.GetPosition());
}

void LibVLCFrame::SeekToSliderValue(int value)
{
    // a click on the slider sends wxEVT_SCROLL_CHANGED twice in a row
    if ( value == m_lastSeekSliderValue )
        return;

    m_lastSeekSliderValue = value;

    const wxLongLong timeInMs = wxLongLong(value) * SliderUnitMs;

    LogMessage(wxString::Format("User: seek to %s", FormatTime(timeInMs, m_mediaLength >= 3600000)));
    SeekTo(timeInMs);
}

void LibVLCFrame::SeekTo(wxLongLong timeInMs)
{
    m_mediaCtrl->Seek(timeInMs.GetValue());

    // the backend applies a position set while stopped when the playback starts
    if ( m_mediaCtrl->GetState() == wxMEDIASTATE_STOPPED )
        m_mediaCtrl->Play();
}

void LibVLCFrame::OnUserChangeVolume(wxCommandEvent&)
{
    // moving the volume slider unmutes
    m_muted = false;
    UpdateVolumeInfo();
    ApplyVolume();
}

void LibVLCFrame::OnPaintMediaCtrl(wxPaintEvent& evt)
{
    // The control being painted: while the backend is being switched, it may
    // not be m_mediaCtrl, and a wxPaintDC must be for the window being painted.
    wxWindow* const win = static_cast<wxWindow*>(evt.GetEventObject());

    // shown only when the backend is not drawing video over the control
    wxPaintDC dc(win);
    const wxRect rect(win->GetClientSize());

    dc.SetBackground(*wxBLACK_BRUSH);
    dc.Clear();

    wxString text;

    if ( m_currentMedia.empty() )
        text = "Open a file or URI from the File menu,\nor drop a media file here.";
    else
        text = GetMediaDisplayName(m_currentMedia);

    dc.SetFont(win->GetFont().Larger());
    dc.SetTextForeground(wxColour(160, 160, 160));
    dc.DrawLabel(text, rect, wxALIGN_CENTER);
}


/******************************************************************************
*
*  Media events
*
******************************************************************************/

void LibVLCFrame::OnMediaLoaded(wxMediaEvent&)
{
    LogMessage("wxEVT_MEDIA_LOADED");

    m_mediaLoaded = true;
    EnablePlayControls(true);
    UpdateLength();
    AddToRecentMedia(m_currentMedia);

    ApplyVolume();
    if ( m_playbackRate != 1.0 && !m_mediaCtrl->SetPlaybackRate(m_playbackRate) )
    {
        // show the speed the media really plays at
        LogMessage(wxString::Format("The backend could not set the speed %s, playing at normal speed",
                                    FormatRate(m_playbackRate)));
        m_playbackRate = 1.0;
        SyncRadioMenuItems();
        UpdateRateControls();
    }
    m_mediaCtrl->Play();
    m_updatePositionInfoTimer.Start(200);
}

void LibVLCFrame::OnMediaStop(wxMediaEvent&)
{
    LogMessage("wxEVT_MEDIA_STOP");
    UpdatePlayPauseButton();
}

void LibVLCFrame::OnMediaFinished(wxMediaEvent&)
{
    LogMessage("wxEVT_MEDIA_FINISHED");
    UpdatePlayPauseButton();
    m_mediaPosSlider->SetValue(0);
    m_mediaPosInfo->SetLabel(FormatTime(0, m_mediaLength >= 3600000));
}

void LibVLCFrame::OnMediaStateChanged(wxMediaEvent&)
{
    wxString message("wxEVT_MEDIA_STATECHANGED");

    switch ( m_mediaCtrl->GetState() )
    {
        case wxMEDIASTATE_STOPPED: message += " (stopped)"; break;
        case wxMEDIASTATE_PAUSED:  message += " (paused)";  break;
        case wxMEDIASTATE_PLAYING: message += " (playing)"; break;
    }

    LogMessage(message);
    UpdatePlayPauseButton();
}

void LibVLCFrame::OnMediaPlay(wxMediaEvent&)
{
    LogMessage("wxEVT_MEDIA_PLAY");
    // length of some streams is known only after playback starts
    UpdateLength();
    UpdatePlayPauseButton();
}

void LibVLCFrame::OnMediaPause(wxMediaEvent&)
{
    LogMessage("wxEVT_MEDIA_PAUSE");
    UpdatePlayPauseButton();
}

void LibVLCFrame::OnMediaLoadFailed(wxMediaEvent&)
{
    LogMessage("wxEVT_MEDIA_LOAD_FAILED");

    m_loadFailed = true;
    m_updatePositionInfoTimer.Stop();
    ClearMediaInfo();
    SetStatusText("Failed", 0);
    SetStatusText(wxString::Format("Could not load '%s'", m_currentMedia), 1);
}

void LibVLCFrame::OnCharHook(wxKeyEvent& evt)
{
    // Space toggles playback, except when a button has focus:
    // there it must keep pressing the button. Not wxDynamicCast(): wxAnyButton
    // has no wxRTTI of its own, the check would match any wxControl.
    if ( evt.GetKeyCode() == WXK_SPACE && evt.GetModifiers() == wxMOD_NONE
         && !dynamic_cast<wxAnyButton*>(FindFocus()) )
    {
        wxCommandEvent dummy;
        OnPlayPause(dummy);
        return;
    }

    evt.Skip();
}

void LibVLCFrame::OnUpdatePositionInfo(wxTimerEvent&)
{
    UpdateStatusBar();
    m_lastSeekSliderValue = -1;

    if ( !m_mediaLoaded )
        return;

    UpdateLength();

    // do not move the thumb under the user's mouse
    if ( m_isUserSeeking )
        return;

    const wxLongLong posInMs = m_mediaCtrl->Tell();

    m_mediaPosInfo->SetLabel(FormatTime(posInMs, m_mediaLength >= 3600000));
    if ( m_mediaLength > 0 )
        m_mediaPosSlider->SetValue(static_cast<int>((posInMs / SliderUnitMs).GetValue()));
}
