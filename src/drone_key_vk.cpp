#include "drone_key_vk.h"
#include "plugin_helpers.h"
#include <windows.h>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace
{
    constexpr struct { const char* name; int vk; } kKeys[] = {
        { "Zero", '0' }, { "One", '1' }, { "Two", '2' }, { "Three", '3' }, { "Four", '4' },
        { "Five", '5' }, { "Six", '6' }, { "Seven", '7' }, { "Eight", '8' }, { "Nine", '9' },
        { "F1", VK_F1 }, { "F2", VK_F2 }, { "F3", VK_F3 }, { "F4", VK_F4 },
        { "F5", VK_F5 }, { "F6", VK_F6 }, { "F7", VK_F7 }, { "F8", VK_F8 },
        { "F9", VK_F9 }, { "F10", VK_F10 }, { "F11", VK_F11 }, { "F12", VK_F12 },
        { "LeftShift", VK_LSHIFT }, { "RightShift", VK_RSHIFT },
        { "LeftControl", VK_LCONTROL }, { "RightControl", VK_RCONTROL },
        { "LeftAlt", VK_LMENU }, { "RightAlt", VK_RMENU },
        { "SpaceBar", VK_SPACE }, { "Tab", VK_TAB }, { "CapsLock", VK_CAPITAL },
        { "LeftMouseButton", VK_LBUTTON }, { "RightMouseButton", VK_RBUTTON },
        { "MiddleMouseButton", VK_MBUTTON },
        { "ThumbMouseButton", VK_XBUTTON1 }, { "ThumbMouseButton2", VK_XBUTTON2 },
    };

    // GetAsyncKeyState is global, so a key polled with it only counts while the
    // game's own window has focus, not when it is held in another window.
    bool GameHasFocus()
    {
        HWND fg = GetForegroundWindow();
        if (!fg)
            return false;

        DWORD fgProcessId = 0;
        GetWindowThreadProcessId(fg, &fgProcessId);
        return fgProcessId == GetCurrentProcessId();
    }

    bool KeyPhysicallyDown(int vk)
    {
        // GetAsyncKeyState reads the physical mouse buttons, the loader and the
        // game the ones the player swapped in Windows.
        if ((vk == VK_LBUTTON || vk == VK_RBUTTON) && GetSystemMetrics(SM_SWAPBUTTON))
            vk = vk == VK_LBUTTON ? VK_RBUTTON : VK_LBUTTON;
        return vk != 0 && (GetAsyncKeyState(vk) & 0x8000) != 0;
    }
}

int KeyNameToVk(const char* name)
{
    if (!name || !name[0])
        return 0;

    const int letter = std::toupper(static_cast<unsigned char>(name[0]));
    if (name[1] == '\0' && letter >= 'A' && letter <= 'Z')
        return letter;

    for (const auto& entry : kKeys)
        if (_stricmp(name, entry.name) == 0)
            return entry.vk;

    return 0;
}

void ExtractBaseKey(const char* combo, char* outBuf, size_t outSize)
{
    const char* base = combo ? combo : "";
    const char* lastPlus = std::strrchr(base, '+');
    if (lastPlus)
        base = lastPlus + 1;

    snprintf(outBuf, outSize, "%s", base);
}

bool FreshKeyPress(int vk, bool& wasDown)
{
    const bool down  = KeyPhysicallyDown(vk) && GameHasFocus();
    const bool fresh = down && !wasDown;
    wasDown = down;
    return fresh;
}

bool PolledKeyDown(int vk)
{
    if (vk == 0)
        return false;

    const IPluginInputEvents* input = GetSelf()->hooks->Input;
    if (PluginIsKeyInputLive(input))
    {
        if (vk >= 'A' && vk <= 'Z')
        {
            const char letter[] = { static_cast<char>(vk), '\0' };
            return input->IsKeyHeld(letter);
        }
        for (const auto& entry : kKeys)
            if (entry.vk == vk)
                return input->IsKeyHeld(entry.name);
    }

    return KeyPhysicallyDown(vk) && GameHasFocus();
}
