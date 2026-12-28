#pragma once
#include <cstddef>

// Maps a UE key name -- as the loader spells a keybind combo's base key, or
// as FKey::KeyName reports an applied Enhanced Input mapping -- to a Windows
// VK code. Covers letters, digits, function keys, the six modifiers, a few
// named keyboard keys, and the five mouse buttons: the realistic set both
// call sites need. Returns 0 for anything else (a gamepad key, most likely)
// or a null/empty name.
int KeyNameToVk(const char* name);

// The text after the last '+' in a combo string ("Shift+K" -> "K"),
// or the whole string when there's no modifier prefix.
void ExtractBaseKey(const char* combo, char* outBuf, size_t outSize);

// Whether a key of the KeyNameToVk set is held down for the tick to act on.
// Asks the loader, which holds a key back while it belongs to another mod or
// to a text field, and reads the key itself on a loader that cannot answer.
bool PolledKeyDown(int vk);

// The key itself, whatever window has focus and whoever the key belongs to.
bool KeyPhysicallyDown(int vk);

// True on the call where the key itself goes down in the game's window.
// Called every tick with the caller's own `wasDown`, so a key that was already
// down when it became the plugin's to read is not a fresh press.
bool FreshKeyPress(int vk, bool& wasDown);
