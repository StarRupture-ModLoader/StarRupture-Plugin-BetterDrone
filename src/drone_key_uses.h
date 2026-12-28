#pragma once

struct IPluginSelf;

// Tells the loader which keys BetterDrone uses and in which key mode each one
// works, for its Keys page. Does nothing on a loader without key modes.

// A key the tick polls because it follows one of the game's own.
enum class PolledKey { Sprint, Reload, HoldTakeAll };

// Fills the settings cache. Call once the config is initialised.
void InitDroneKeyUses(IPluginSelf* self);

// From OnConfigChanged, on any thread.
void NoteDroneKeySetting(const char* section, const char* key, const char* newValue);

// Game thread: the name of the game key a polled key resolved to.
void NoteDronePolledKey(PolledKey which, const char* keyName);

// Game thread: follows the drone mode and BetterDrone's own panel, and
// re-declares the keys when a setting, a feature or a polled key changed.
void TickDroneKeyUses();

// Game thread: switches both key modes off.
void ResetDroneKeyModes();

void ShutdownDroneKeyUses();
