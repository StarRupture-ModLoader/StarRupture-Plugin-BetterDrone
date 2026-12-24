#pragma once
#include <Engine_classes.hpp>

// While the drone is out, some sounds made near the parked character are
// played again for the player. This is what they share. Game thread only.

// Finds where the character and the drone are. Once a tick, before anything
// that asks about them.
void TickBodySound();
// The drone is out. The positions below hold only then.
bool BodySoundActive();
const SDK::FVector& BodyPosition();
const SDK::FVector& DronePosition();
// From nearVolume within `full` of the body to farVolume at `range`.
float VolumeByDistance(double distance, double full, double range, double nearVolume, double farVolume);
// Plays the cue flat, so where the drone is does not matter. False when there
// is no world to play it in.
bool PlayAtBody(SDK::USoundBase* cue, float volume);
