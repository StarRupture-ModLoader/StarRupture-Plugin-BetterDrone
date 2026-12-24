#include "drone_enemy_ears.h"
#include "drone_fields.h"
#include "drone_interact.h"
#include "named_object.h"
#include "plugin_helpers.h"
#include <Chimera_classes.hpp>
#include <Engine_classes.hpp>
#include <atomic>
#include <chrono>
#include <cstdint>

namespace
{
    // UMassEnemyFXEventsProcessor::PlayOneShotAudioForEntity: the one place
    // the game starts an enemy's attack, taunt, dig-out, jump and explosion
    // sounds. Not reflected. Reference arguments arrive as pointers, all valid
    // only during the call. transformFragment is one FTransform, the enemy's.
    // A null cue does nothing. It runs on the game thread.
    using PlayOneShot_t = void (__fastcall*)(void* processor, const void* entityHandle, SDK::USoundBase* cue,
        void* playersManager, void* fxFragment, const void* transformFragment, const void* configFragment);

    // The first bytes of the function, with the stack size, the branch and the
    // stack argument offsets wildcarded.
    constexpr const char* kPlayOneShotPattern =
        "4D 85 C0 0F 84 ?? ?? ?? ?? 48 8B C4 56 41 54 41 55 41 56 48 81 EC ?? ?? ?? ?? 48 89 58 08 "
        "48 8B F1 48 89 68 10 4D 8B E1 48 8B AC 24 ?? ?? ?? ?? 4D 8B F0 48 89 78 18 4C 8B EA "
        "4C 89 78 D8 4C 8B BC 24 ?? ?? ?? ?? 48 8B 5D 10";

#ifdef BD_DEV_ROWS
    // Used when the loader's version map has no row for the running build. The
    // loader checks the pattern, and on a matching exe the address too.
    constexpr PluginScanCandidate kPlayOneShotDevRows[] = {
        { 131596, 0x6DEEC2A7, 0x0F52E000, kPlayOneShotPattern, 0, 0, 0, 0x08D9CCC0 },
        { 129402, 0x6499F129, 0x0F482000, kPlayOneShotPattern, 0, 0, 0, 0x08D896A0 },
    };
#endif

    // Distances in centimetres. Every enemy sound fades out within 50 m of the
    // listener, so past kStockRangeCm from the drone the game's own playback is
    // silent and nothing is heard twice.
    constexpr double kBodyRangeCm  = 6000.0;
    constexpr double kStockRangeCm = 5500.0;
    constexpr double kFullVolumeCm = 1000.0;
    constexpr double kFarVolume    = 0.25;

    // At most this many sounds are started in any window, so a swarm does not
    // bury everything else.
    constexpr int  kMaxSounds    = 4;
    constexpr auto kSoundWindow  = std::chrono::milliseconds(500);
    constexpr auto kLogInterval  = std::chrono::seconds(1);

    PlayOneShot_t g_playOneShot = nullptr;
    PlayOneShot_t g_origPlayOneShot = nullptr;
    HookHandle    g_hookPlayOneShot = nullptr;

    std::atomic<bool> g_enabled{ true };
    // The drone is out and the option applies. Written by the tick.
    std::atomic<bool> g_active{ false };

    // The copies count against this limit (64 at once) in place of the cue's
    // own. A cue allows only a few at once, which the copies would share with
    // the game's unheard playback. Looked up by the tick.
    NamedObject g_copyLimit{ "Default_SC", "/Game/Chimera/AudioSettings/Concurrency/Default_SC.Default_SC" };

    // Game thread only: written by the tick, read by the detour.
    SDK::FVector g_body{};
    SDK::FVector g_drone{};

    // When the last kMaxSounds sounds were started; g_nextSound is the oldest.
    std::chrono::steady_clock::time_point g_soundTimes[kMaxSounds];
    int g_nextSound = 0;
    std::chrono::steady_clock::time_point g_lastLog;

    // Plays the enemy's sound flat, at a volume set by how close the enemy is
    // to the parked character. Game thread.
    void PlayNearBody(SDK::USoundBase* cue, const void* transformFragment)
    {
        const SDK::FVector* at = DroneFields::TransformTranslation.In(
            static_cast<const SDK::FTransform*>(transformFragment));
        if (!at)
            return;

        const double fromBody = at->GetDistanceTo(g_body);
        const double fromDrone = at->GetDistanceTo(g_drone);
        if (fromBody > kBodyRangeCm || fromDrone <= kStockRangeCm)
            return;

        const auto now = std::chrono::steady_clock::now();
        if (now - g_soundTimes[g_nextSound] < kSoundWindow)
            return;

        SDK::UWorld* world = PluginSdkRuntime::GetWorld();
        if (!world)
            return;

        float volume = 1.0f;
        if (fromBody > kFullVolumeCm)
            volume = static_cast<float>(1.0 - (1.0 - kFarVolume) *
                (fromBody - kFullVolumeCm) / (kBodyRangeCm - kFullVolumeCm));

        // Null while the limit is not found: the cue's own then applies.
        SDK::UGameplayStatics::PlaySound2D(world, cue, volume, 1.0f, 0.0f,
            static_cast<SDK::USoundConcurrency*>(g_copyLimit.ref.Get()), nullptr, false);

        g_soundTimes[g_nextSound] = now;
        g_nextSound = (g_nextSound + 1) % kMaxSounds;

        if (now - g_lastLog >= kLogInterval)
        {
            g_lastLog = now;
            LOG_INFO("DroneEnemyEars: %s, %.0f m from the body, drone %.0f m away",
                cue->GetName().c_str(), fromBody / 100.0, fromDrone / 100.0);
        }
    }

