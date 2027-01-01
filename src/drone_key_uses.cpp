#include "drone_key_uses.h"

#include "drone_config.h"
#include "drone_fields.h"
#include "drone_interact.h"
#include "drone_key_vk.h"
#include "drone_ui.h"
#include "plugin_helpers.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace
{
    constexpr const char* kModeDrone     = "drone";
    constexpr const char* kModeWorld     = "world";
    constexpr const char* kModeMap       = "menu.map";
    constexpr const char* kModePanel     = "betterdrone-menu";
    constexpr const char* kModeAlways    = nullptr;

    constexpr size_t kKeyNameSize = 64;

    struct Settings
    {
        char interactKey[kKeyNameSize];
        char mapKey[kKeyNameSize];
        char centreKey[kKeyNameSize];
        char toggleKey[kKeyNameSize];
        char boostKey[kKeyNameSize];
        char slowKey[kKeyNameSize];
        char prevPresetKey[kKeyNameSize];
        char nextPresetKey[kKeyNameSize];
        char laserKey[kKeyNameSize];
        bool interact;
        bool map;
        bool escPause;
        bool footDigits;
        bool footWheel;
        bool droneWheel;
    };

    struct KeySetting
    {
        const char* section;
        const char* key;
        char (Settings::*name)[kKeyNameSize];
        const char* fallback;
    };

    struct BoolSetting
    {
        const char* section;
        const char* key;
        bool Settings::*on;
    };

    constexpr KeySetting kKeySettings[] = {
        { "Interaction", "Interact Key",        &Settings::interactKey,   "E" },
        { "Interaction", "Map Key",             &Settings::mapKey,        "M" },
        { "Interaction", "Map Centre Key",      &Settings::centreKey,     "C" },
        { "Controls",    "Toggle Key",          &Settings::toggleKey,     "F10" },
        { "Controls",    "Boost Key",           &Settings::boostKey,      DroneConfig::kBoostKeyFollowsSprint },
        { "Controls",    "Slow Key",            &Settings::slowKey,       "LeftControl" },
        { "Controls",    "Previous Preset Key", &Settings::prevPresetKey, "Hyphen" },
        { "Controls",    "Next Preset Key",     &Settings::nextPresetKey, "Equals" },
        { "Controls",    "Mining Laser Key",    &Settings::laserKey,      "G" },
    };

    constexpr BoolSetting kBoolSettings[] = {
        { "Interaction", "Interact In Drone Mode",                 &Settings::interact },
        { "Interaction", "Map In Drone Mode",                      &Settings::map },
        { "Interaction", "Esc Opens Pause Menu In Drone Mode",     &Settings::escPause },
        { "Interaction", "Number Keys Pick Hotbar On Foot",        &Settings::footDigits },
        { "Interaction", "Mouse Wheel Picks Hotbar On Foot",       &Settings::footWheel },
        { "Interaction", "Mouse Wheel Picks Hotbar In Drone Mode", &Settings::droneWheel },
    };

    IPluginSelf*      s_self = nullptr;
    std::mutex        s_settingsMutex;
    Settings          s_settings{};
    std::atomic<bool> s_dirty{ true };

    // Game thread only. Each polled key starts on the key its poll falls back to.
    char     s_sprintName[kKeyNameSize] = "LeftShift";
    char     s_reloadName[kKeyNameSize] = "R";
    char     s_holdName[kKeyNameSize]   = "E";
    unsigned s_features     = 0;
    bool     s_modesDeclared = false;
    bool     s_droneModeOn   = false;
    bool     s_panelModeOn   = false;

    struct Use
    {
        std::string combo;
        const char* mode;
        std::string description;
    };

    // One declaration per combination and mode: a second use joins the first.
    void Add(std::vector<Use>& uses, const char* combo, const char* mode, const char* description)
    {
        if (!combo[0] || _stricmp(combo, "None") == 0)
            return;

        for (Use& use : uses)
        {
            if (use.mode == mode && _stricmp(use.combo.c_str(), combo) == 0)
            {
                use.description += ' ';
                use.description += description;
                return;
            }
        }
        uses.push_back({ combo, mode, description });
    }

    // A held combination such as Shift+C is let go, and for the laser polled, by
    // its bare key. When that key is declared only for another mode, the loader
    // holds it back in the drone and the combination sticks or never works.
    void AddBareKey(std::vector<Use>& uses, const char* combo, const char* description)
    {
        if (!std::strchr(combo, '+'))
            return;

        char bare[kKeyNameSize] = {};
        ExtractBaseKey(combo, bare, sizeof(bare));

        bool elsewhere = false;
        for (const Use& use : uses)
        {
            if (_stricmp(use.combo.c_str(), bare) != 0)
                continue;
            if (use.mode == kModeDrone || use.mode == kModeAlways)
                return;
            elsewhere = true;
        }
        if (elsewhere)
            Add(uses, bare, kModeDrone, description);
    }

    unsigned FeatureBits()
    {
        namespace F = DroneFields::Features;
        const bool on[] = {
            F::Limits.On(), F::Audio.On(), F::Speedometer.On(), F::MiningLaser.On(), F::MapOpen.On(),
            F::MapFollow.On(), F::Interaction.On(), F::HoldTakeAll.On(), F::HotbarPage.On(),
            F::HotbarSelect.On(), F::BuildMenu.On(), F::PlacementCancel.On(), F::EscPause.On(),
        };
        unsigned bits = 0;
        for (bool each : on)
            bits = (bits << 1) | (each ? 1u : 0u);
        return bits;
    }

    std::vector<Use> CollectUses(const Settings& s)
    {
        namespace F = DroneFields::Features;
        std::vector<Use> uses;

        if (F::Limits.On() || F::Audio.On() || F::Speedometer.On())
        {
            Add(uses, s.toggleKey, kModeAlways, "Opens or closes the BetterDrone menu.");
            Add(uses, "Escape", kModePanel, "Closes the BetterDrone menu.");
            Add(uses, "Q", kModePanel, "Closes the BetterDrone menu.");
        }

        if (F::Limits.On())
        {
            const bool follows = strcmp(s.boostKey, DroneConfig::kBoostKeyFollowsSprint) == 0;
            Add(uses, follows ? s_sprintName : s.boostKey, kModeDrone, "Moves the drone faster.");
            Add(uses, s.slowKey, kModeDrone, "Moves the drone slower.");
            Add(uses, s.prevPresetKey, kModeDrone, "Switches to a slower speed preset.");
            Add(uses, s.nextPresetKey, kModeDrone, "Switches to a faster speed preset.");
        }

        if (F::MiningLaser.On())
        {
            Add(uses, s.laserKey, kModeDrone, "Hold to mine ore with a laser.");
            Add(uses, s_reloadName, kModeDrone, "Vents the mining laser's heat.");
        }

        if (F::Interaction.On() && s.interact)
        {
            Add(uses, s.interactKey, kModeDrone, "Opens containers and doors.");
            if (F::HoldTakeAll.On())
                Add(uses, s_holdName, kModeDrone, "Hold to take everything.");
        }

        if (F::MapOpen.On() && s.map)
        {
            Add(uses, s.mapKey, kModeDrone, "Opens the map.");
            Add(uses, s.mapKey, kModeMap, "Closes the map.");
        }

        if (F::MapFollow.On())
            Add(uses, s.centreKey, kModeMap, "Switches the map between you and the drone.");

        if (F::HotbarSelect.On())
        {
            static constexpr const char* kDigits[] = {
                "Zero", "One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine",
            };
            for (const char* digit : kDigits)
            {
                Add(uses, digit, kModeDrone, "Picks a building from the hotbar.");
                if (s.footDigits)
                    Add(uses, digit, kModeWorld, "Picks a hotbar slot in delete mode.");
            }
            if (s.droneWheel)
                Add(uses, "Wheel", kModeDrone, "Steps through the buildings on the hotbar.");
            if (s.footWheel)
                Add(uses, "Wheel", kModeWorld, "Steps through the buildings and weapons on the hotbar.");
        }

        if (F::HotbarPage.On())
            Add(uses, "Ctrl+Wheel", kModeDrone, "Switches the hotbar page.");

        for (const char* key : { "Q", "B" })
        {
            if (F::BuildMenu.On())
                Add(uses, key, kModeDrone, "Closes the building menu and keeps the drone out.");
            if (F::PlacementCancel.On())
                Add(uses, key, kModeDrone, "Cancels a placement and keeps the drone out.");
        }

        if (F::EscPause.On() && s.escPause)
            Add(uses, "Escape", kModeDrone, "Opens the pause menu.");

        if (F::Limits.On())
        {
            AddBareKey(uses, s.boostKey, "Part of the boost key combination.");
            AddBareKey(uses, s.slowKey, "Part of the slow key combination.");
        }
        if (F::MiningLaser.On())
            AddBareKey(uses, s.laserKey, "Part of the mining laser key combination.");

        return uses;
    }

    void DeclareKeys(const IPluginInputEvents* input)
    {
        Settings settings;
        {
            std::lock_guard<std::mutex> lock(s_settingsMutex);
            settings = s_settings;
        }

        if (PluginClearDeclaredKeyUseFunc clear = PluginOptClearDeclaredKeyUse(input))
        {
            clear();
            PluginKeyModesAfterCall();
        }
        for (const Use& use : CollectUses(settings))
            PluginDeclareKeyUse(input, use.combo.c_str(), use.description.c_str(), use.mode);

        // BetterCheats opens its window with the same key by default: one press
        // opens both, and neither window takes the key from the other.
        if (settings.toggleKey[0] && _stricmp(settings.toggleKey, "None") != 0)
            PluginDeclareSharedKey(input, settings.toggleKey, "BetterCheats");
    }

    // Tells the loader only when the mode changes.
    void SetKeyMode(const char* mode, bool& current, bool on)
    {
        if (on == current || !s_self)
            return;

        current = on;
        PluginSetMode(s_self->hooks->Input, mode, on);
    }
}

