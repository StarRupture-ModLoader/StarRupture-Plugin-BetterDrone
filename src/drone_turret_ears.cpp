#include "drone_turret_ears.h"
#include "drone_body_sound.h"
#include "drone_fields.h"
#include "named_object.h"
#include "plugin_helpers.h"
#include <Chimera_classes.hpp>
#include <Engine_classes.hpp>
#include <atomic>
#include <chrono>
#include <cstdint>

namespace
{
    // The game starts a shot's cosmetics in one of two places, never both, and
    // neither is reflected. Reference arguments arrive as pointers, all valid
    // only during the call. Both run on the game thread.
    //
    // ACrRifleTurretBase::CosmeticHit: the game draws the turret, and its
    // Blueprint plays the shot sound there.
    using CosmeticHit_t = void (__fastcall*)(SDK::ACrRifleTurretBase* turret, const SDK::FHitResult* hit);
    // CrTurretHelpers::CosmeticShoot: the game does not draw the turret, and
    // only spawns effects. Called for the tracer, then for the muzzle flash.
    using CosmeticShoot_t = void (__fastcall*)(const SDK::FHitResult* hit, const void* system,
        const void* effectParams, SDK::UWorld* world);

    constexpr const char* kHitPattern =
        "48 89 5C 24 08 57 48 81 EC 20 01 00 00 48 8B F9 48 8B DA 48 8D 4C 24 20 E8 ?? ?? ?? ?? "
        "48 8D 44 24 20 BA 02 00 00 00 66 0F 1F 84 00 00 00 00 00 48 8D 80 80 00 00 00 0F 10 03 0F 10 4B 10";
    constexpr const char* kShootPattern =
        "48 8B C4 55 48 8D A8 38 FF FF FF 48 81 EC C0 01 00 00 48 89 58 08 49 8B D9 48 89 70 18 49 8B F0 "
        "48 89 78 20 48 8B F9 4C 89 70 E0 48 8B CA 4C 8B F2 E8 ?? ?? ?? ?? 48 85 C0 0F 84 ?? ?? ?? ??";

#ifdef BD_DEV_ROWS
    // Used when the loader's version map has no row for the running build. The
    // loader checks the pattern, and on a matching exe the address too.
    constexpr PluginScanCandidate kHitDevRows[] = {
        { 131596, 0x6DEEC2A7, 0x0F52E000, kHitPattern, 0, 0, 0, 0x0736FE50 },
        { 129402, 0x6499F129, 0x0F482000, kHitPattern, 0, 0, 0, 0x0736C160 },
    };
    constexpr PluginScanCandidate kShootDevRows[] = {
        { 131596, 0x6DEEC2A7, 0x0F52E000, kShootPattern, 0, 0, 0, 0x07522620 },
        { 129402, 0x6499F129, 0x0F482000, kShootPattern, 0, 0, 0, 0x0751C8F0 },
    };
#endif

    // Distances in centimetres. A shot fades out 102 m from the listener, so
    // past kStockRangeCm from the drone the game's own playback is silent.
    constexpr double kBodyRangeCm  = 10000.0;
    constexpr double kStockRangeCm = 10500.0;
    constexpr double kFullVolumeCm = 1000.0;
    constexpr double kNearVolume   = 0.8;
    constexpr double kFarVolume    = 0.1;

    // A fast turret fires 20 times a second. Spacing the copies, per turret and
    // over all of them, keeps the fire even instead of in bursts. A shot less
    // than half as far from the body as the last copy skips the gap over all of
    // them, so far fire cannot drown a turret beside it. Within kFullVolumeCm
    // every shot is as loud, so distances count as at least that: at most three
    // skips follow one another, or 40 copies a second.
    constexpr auto   kTurretGap    = std::chrono::milliseconds(150);
    constexpr auto   kAnyGap       = std::chrono::milliseconds(100);
    constexpr double kSameTurretCm = 250.0;
    constexpr auto   kLogInterval  = std::chrono::seconds(1);

    // More effect parameters than any turret has: the array is not the one
    // expected.
    constexpr int kMaxParams = 16;

    CosmeticHit_t   g_cosmeticHit = nullptr;
    CosmeticHit_t   g_origCosmeticHit = nullptr;
    HookHandle      g_hookHit = nullptr;
    CosmeticShoot_t g_cosmeticShoot = nullptr;
    CosmeticShoot_t g_origCosmeticShoot = nullptr;
    HookHandle      g_hookShoot = nullptr;

    std::atomic<bool> g_enabled{ true };
    // The drone is out and the option applies. Written by the tick.
    std::atomic<bool> g_active{ false };

    // Loaded by the tick. A turret that is not drawn has not loaded its own.
    NamedObject g_tier1Cue{ "S_TurretT1_Shot_Cue",
        "/Game/Chimera/Audio/Buildings/TurretT1/S_TurretT1_Shot_Cue.S_TurretT1_Shot_Cue" };
    // The Tier 2 turret and the defense cannon share this one.
    NamedObject g_tier2Cue{ "S_TurretT2_Shot_Cue",
        "/Game/Chimera/Audio/Buildings/TurretT2/S_TurretT2_Shot_Cue.S_TurretT2_Shot_Cue" };

