#pragma once
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <reason.h>
#include "prefs.h"
namespace sys {
inline bool Admin() {
    alignas(DWORD) BYTE storage[SECURITY_MAX_SID_SIZE]{};
    DWORD size = sizeof(storage);
    BOOL isAdmin = FALSE;
    return CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, storage, &size) &&
           CheckTokenMembership(nullptr, storage, &isAdmin) && isAdmin;
}
// The elevated entry point is a visible, cancellable *review* window. There
// is deliberately no command line that sets policy or restarts Windows.
inline DWORD LaunchReview(HWND owner, int target, HANDLE& process) {
    wchar_t exe[MAX_PATH]{};
    if (!prefs::Exe(exe))
        return ERROR_FILENAME_EXCED_RANGE;
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.hwnd = owner;
    info.lpVerb = L"runas";
    info.lpFile = exe;
    info.lpParameters = target == 1 ? id::Enable : id::Disable;
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info))
        return GetLastError();
    process = info.hProcess;
    return process ? ERROR_SUCCESS : ERROR_INVALID_HANDLE;
}
inline DWORD Reboot() {
    HANDLE token{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
        return GetLastError();
    TOKEN_PRIVILEGES tp{}, previous{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    DWORD size = 0, result = ERROR_SUCCESS;
    if (!LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid))
        result = GetLastError();
    else {
        SetLastError(ERROR_SUCCESS);
        BOOL adjusted = AdjustTokenPrivileges(token, FALSE, &tp, sizeof(previous), &previous, &size);
        result = GetLastError();
        if (adjusted && result == ERROR_SUCCESS) {
            if (!ExitWindowsEx(EWX_REBOOT, SHTDN_REASON_MAJOR_SOFTWARE | SHTDN_REASON_MINOR_RECONFIG |
                                               SHTDN_REASON_FLAG_PLANNED))
                result = GetLastError();
            AdjustTokenPrivileges(token, FALSE, &previous, 0, nullptr, nullptr);
        }
        if (!adjusted && !result)
            result = ERROR_PRIVILEGE_NOT_HELD;
    }
    CloseHandle(token);
    return result;
}
} // namespace sys
