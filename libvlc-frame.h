///////////////////////////////////////////////////////////////////////////////
// Name:        libvlc-frame.h
// Purpose:     Declaration of test frame for wxLibVLCMediaBackend
// Author:      PB
// Created:     2020-09-16
// Copyright:   (c) 2020-2026 PB
// Licence:     MIT licence
///////////////////////////////////////////////////////////////////////////////


#ifndef LIBVLC_FRAME_H
#define LIBVLC_FRAME_H

#include <wx/wx.h>
#include <wx/bmpbndl.h>

class wxBitmapButton;
class wxMediaCtrl;
class wxMediaEvent;
class wxSplitterWindow;


class LibVLCFrame : public wxFrame
{
public:
    LibVLCFrame(wxWindow* parent, const wxString& title);
    ~LibVLCFrame() override;

    // a local file (relative paths are made absolute) or URI
    void OpenMedia(const wxString& pathOrURI);

private:
    enum
    {
        ID_OPEN_URI = wxID_HIGHEST + 1,
        ID_CLEAR_LOG,
        ID_CLEAR_RECENT,
        ID_PLAY_PAUSE,
        ID_STOP,
        ID_JUMP_BACK,
        ID_JUMP_FORWARD,
        ID_VOLUME_UP,
        ID_VOLUME_DOWN,
        ID_MUTE,
        ID_RATE_FASTER,
        ID_RATE_SLOWER,
        ID_RATE_NORMAL,
        ID_RATE_FIRST, // one item per PlaybackRates entry
        ID_RATE_LAST = ID_RATE_FIRST + 8,
        ID_CLICK_PLAY_PAUSE,
        ID_BACKEND_DEFAULT, // wxMediaCtrl chooses the backend
        ID_BACKEND_FIRST, // one item per available wxMediaCtrl backend
        ID_BACKEND_LAST = ID_BACKEND_FIRST + 9,
        ID_RECENT_FIRST,
        ID_RECENT_LAST = ID_RECENT_FIRST + 9,
    };

    static constexpr size_t MaxRecentMedia = ID_RECENT_LAST - ID_RECENT_FIRST + 1;
    // position slider resolution
    static constexpr int SliderUnitMs = 100;

    wxString      m_frameTitle;

    wxTimer       m_updatePositionInfoTimer;
    wxMediaCtrl*  m_mediaCtrl{nullptr};

    wxStaticText* m_mediaPosInfo{nullptr};
    wxSlider*     m_mediaPosSlider{nullptr};
    wxStaticText* m_mediaLenInfo{nullptr};

    wxBitmapButton* m_playPauseBtn{nullptr};
    wxBitmapButton* m_stopBtn{nullptr};
    wxBitmapButton* m_jumpBackBtn{nullptr};
    wxBitmapButton* m_jumpForwardBtn{nullptr};
    // the index in PlaybackRates
    wxSlider*       m_rateSlider{nullptr};
    wxStaticText*   m_rateInfo{nullptr};
    wxBitmapButton* m_muteBtn{nullptr};
    wxSlider*       m_volumeSlider{nullptr};
    wxStaticText*   m_volumeInfo{nullptr};

    wxSplitterWindow* m_splitter{nullptr};
    wxTextCtrl*       m_logCtrl{nullptr};

    wxMenu*        m_recentMenu{nullptr};

    // class names of the wxMediaCtrl backends linked into the application
    wxArrayString  m_backends;
    // backends that could not be created, disabled in the menu
    wxArrayString  m_failedBackends;
    // the backend chosen in the menu: a class name, or empty for the default
    wxString       m_backendChoice;
    // class name of the backend m_mediaCtrl uses, also when it chose it itself
    wxString       m_backendName;
    static constexpr const char* BackendConfigKey = "/Backend";
    wxArrayString  m_recentMedia;

    wxBitmapBundle m_playBmp, m_pauseBmp, m_stopBmp, m_jumpBackBmp, m_jumpForwardBmp,
                   m_volumeBmp, m_mutedBmp;

