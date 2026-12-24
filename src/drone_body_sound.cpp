#include "drone_body_sound.h"
#include "drone_fields.h"
#include "drone_interact.h"
#include "named_object.h"
#include "plugin_helpers.h"
#include <Chimera_classes.hpp>
#include <atomic>

namespace
{
    std::atomic<bool> g_active{ false };

    // The copies count against this limit (64 at once) in place of the cue's
    // own. A cue allows only a few at once, which the copies would share with
    // the game's unheard playback. Looked up by the tick.
    NamedObject g_copyLimit{ "Default_SC", "/Game/Chimera/AudioSettings/Concurrency/Default_SC.Default_SC" };

    // Game thread only: written by the tick, read by the detours.
    SDK::FVector g_body{};
    SDK::FVector g_drone{};
}

void TickBodySound()
{
    SDK::ACrCharacterPlayerBase* character = LocalPlayerCharacter();
    SDK::UCameraComponent* camera = nullptr;
    if (character && !DroneFields::Dead(character) && DroneFields::InDrone(character))
        camera = DroneFields::ValueOr(DroneFields::DroneCamera, character);

    if (!camera)
    {
        g_active.store(false, std::memory_order_relaxed);
        return;
    }

    g_body = character->K2_GetActorLocation();
    g_drone = camera->K2_GetComponentLocation();
    g_copyLimit.Resolve(SDK::USoundConcurrency::StaticClass());

    // The SDK looks a function up on its first call. A call with no sound does
    // that here, so it does not happen in the middle of a fight.
    if (!g_active.exchange(true, std::memory_order_relaxed))
        SDK::UGameplayStatics::PlaySound2D(PluginSdkRuntime::GetWorld(), nullptr, 1.0f, 1.0f, 0.0f,
            nullptr, nullptr, false);
}

bool BodySoundActive()
{
    return g_active.load(std::memory_order_relaxed);
}

const SDK::FVector& BodyPosition()
{
    return g_body;
}

const SDK::FVector& DronePosition()
{
    return g_drone;
}

float VolumeByDistance(double distance, double full, double range, double nearVolume, double farVolume)
{
    if (distance <= full)
        return static_cast<float>(nearVolume);
    return static_cast<float>(nearVolume - (nearVolume - farVolume) * (distance - full) / (range - full));
}

bool PlayAtBody(SDK::USoundBase* cue, float volume)
{
    SDK::UWorld* world = PluginSdkRuntime::GetWorld();
    if (!world)
        return false;

    // Null while the limit is not found: the cue's own then applies.
    SDK::UGameplayStatics::PlaySound2D(world, cue, volume, 1.0f, 0.0f,
        static_cast<SDK::USoundConcurrency*>(g_copyLimit.ref.Get()), nullptr, false);
    return true;
}
