#ifndef PS3_CVARS_H
#define PS3_CVARS_H

#include "ps3_threads_shim.h"

#define CVAR_PREFIX_RANDOMIZER_ENHANCEMENT "gRandoEnhancements"
#define CVAR_PREFIX_RANDOMIZER_SETTING "gRandoSettings"
#define CVAR_PREFIX_COSMETIC "gCosmetic"
#define CVAR_PREFIX_AUDIO "gAudioEditor"
#define CVAR_PREFIX_CHEAT "gCheats"
#define CVAR_PREFIX_ENHANCEMENT "gEnhancements"
#define CVAR_PREFIX_SETTING "gSettings"
#define CVAR_PREFIX_WINDOW "gOpenWindows"
#define CVAR_PREFIX_TRACKER "gTrackers"
#define CVAR_PREFIX_DEVELOPER_TOOLS "gDeveloperTools"
#define CVAR_PREFIX_GENERAL "gGeneral"
#define CVAR_PREFIX_REMOTE "gRemote"

#define CVAR_VSYNC_ENABLED "gSettings.VsyncEnabled"
#define CVAR_Z_FIGHTING_MODE "gSettings.ZFightingMode"
#define CVAR_INTERNAL_RESOLUTION "gSettings.InternalResolution"
#define CVAR_MSAA_VALUE "gSettings.MSAAValue"
#define CVAR_SDL_WINDOWED_FULLSCREEN "gSettings.SdlWindowedFullscreen"
#define CVAR_TEXTURE_FILTER "gSettings.TextureFilter"
#define CVAR_IMGUI_CONTROLLER_NAV "gSettings.ControlNav"
#define CVAR_CONSOLE_WINDOW_OPEN "gOpenWindows.Console"
#define CVAR_CONTROLLER_CONFIGURATION_WINDOW_OPEN "gOpenWindows.ControllerConfiguration"
#define CVAR_CONTROLLER_DISCONNECTED_WINDOW_OPEN "gOpenWindows.ControllerDisconnected"
#define CVAR_CONTROLLER_REORDERING_WINDOW_OPEN "gOpenWindows.ControllerReordering"
#define CVAR_GFX_DEBUGGER_WINDOW_OPEN "gOpenWindows.GfxDebugger"
#define CVAR_STATS_WINDOW_OPEN "gOpenWindows.Stats"
#define CVAR_ENABLE_MULTI_VIEWPORTS "gSettings.EnableMultiViewports"
#define CVAR_LOW_RES_MODE "gSettings.LowResMode"
#define CVAR_SIMULATED_INPUT_LAG "gSettings.SimulatedInputLag"
#define CVAR_GAME_OVERLAY_FONT "gSettings.OverlayFont"
#define CVAR_MENU_BAR_OPEN "gSettings.OpenMenuBar"
#define CVAR_PREFIX_CONTROLLERS "gSettings.Controllers"
#define CVAR_PREFIX_ADVANCED_RESOLUTION "gSettings.AdvancedResolution"
#define CVAR_AUDIO_CHANNELS_SETTING "gAudioChannelsSetting"
#define CVAR_ALLOW_BACKGROUND_INPUTS "gAllowBackgroundInputs"
#define CVAR_SCRIPT_SAFE_LEVEL "gScriptSafeLevel"

#ifndef SDL_HINT_JOYSTICK_THREAD
#define SDL_HINT_JOYSTICK_THREAD "SDL_JOYSTICK_THREAD"
#endif

#ifndef SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS
#define SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS "SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS"
#endif

#ifndef SDL_HINT_TOUCH_MOUSE_EVENTS
#define SDL_HINT_TOUCH_MOUSE_EVENTS "SDL_TOUCH_MOUSE_EVENTS"
#endif

#ifndef SDL_HINT_VIDEO_ALLOW_SCREENSAVER
#define SDL_HINT_VIDEO_ALLOW_SCREENSAVER "SDL_VIDEO_ALLOW_SCREENSAVER"
#endif

#endif