    void __fastcall Detour_PlayOneShotAudioForEntity(void* processor, const void* entityHandle, SDK::USoundBase* cue,
        void* playersManager, void* fxFragment, const void* transformFragment, const void* configFragment)
    {
        // The game does nothing without a cue. Returning here also means the
        // relocated copy of that branch in the trampoline is never taken.
        if (!cue)
            return;

        // Before the game's own playback, so that without g_copyLimit the copy
        // still gets a slot ahead of the one that cannot be heard.
        if (OnGameThread() && g_active.load(std::memory_order_relaxed))
            PlayNearBody(cue, transformFragment);

        g_origPlayOneShot(processor, entityHandle, cue, playersManager, fxFragment, transformFragment, configFragment);
    }

    void SetActive(bool active)
    {
        if (g_active.exchange(active, std::memory_order_relaxed) != active)
            LOG_INFO("DroneEnemyEars: enemy sounds near your body are %s", active ? "on" : "off");
    }
}

void ResolveDroneEnemyEars(IPluginSelf* self, IPluginHookScanner* scanner)
{
    if (!self || !scanner)
        return;

    PluginScanRequest request = PluginMap::Request(DroneFields::Keys::EnemyOneShot,
        PLUGIN_MAP_PATTERN(kPlayOneShotPattern), PLUGIN_SCAN_FUNCTION_START, PLUGIN_SCAN_FLAG_OPTIONAL);
#ifdef BD_DEV_ROWS
    request.candidates = kPlayOneShotDevRows;
    request.candidateCount = static_cast<uint32_t>(sizeof(kPlayOneShotDevRows) / sizeof(kPlayOneShotDevRows[0]));
#endif
    g_playOneShot = reinterpret_cast<PlayOneShot_t>(scanner->Resolve(self, &request));
}

void InitDroneEnemyEars(IPluginSelf* self)
{
    if (!self || !g_playOneShot || !self->hooks->Hooks)
    {
        LOG_WARN("DroneEnemyEars: enemy sound function not found on this game build, feature off");
        return;
    }

    g_hookPlayOneShot = self->hooks->Hooks->Install(
        reinterpret_cast<uintptr_t>(g_playOneShot),
        reinterpret_cast<void*>(&Detour_PlayOneShotAudioForEntity),
        reinterpret_cast<void**>(&g_origPlayOneShot));
    if (!g_hookPlayOneShot)
        LOG_WARN("DroneEnemyEars: hook installation failed, feature off");
}

void SetDroneEnemyEarsEnabled(bool enabled)
{
    g_enabled.store(enabled, std::memory_order_relaxed);
}

void TickDroneEnemyEars()
{
    SDK::ACrCharacterPlayerBase* character = LocalPlayerCharacter();
    SDK::UCameraComponent* camera = nullptr;
    if (g_hookPlayOneShot && g_enabled.load(std::memory_order_relaxed) && DroneFields::Features::EnemyEars.On() &&
        character && !DroneFields::Dead(character) && DroneFields::InDrone(character))
        camera = DroneFields::ValueOr(DroneFields::DroneCamera, character);

    if (!camera)
    {
        SetActive(false);
        return;
    }

    g_body = character->K2_GetActorLocation();
    g_drone = camera->K2_GetComponentLocation();
    g_copyLimit.Resolve(SDK::USoundConcurrency::StaticClass());

    // The SDK looks a function up on its first call. A call with no sound does
    // that here, so it does not happen in the middle of a fight.
    if (!g_active.load(std::memory_order_relaxed))
        SDK::UGameplayStatics::PlaySound2D(PluginSdkRuntime::GetWorld(), nullptr, 1.0f, 1.0f, 0.0f,
            nullptr, nullptr, false);

    SetActive(true);
}

void ShutdownDroneEnemyEars(IPluginSelf* self)
{
    g_active.store(false, std::memory_order_relaxed);

    if (g_hookPlayOneShot && self)
        self->hooks->Hooks->Remove(g_hookPlayOneShot);

    g_hookPlayOneShot = nullptr;
    g_origPlayOneShot = nullptr;
}