    // Game thread only. The names are set by the tick before g_active.
    SDK::FName g_tracerParam;
    SDK::FName g_tier1Asset;
    bool       g_namesSet = false;

    // Where and when the latest copied turrets fired; a turret is known by its
    // muzzle's place.
    struct CopiedTurret
    {
        SDK::FVector                          at{};
        std::chrono::steady_clock::time_point time{};
    };
    CopiedTurret g_turrets[8];
    std::chrono::steady_clock::time_point g_lastCopy;
    double                                g_lastCopyFromBody = 0.0;
    std::chrono::steady_clock::time_point g_lastLog;

    // Where the shot starts, when that is near the parked character.
    const SDK::FVector* ShotNearBody(const SDK::FHitResult* hit)
    {
        const SDK::FVector* at = DroneFields::TraceStart.In(hit);
        return at && at->GetDistanceTo(BodyPosition()) <= kBodyRangeCm ? at : nullptr;
    }

    // The entry for this turret, or the one to replace with it. Null when this
    // shot comes too soon after another copy.
    CopiedTurret* SlotFor(const SDK::FVector& at, double fromBody, std::chrono::steady_clock::time_point now)
    {
        const bool muchCloser = 2.0 * (fromBody > kFullVolumeCm ? fromBody : kFullVolumeCm) < g_lastCopyFromBody;
        if (now - g_lastCopy < kAnyGap && !muchCloser)
            return nullptr;

        CopiedTurret* oldest = &g_turrets[0];
        for (CopiedTurret& turret : g_turrets)
        {
            if (turret.at.GetDistanceTo(at) <= kSameTurretCm)
                return now - turret.time < kTurretGap ? nullptr : &turret;
            if (turret.time < oldest->time)
                oldest = &turret;
        }
        return oldest;
    }

    // Plays a shot from near the body. cueFor is asked last, as it costs most.
    template <class CueFor>
    void CopyShot(const SDK::FVector& at, const char* source, CueFor cueFor)
    {
        const auto now = std::chrono::steady_clock::now();
        const double fromBody = at.GetDistanceTo(BodyPosition());
        CopiedTurret* slot = SlotFor(at, fromBody, now);
        if (!slot)
            return;

        SDK::USoundBase* cue = cueFor();
        if (!cue)
            return;

        if (!PlayAtBody(cue, VolumeByDistance(fromBody, kFullVolumeCm, kBodyRangeCm, kNearVolume, kFarVolume)))
            return;

        *slot = { at, now };
        g_lastCopy = now;
        g_lastCopyFromBody = fromBody;

        if (now - g_lastLog >= kLogInterval)
        {
            g_lastLog = now;
            LOG_INFO("DroneTurretEars: %s, %.0f m from the body, drone %.0f m away, %s",
                cue->GetName().c_str(), fromBody / 100.0, at.GetDistanceTo(DronePosition()) / 100.0, source);
        }
    }

    // True for the tracer's call: only its effect parameters have a Distance.
    bool IsTracer(const void* effectParams)
    {
        const auto* params = static_cast<const SDK::TArray<SDK::FCrMassTurretNiagaraSystemParam>*>(effectParams);
        if (!g_namesSet || !params || !params->IsValid() || params->Num() > kMaxParams)
            return false;

        const SDK::FCrMassTurretNiagaraSystemParam* entries = params->GetDataPtr();
        for (int i = 0; i < params->Num(); ++i)
        {
            const SDK::FName* name = DroneFields::TurretParamName.In(&entries[i]);
            if (name && *name == g_tracerParam)
                return true;
        }
        return false;
    }

    // The cue for the turret these tracer parameters belong to. Call only after
    // IsTracer: the parameters are stepped back from to the turret's own.
    SDK::USoundBase* CueForTracer(const void* effectParams)
    {
        if (!PluginMap::IsResolved(DroneFields::TraceNiagaraParams))
            return nullptr;

        const void* turretParams =
            static_cast<const uint8_t*>(effectParams) - DroneFields::TraceNiagaraParams.offset;
        const auto* asset = DroneFields::TurretDataAsset.In(turretParams);
        if (!asset)
            return nullptr;

        NamedObject& cue = asset->ObjectID.AssetPath.AssetName == g_tier1Asset ? g_tier1Cue : g_tier2Cue;
        return static_cast<SDK::USoundBase*>(cue.ref.Get());
    }

    void __fastcall Detour_CosmeticHit(SDK::ACrRifleTurretBase* turret, const SDK::FHitResult* hit)
    {
        if (OnGameThread() && g_active.load(std::memory_order_relaxed) && turret &&
            DroneFields::Features::TurretEarsDrawn.On())
        {
            // Within kStockRangeCm of the drone the game's own sound is heard.
            const SDK::FVector* at = ShotNearBody(hit);
            if (at && at->GetDistanceTo(DronePosition()) > kStockRangeCm)
                CopyShot(*at, "actor", [turret] { return turret->GetShootSound(); });
        }

        g_origCosmeticHit(turret, hit);
    }

