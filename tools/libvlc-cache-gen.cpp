///////////////////////////////////////////////////////////////////////////////
// Name:        libvlc-cache-gen.cpp
// Purpose:     Generates libVLC's plugin cache (plugins.dat)
// Author:      PB
// Created:     2026-11-11
// Copyright:   (c) 2026 PB
// Licence:     MIT licence
///////////////////////////////////////////////////////////////////////////////

// Without plugins/plugins.dat, libVLC loads every plugin DLL each time it is
// initialized, only to read its description. That slows down the start and
// loads libraries the application never uses.
//
// This does what VLC's vlc-cache-gen does, but is built against the same libVLC
// SDK as the application, so the architecture and the version always match.
// It must be run from the folder with libvlc.dll, libvlccore.dll and plugins/,
// and it writes plugins/plugins.dat there. Run it again whenever the set of
// plugins changes (libVLC loads plugins missing in the cache the slow way).

#include <cstdio>

#include <vlc/vlc.h>

int main()
{
    // rescans all the plugins and saves the cache
    const char* const args[] = { "--reset-plugins-cache", "--quiet" };

    libvlc_instance_t* instance = libvlc_new(2, args);
    if ( !instance )
    {
        std::fprintf(stderr, "libvlc-cache-gen: libvlc_new() failed, the cache was not generated.\n");
        return 1;
    }

    libvlc_release(instance);
    std::printf("libvlc-cache-gen: the plugin cache was generated.\n");
    return 0;
}
