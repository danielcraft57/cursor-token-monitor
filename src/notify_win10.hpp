#pragma once
#include <windows.h>
#include <shellapi.h>

// Identifiant requis pour que Win10/11 route les toasts vers le Centre de notifications
constexpr const wchar_t* kAppAumid = L"CursorTokenMonitor.Desktop";

void InitWin10Notifications();
void BindTrayForNotifications(NOTIFYICONDATAW* tray);
// Notification Windows 10 (Action Center) — severity 1=info, 2=warn, 3=critique
void ShowWin10Notification(int severity, const wchar_t* title, const wchar_t* body);
