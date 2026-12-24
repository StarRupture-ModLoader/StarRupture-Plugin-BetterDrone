#pragma once

namespace DroneAudio
{
    // The drone's four independently-controlled sound channels, addressed by
    // key everywhere a volume is read, written, or migrated: DroneConfig's
    // panel storage, this file's own live-apply loop, and the panel rows
    // (the Master Volume convenience plus one row per channel). Keep this
    // the one place the four spellings are typed.
    enum VolIndex : int { kVolIdle = 0, kVolMovement, kVolRotation, kVolStation, kVolCount };
    constexpr const char* kVolumeKeys[kVolCount] = { "IdleVolume", "MovementVolume", "RotationVolume", "StationVolume" };

    void Initialize();
    void Shutdown();

    // Puts the dialogue component back and drops every cached component. Call
    // when a world ends, since nothing found in it outlives it.
    void OnWorldEnd();

    // Puts every drone and station sound back to the game's own volume and
    // drops the caches, for the moment the audio section is turned off by the
    // host. Game thread only.
    void ResetVolumes();
    void Tick(float deltaSeconds);
    void ApplySavedConfig();

    // Stores one already-known volume value (a live drag on a panel row, or
    // the panel's own master control) straight into the atomic, without
    // re-reading the config file. Requests the next tick apply it.
    void SetVolume(const char* key, float value);

    // While the drone is out, the character's spoken lines (rupture warnings,
    // hunger and other status lines) play at full volume however far away the
    // character is. Game thread, once per tick, also while the feature is off:
    // it puts things back.
    void TickVoice();

    // "Hear Voice Prompts In Drone Mode", as the loader reports it. Any thread.
    void SetVoiceEnabled(bool enabled);

    // Puts the character's dialogue back at once. Off the game thread it only
    // warns.
    void ShutdownVoice();
}
