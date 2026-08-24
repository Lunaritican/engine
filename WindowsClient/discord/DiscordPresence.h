#pragma once
#include "discord_rpc.h"
#include <string>
#include <ctime>

namespace LunarixRPC
{
    inline void Initialize()
    {
        DiscordEventHandlers handlers = {};
        Discord_Initialize("1536022407154896927", &handlers, 1, NULL);
    }

    inline void SetMenuPresence()
    {
        DiscordRichPresence p = {};
        p.details = "Loading in...";
        p.largeImageKey = "lunarix_logo";
        p.largeImageText = "Lunarix";
        Discord_UpdatePresence(&p);
    }

    inline void SetGamePresence(const char* placeName, const char* playerName = "")
    {
       DiscordRichPresence p = {};
        p.details = placeName;
        p.state = playerName;
        p.largeImageKey  = "lunarix_logo";
        p.largeImageText = "Lunarix";
        p.startTimestamp = static_cast<int64_t>(time(nullptr));
        Discord_UpdatePresence(&p);
    }
    inline void RunCallbacks() { Discord_RunCallbacks(); }
    inline void Shutdown() { Discord_Shutdown(); }
}