void InitDroneKeyUses(IPluginSelf* self)
{
    using DroneConfig::Config;

    Settings settings{};
    Config::ReadInteractKey(settings.interactKey, kKeyNameSize);
    Config::ReadMapKey(settings.mapKey, kKeyNameSize);
    Config::ReadMapCentreKey(settings.centreKey, kKeyNameSize);
    Config::ReadToggleKey(settings.toggleKey, kKeyNameSize);
    Config::ReadBoostKey(settings.boostKey, kKeyNameSize);
    Config::ReadSlowKey(settings.slowKey, kKeyNameSize);
    Config::ReadPrevPresetKey(settings.prevPresetKey, kKeyNameSize);
    Config::ReadNextPresetKey(settings.nextPresetKey, kKeyNameSize);
    Config::ReadMiningLaserKey(settings.laserKey, kKeyNameSize);
    settings.interact   = Config::ReadInteractInDroneMode();
    settings.map        = Config::ReadMapInDroneMode();
    settings.escPause   = Config::ReadEscPauseInDrone();
    settings.footDigits = Config::ReadHotbarKeysOnFoot();
    settings.footWheel  = Config::ReadHotbarWheelOnFoot();
    settings.droneWheel = Config::ReadHotbarWheelInDrone();
    {
        std::lock_guard<std::mutex> lock(s_settingsMutex);
        s_settings = settings;
    }
    s_self = self;
    s_dirty.store(true);
}

