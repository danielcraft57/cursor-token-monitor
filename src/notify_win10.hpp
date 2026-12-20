#pragma once
#include <windows.h>
#include <shellapi.h>

// Identifiant requis pour que Win10/11 route les toasts vers le Centre de notifications
constexpr const wchar_t* kAppAumid = L"CursorTokenMonitor.Desktop";

void ApplyProcessAppIdentity();
void InitWin10Notifications();
void BindTrayForNotifications(NOTIFYICONDATAW* tray);
// Notification Windows 10 (Action Center) — severity 1=info, 2=warn, 3=critique
// soundVolume: 0=muet, 1=discret, 2=normal, 3=fort (alias systeme + gain session ~4% / 6% / 10%)
// Toast : titre + texte. Icone = app (gravite 1) ou symboles systeme orange/rouge (2–3), via NIIF_USER.
// Autres icones possibles : fichiers .ico dans app.rc (IDI_*) ou toasts WinRT avec image dediee.
void ShowWin10Notification(int severity, const wchar_t* title, const wchar_t* body, int soundVolume = 0);
