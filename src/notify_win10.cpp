#include "notify_win10.hpp"
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <string>

namespace {

NOTIFYICONDATAW* gTrayRef = nullptr;

std::wstring ExePath() {
  wchar_t buf[MAX_PATH]{};
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return buf;
}

std::wstring StartMenuShortcutPath() {
  wchar_t programs[MAX_PATH]{};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, 0, programs))) return {};
  return std::wstring(programs) + L"\\Cursor Token Monitor.lnk";
}

// Raccourci Start Menu + AUMID : sans ca, Win10 avale souvent les toasts des apps non empaquetees
void EnsureStartMenuShortcut() {
  const std::wstring lnk = StartMenuShortcutPath();
  if (lnk.empty()) return;

  const std::wstring exe = ExePath();
  if (exe.empty()) return;

  HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const bool needUninit = SUCCEEDED(hr);
  if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return;

  IShellLinkW* link = nullptr;
  hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link));
  if (SUCCEEDED(hr) && link) {
    link->SetPath(exe.c_str());
    link->SetWorkingDirectory(exe.substr(0, exe.find_last_of(L'\\')).c_str());
    link->SetDescription(L"Cursor Token Monitor");

    IPropertyStore* props = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&props))) && props) {
      PROPVARIANT pv{};
      pv.vt = VT_LPWSTR;
      pv.pwszVal = const_cast<wchar_t*>(kAppAumid);
      props->SetValue(PKEY_AppUserModel_ID, pv);
      props->Commit();
      props->Release();
    }

    IPersistFile* file = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && file) {
      file->Save(lnk.c_str(), TRUE);
      file->Release();
    }
    link->Release();
  }

  if (needUninit) CoUninitialize();
}

} // namespace

void BindTrayForNotifications(NOTIFYICONDATAW* tray) { gTrayRef = tray; }

void InitWin10Notifications() {
  SetCurrentProcessExplicitAppUserModelID(kAppAumid);
  EnsureStartMenuShortcut();
}

void ShowWin10Notification(int severity, const wchar_t* title, const wchar_t* body) {
  if (!title || !body || !gTrayRef || !gTrayRef->cbSize) return;

  NOTIFYICONDATAW nid = *gTrayRef;
  nid.cbSize = sizeof(NOTIFYICONDATAW);
  nid.uFlags = NIF_INFO;
  // Icones systeme Win10 ; NIIF_NOSOUND : pas de bip (reglage utilisateur hors app)
  const UINT icon =
      severity >= 3 ? (NIIF_ERROR | NIIF_LARGE_ICON)
                    : severity >= 2 ? (NIIF_WARNING | NIIF_LARGE_ICON) : (NIIF_INFO | NIIF_LARGE_ICON);
  nid.dwInfoFlags = icon | NIIF_NOSOUND;

  wcsncpy_s(nid.szInfoTitle, title, _TRUNCATE);
  wcsncpy_s(nid.szInfo, body, _TRUNCATE);
  nid.uTimeout = 10000;
  Shell_NotifyIconW(NIM_MODIFY, &nid);
}
