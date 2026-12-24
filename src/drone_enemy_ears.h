#pragma once
#include <plugin_interface.h>

// While the drone is out, the sounds enemies make near the parked character
// are played again for the player, louder the closer they are to it.
void ResolveDroneEnemyEars(IPluginSelf* self, IPluginHookScanner* scanner);
void InitDroneEnemyEars(IPluginSelf* self);
// The option, read at init and on a settings change.
void SetDroneEnemyEarsEnabled(bool enabled);
// Game thread.
void TickDroneEnemyEars();
void ShutdownDroneEnemyEars(IPluginSelf* self);