void NoteDroneKeySetting(const char* section, const char* key, const char* newValue)
{
    for (const KeySetting& setting : kKeySettings)
    {
        if (strcmp(section, setting.section) != 0 || strcmp(key, setting.key) != 0)
            continue;

        std::lock_guard<std::mutex> lock(s_settingsMutex);
        snprintf(s_settings.*setting.name, kKeyNameSize, "%s",
                 newValue && newValue[0] ? newValue : setting.fallback);
        s_dirty.store(true);
        return;
    }

    for (const BoolSetting& setting : kBoolSettings)
    {
        if (strcmp(section, setting.section) != 0 || strcmp(key, setting.key) != 0)
            continue;

        std::lock_guard<std::mutex> lock(s_settingsMutex);
        s_settings.*setting.on = newValue && (strcmp(newValue, "1") == 0 || _stricmp(newValue, "true") == 0);
        s_dirty.store(true);
        return;
    }
}

void NoteDronePolledKey(PolledKey which, const char* keyName)
{
    char (&name)[kKeyNameSize] = which == PolledKey::Sprint ? s_sprintName
                               : which == PolledKey::Reload ? s_reloadName
                                                            : s_holdName;
    if (strcmp(name, keyName) == 0)
        return;

    snprintf(name, kKeyNameSize, "%s", keyName);
    s_dirty.store(true);
}

void TickDroneKeyUses()
{
    if (!s_self)
        return;

    const IPluginInputEvents* input = s_self->hooks->Input;
    if (!s_modesDeclared)
    {
        s_modesDeclared = true;
        PluginDeclareMode(input, kModePanel, "BetterDrone menu open");
        // The loader holds a key back only once it knows the key's mode is off.
        PluginSetMode(input, kModeDrone, false);
        PluginSetMode(input, kModePanel, false);
    }
    SetKeyMode(kModeDrone, s_droneModeOn, IsLocalPlayerInDrone());
    SetKeyMode(kModePanel, s_panelModeOn, IsDronePanelOpen());

    const unsigned features = FeatureBits();
    if (s_dirty.exchange(false) || features != s_features)
    {
        s_features = features;
        DeclareKeys(input);
    }
}

void ResetDroneKeyModes()
{
    SetKeyMode(kModeDrone, s_droneModeOn, false);
    SetKeyMode(kModePanel, s_panelModeOn, false);
}

void ShutdownDroneKeyUses()
{
    s_self          = nullptr;
    s_modesDeclared = false;
    s_droneModeOn   = false;
    s_panelModeOn   = false;
    s_dirty.store(true);
}