    // currently opened media, empty if none
    wxString      m_currentMedia;
    bool          m_mediaLoaded{false};
    // the last Load() failed, for the status bar
    bool          m_loadFailed{false};
    wxLongLong    m_mediaLength{0};
    bool          m_isUserSeeking{false};
    // the last seek done from the slider, a click reports it twice
    int           m_lastSeekSliderValue{-1};
    // whether pressing the mouse moved the thumb, see OnSeekMouseDown()
    bool          m_seekClickMovedThumb{false};
    bool          m_muted{false};
    // clicking the video toggles playback, saved in wxConfig
    bool          m_clickPlayPause{true};
    static constexpr const char* ClickPlayPauseConfigKey = "Playback/ClickToPlayPause";
    // the speed the user chose, applied to each loaded media
    double        m_playbackRate{1.0};

    void CreateMenuBar();
    void CreateControls();

    // media backends
    static wxArrayString FindMediaBackends();
    static wxString GetBackendDisplayName(const wxString& className);
    // "libVLC backend (wxLibVLCMediaBackend)", or "default backend" for an empty name
    static wxString DescribeBackend(const wxString& className);
    // backend may be empty to let wxMediaCtrl choose; returns nullptr if the
    // backend cannot be used, otherwise sets backendUsed to its class name
    wxMediaCtrl* CreateMediaCtrl(wxWindow* parent, const wxString& backend, wxString& backendUsed);
    void SwitchBackend(const wxString& backend);
    void OnSelectBackend(wxCommandEvent& evt);
    void OnUpdateBackendUI(wxUpdateUIEvent& evt);
    void SyncRadioMenuItems();
    void UpdateTitle();

    void ClearMediaInfo();
    void EnablePlayControls(bool enable);
    void UpdateLength();
    void UpdatePlayPauseButton();
    void UpdateVolumeInfo();
    void UpdateStatusBar();
    void ApplyVolume();
    void LogMessage(const wxString& message);

    // recent media
    void LoadRecentMedia();
    void SaveRecentMedia();
    void AddToRecentMedia(const wxString& path);
    void UpdateRecentMediaMenu();

    // menu and control handlers
    void OnFileOpen(wxCommandEvent&);
    void OnURIOpen(wxCommandEvent&);
    void OnRecentMedia(wxCommandEvent& evt);
    void OnClearRecentMedia(wxCommandEvent&);
    void OnClearLog(wxCommandEvent&);
    void OnExit(wxCommandEvent&);
    void OnAbout(wxCommandEvent&);
    void OnDropFiles(wxDropFilesEvent& evt);

    void OnPlayPause(wxCommandEvent&);
    void OnStop(wxCommandEvent&);
    void OnJump(wxCommandEvent& evt);
    void OnVolumeStep(wxCommandEvent& evt);
    void OnMute(wxCommandEvent&);
    void OnToggleClickPlayPause(wxCommandEvent& evt);
    void OnMediaCtrlLeftDown(wxMouseEvent& evt);
    void OnRateStep(wxCommandEvent& evt);
    void OnRateNormal(wxCommandEvent&);
    void OnRatePreset(wxCommandEvent& evt);
    void SetRate(double rate);
    void OnRateSlider(wxCommandEvent&);
    // shows m_playbackRate in the speed slider and its label
    void UpdateRateControls();
    void OnUpdatePlaybackUI(wxUpdateUIEvent& evt);

    void SeekTo(wxLongLong timeInMs);
    void SeekToSliderValue(int value);
    // returns wxNOT_FOUND if the point is on the thumb
    int GetSeekSliderValueAt(const wxPoint& pt) const;
    void OnSeekMouseDown(wxMouseEvent& evt);
    void OnSeekMouseUp(wxMouseEvent& evt);
    void OnSeekTrack(wxScrollEvent& evt);
    void OnSeekChanged(wxScrollEvent& evt);
    void OnUserChangeVolume(wxCommandEvent&);

    void OnPaintMediaCtrl(wxPaintEvent& evt);

    // media events
    void OnMediaLoaded(wxMediaEvent&);
    void OnMediaStop(wxMediaEvent&);
    void OnMediaFinished(wxMediaEvent&);
    void OnMediaStateChanged(wxMediaEvent&);
    void OnMediaPlay(wxMediaEvent&);
    void OnMediaPause(wxMediaEvent&);
    void OnMediaLoadFailed(wxMediaEvent&);

    void OnCharHook(wxKeyEvent& evt);

    void OnUpdatePositionInfo(wxTimerEvent&);

    static bool IsURI(const wxString& path);
    static wxString GetMediaDisplayName(const wxString& path);
    static wxString FormatTime(wxLongLong ms, bool withHours);
};

#endif // #ifndef LIBVLC_FRAME_H
