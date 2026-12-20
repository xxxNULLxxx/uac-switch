#pragma once
#include "identity.h"
#include <windows.h>
// UI-thread, one-shot registry notification. No pool, polling or background timers.
struct PolicyWatch {
    HKEY key{};
    HANDLE event{};
    bool armed{};
    void reset() {
        if (key)
            RegCloseKey(key);
        if (event)
            CloseHandle(event);
        key = nullptr;
        event = nullptr;
        armed = false;
    }
    ~PolicyWatch() { reset(); }
    bool arm(HKEY root = HKEY_LOCAL_MACHINE, LPCWSTR name = id::Policy) {
        if (armed)
            return true;
        if (!key && RegOpenKeyExW(root, name, 0, KEY_NOTIFY | KEY_WOW64_64KEY, &key))
            return false;
        if (!event)
            event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        armed = event && RegNotifyChangeKeyValue(key, FALSE, REG_NOTIFY_CHANGE_LAST_SET, event, TRUE) ==
                             ERROR_SUCCESS;
        if (!armed)
            reset();
        return armed;
    }
};