    void __fastcall Detour_CosmeticShoot(const SDK::FHitResult* hit, const void* system,
        const void* effectParams, SDK::UWorld* world)
    {
        if (OnGameThread() && g_active.load(std::memory_order_relaxed) &&
            DroneFields::Features::TurretEarsUndrawn.On())
        {
            const SDK::FVector* at = ShotNearBody(hit);
            if (at && IsTracer(effectParams))
                CopyShot(*at, "no actor", [effectParams] { return CueForTracer(effectParams); });
        }

        g_origCosmeticShoot(hit, system, effectParams, world);
    }

    template <class Function>
    HookHandle Install(IPluginSelf* self, Function target, Function detour, Function* original)
    {
        if (!target)
            return nullptr;

        HookHandle hook = self->hooks->Hooks->Install(reinterpret_cast<uintptr_t>(target),
            reinterpret_cast<void*>(detour), reinterpret_cast<void**>(original));
        if (!hook)
            LOG_WARN("DroneTurretEars: hook installation failed");
        return hook;
    }

    void SetActive(bool active)
    {
        if (g_active.exchange(active, std::memory_order_relaxed) != active)
            LOG_INFO("DroneTurretEars: turret sounds near your body are %s", active ? "on" : "off");
    }
}

void ResolveDroneTurretEars(IPluginSelf* self, IPluginHookScanner* scanner)
{
    if (!self || !scanner)
        return;

    PluginScanRequest hit = PluginMap::Request(DroneFields::Keys::TurretHit,
        PLUGIN_MAP_PATTERN(kHitPattern), PLUGIN_SCAN_FUNCTION_START, PLUGIN_SCAN_FLAG_OPTIONAL);
    PluginScanRequest shoot = PluginMap::Request(DroneFields::Keys::TurretShoot,
        PLUGIN_MAP_PATTERN(kShootPattern), PLUGIN_SCAN_FUNCTION_START, PLUGIN_SCAN_FLAG_OPTIONAL);
#ifdef BD_DEV_ROWS
    hit.candidates = kHitDevRows;
    hit.candidateCount = static_cast<uint32_t>(sizeof(kHitDevRows) / sizeof(kHitDevRows[0]));
    shoot.candidates = kShootDevRows;
    shoot.candidateCount = static_cast<uint32_t>(sizeof(kShootDevRows) / sizeof(kShootDevRows[0]));
#endif
    g_cosmeticHit = reinterpret_cast<CosmeticHit_t>(scanner->Resolve(self, &hit));
    g_cosmeticShoot = reinterpret_cast<CosmeticShoot_t>(scanner->Resolve(self, &shoot));
}

void InitDroneTurretEars(IPluginSelf* self)
{
    if (!self || !self->hooks->Hooks || (!g_cosmeticHit && !g_cosmeticShoot))
    {
        LOG_WARN("DroneTurretEars: turret shot function not found on this game build, feature off");
        return;
    }
    if (!g_cosmeticHit)
        LOG_WARN("DroneTurretEars: drawn turret shot function not found on this game build, those turrets are off");
    if (!g_cosmeticShoot)
        LOG_WARN("DroneTurretEars: undrawn turret shot function not found on this game build, those turrets are off");

    g_hookHit = Install(self, g_cosmeticHit, &Detour_CosmeticHit, &g_origCosmeticHit);
    g_hookShoot = Install(self, g_cosmeticShoot, &Detour_CosmeticShoot, &g_origCosmeticShoot);
}

void SetDroneTurretEarsEnabled(bool enabled)
{
    g_enabled.store(enabled, std::memory_order_relaxed);
}

void TickDroneTurretEars()
{
    const bool drawn = g_hookHit && DroneFields::Features::TurretEarsDrawn.On();
    const bool undrawn = g_hookShoot && DroneFields::Features::TurretEarsUndrawn.On();
    const bool active = (drawn || undrawn) && g_enabled.load(std::memory_order_relaxed) &&
        DroneFields::Features::TurretEars.On() && BodySoundActive();

    if (active && undrawn)
    {
        if (!g_namesSet)
        {
            g_tracerParam = SDK::BasicFilesImplUtils::StringToName(L"Distance");
            g_tier1Asset = SDK::BasicFilesImplUtils::StringToName(L"DA_TurretTier1DesignParams");
            g_namesSet = !g_tracerParam.IsNone() && !g_tier1Asset.IsNone();
        }
        g_tier1Cue.Resolve(SDK::USoundBase::StaticClass());
        g_tier2Cue.Resolve(SDK::USoundBase::StaticClass());
    }

    SetActive(active);
}

void ShutdownDroneTurretEars(IPluginSelf* self)
{
    g_active.store(false, std::memory_order_relaxed);

    if (g_hookHit && self)
        self->hooks->Hooks->Remove(g_hookHit);
    if (g_hookShoot && self)
        self->hooks->Hooks->Remove(g_hookShoot);

    g_hookHit = nullptr;
    g_hookShoot = nullptr;
    g_origCosmeticHit = nullptr;
    g_origCosmeticShoot = nullptr;
    g_tier1Cue.Forget();
    g_tier2Cue.Forget();
}
