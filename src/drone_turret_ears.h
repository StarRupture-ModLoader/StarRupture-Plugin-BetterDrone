#pragma once
#include <plugin_interface.h>

// While the drone is out, the shots turrets fire near the parked character
// are played again for the player, louder the closer they are to it.
void ResolveDroneTurretEars(IPluginSelf* self, IPluginHookScanner* scanner);
void InitDroneTurretEars(IPluginSelf* self);
// The option, read at init and on a settings change.
void SetDroneTurretEarsEnabled(bool enabled);
// Game thread, after TickBodySound.
void TickDroneTurretEars();
void ShutdownDroneTurretEars(IPluginSelf* self);
