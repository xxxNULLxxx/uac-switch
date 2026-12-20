#pragma once
namespace id {
inline constexpr wchar_t Name[] = L"UAC Switch";
inline constexpr wchar_t Version[] = L"1.1.0";
inline constexpr wchar_t AppID[] = L"Local.UACSwitch.Desktop";
inline constexpr wchar_t Host[] = L"UACSwitch.Host.v1";
inline constexpr wchar_t PrefKey[] = L"Software\\UAC Switch";
inline constexpr wchar_t ARP[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\UAC Switch";
inline constexpr wchar_t Run[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline constexpr wchar_t Owner[] = L"UACSwitch.Desktop.v1";
inline constexpr wchar_t Policy[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System";
inline constexpr wchar_t Settings[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
inline constexpr wchar_t Background[] = L"--background";
inline constexpr wchar_t Enable[] = L"--review-enable";
inline constexpr wchar_t Disable[] = L"--review-disable";
} // namespace id
