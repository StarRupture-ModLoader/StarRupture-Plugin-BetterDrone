#pragma once
#include <plugin_interface.h>

IPluginSelf* GetSelf();

// On loaders older than 1.22.0, RELOAD runs shutdown on the render thread.
// Game objects are only touched where OnGameThread() is true: the thread the
// last engine tick ran on (NoteGameThread, called at the top of every tick).
// False until the first tick.
void NoteGameThread();
bool OnGameThread();

// do/while(0), so a following `else` binds to the caller's `if`, not the logger check.
#define LOG_TRACE(format, ...) do { if (auto s = GetSelf()) s->logger->Trace(s, format, ##__VA_ARGS__); } while (0)
#define LOG_DEBUG(format, ...) do { if (auto s = GetSelf()) s->logger->Debug(s, format, ##__VA_ARGS__); } while (0)
#define LOG_INFO(format, ...)  do { if (auto s = GetSelf()) s->logger->Info (s, format, ##__VA_ARGS__); } while (0)
#define LOG_WARN(format, ...)  do { if (auto s = GetSelf()) s->logger->Warn (s, format, ##__VA_ARGS__); } while (0)
#define LOG_ERROR(format, ...) do { if (auto s = GetSelf()) s->logger->Error(s, format, ##__VA_ARGS__); } while (0)
