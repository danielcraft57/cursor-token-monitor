#include "notify_win10.hpp"
#include <mmsystem.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include <string>
#include <vector>

namespace {

NOTIFYICONDATAW* gTrayRef = nullptr;

std::wstring ExePath() {
  wchar_t buf[MAX_PATH]{};
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return buf;
}

std::wstring ToLower(std::wstring s) {
  for (wchar_t& c : s)
    if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
  return s;
}

bool PathsEqual(const std::wstring& a, const std::wstring& b) {
  return ToLower(a) == ToLower(b);
}

bool LooksLikeOurExe(const std::wstring& path) {
  const std::wstring low = ToLower(path);
  return low.find(L"cursor-token-monitor.exe") != std::wstring::npos;
}

std::wstring StartMenuShortcutPath() {
  wchar_t programs[MAX_PATH]{};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, 0, programs))) return {};
  return std::wstring(programs) + L"\\Cursor Token Monitor.lnk";
}

std::wstring PortableShortcutPath() {
  const std::wstring exe = ExePath();
  if (exe.empty()) return {};
  const size_t slash = exe.find_last_of(L'\\');
  if (slash == std::wstring::npos) return {};
  return exe.substr(0, slash + 1) + L"Cursor Token Monitor.lnk";
}

std::wstring TaskBarPinnedFolder() {
  wchar_t appData[MAX_PATH]{};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) return {};
  return std::wstring(appData) +
         L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar";
}

bool EnsureCom() {
  HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (SUCCEEDED(hr)) return true;
  return hr == RPC_E_CHANGED_MODE;
}

bool SetLinkAumid(IShellLinkW* link) {
  if (!link) return false;
  IPropertyStore* props = nullptr;
  if (FAILED(link->QueryInterface(IID_PPV_ARGS(&props))) || !props) return false;

  PROPVARIANT pv{};
  // Copie allouee : PropVariantClear peut liberer sans planter
  HRESULT init = InitPropVariantFromString(kAppAumid, &pv);
  bool ok = false;
  if (SUCCEEDED(init)) {
    ok = SUCCEEDED(props->SetValue(PKEY_AppUserModel_ID, pv));
    if (ok) props->Commit();
    PropVariantClear(&pv);
  }
  props->Release();
  return ok;
}

bool WriteShortcutWithAumid(const std::wstring& lnkPath, const std::wstring& exe) {
  if (lnkPath.empty() || exe.empty()) return false;
  const bool comOk = EnsureCom();
  if (!comOk && FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return false;

  bool ok = false;
  IShellLinkW* link = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link));
  if (SUCCEEDED(hr) && link) {
    const std::wstring work = exe.substr(0, exe.find_last_of(L'\\'));
    link->SetPath(exe.c_str());
    link->SetWorkingDirectory(work.c_str());
    link->SetDescription(L"Cursor Token Monitor");
    link->SetIconLocation(exe.c_str(), 0);
    link->SetShowCmd(SW_SHOW);
    SetLinkAumid(link);

    IPersistFile* file = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && file) {
      ok = SUCCEEDED(file->Save(lnkPath.c_str(), TRUE));
      file->Release();
    }
    link->Release();
  }
  return ok;
}

bool StampExistingShortcutAumid(const std::wstring& lnkPath, const std::wstring& ourExe) {
  if (lnkPath.empty()) return false;
  EnsureCom();

  IShellLinkW* link = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link));
  if (FAILED(hr) || !link) return false;

  IPersistFile* file = nullptr;
  bool ok = false;
  if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && file) {
    if (SUCCEEDED(file->Load(lnkPath.c_str(), STGM_READWRITE))) {
      wchar_t target[MAX_PATH]{};
      WIN32_FIND_DATAW fd{};
      if (SUCCEEDED(link->GetPath(target, MAX_PATH, &fd, SLGP_RAWPATH))) {
        if (PathsEqual(target, ourExe) || LooksLikeOurExe(target)) {
          // Force le chemin courant de l'exe (build peut avoir bouge)
          const std::wstring work = ourExe.substr(0, ourExe.find_last_of(L'\\'));
          link->SetPath(ourExe.c_str());
          link->SetWorkingDirectory(work.c_str());
          link->SetIconLocation(ourExe.c_str(), 0);
          SetLinkAumid(link);
          ok = SUCCEEDED(file->Save(lnkPath.c_str(), TRUE));
        }
      }
    }
    file->Release();
  }
  link->Release();
  return ok;
}

void StampTaskBarPinnedShortcuts(const std::wstring& ourExe) {
  const std::wstring folder = TaskBarPinnedFolder();
  if (folder.empty()) return;

  const std::wstring pattern = folder + L"\\*.lnk";
  WIN32_FIND_DATAW fd{};
  HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;

  do {
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
    const std::wstring lnk = folder + L"\\" + fd.cFileName;
    const std::wstring nameLow = ToLower(fd.cFileName);
    // Toujours tenter les .lnk qui mentionnent le produit ; sinon filtre par cible
    if (nameLow.find(L"cursor") != std::wstring::npos ||
        nameLow.find(L"token") != std::wstring::npos) {
      StampExistingShortcutAumid(lnk, ourExe);
    } else {
      StampExistingShortcutAumid(lnk, ourExe);
    }
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

void RegisterAppUserModelId(const std::wstring& exe) {
  // Aide Windows a regrouper toasts + barre des taches sous le meme AUMID
  HKEY key = nullptr;
  const std::wstring sub = std::wstring(L"Software\\Classes\\AppUserModelId\\") + kAppAumid;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, sub.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                      nullptr) != ERROR_SUCCESS)
    return;

  const wchar_t* display = L"Cursor Token Monitor";
  RegSetValueExW(key, L"DisplayName", 0, REG_SZ, reinterpret_cast<const BYTE*>(display),
                 (DWORD)((wcslen(display) + 1) * sizeof(wchar_t)));
  if (!exe.empty()) {
    RegSetValueExW(key, L"IconUri", 0, REG_SZ, reinterpret_cast<const BYTE*>(exe.c_str()),
                   (DWORD)((exe.size() + 1) * sizeof(wchar_t)));
  }
  RegCloseKey(key);
}

void EnsureAppShortcuts() {
  const std::wstring exe = ExePath();
  if (exe.empty()) return;

  RegisterAppUserModelId(exe);

  const std::wstring start = StartMenuShortcutPath();
  if (!start.empty()) WriteShortcutWithAumid(start, exe);

  const std::wstring portable = PortableShortcutPath();
  if (!portable.empty()) WriteShortcutWithAumid(portable, exe);

  // Critique : le .lnk deja epingle dans la barre des taches
  StampTaskBarPinnedShortcuts(exe);

  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

ISimpleAudioVolume* OpenProcessSimpleVolume() {
  IMMDeviceEnumerator* enumerator = nullptr;
  HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(&enumerator));
  if (FAILED(hr) || !enumerator) return nullptr;

  IMMDevice* device = nullptr;
  hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
  enumerator->Release();
  if (FAILED(hr) || !device) return nullptr;

  IAudioSessionManager2* manager = nullptr;
  hr = device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                        reinterpret_cast<void**>(&manager));
  device->Release();
  if (FAILED(hr) || !manager) return nullptr;

  ISimpleAudioVolume* volume = nullptr;
  hr = manager->GetSimpleAudioVolume(nullptr, FALSE, &volume);
  manager->Release();
  if (FAILED(hr)) return nullptr;
  return volume;
}

float GainForSoundLevel(int level) {
  // Gain sur la session audio du process (pas le volume systeme global).
  if (level <= 1) return 0.035f;
  if (level == 2) return 0.06f;
  return 0.10f;
}

LPCWSTR AliasForSoundLevel(int level) {
  if (level <= 1) return L"Notification.Soft";
  if (level == 2) return L"Notification.Default";
  return L"SystemExclamation";
}

struct ToastIconCache {
  HICON info = nullptr; // icone app
  HICON warn = nullptr;
  HICON crit = nullptr;
};

ToastIconCache gToastIcons;

HICON LoadStockToastIcon(SHSTOCKICONID which) {
  SHSTOCKICONINFO info{};
  info.cbSize = sizeof(info);
  const UINT flags = SHGSI_ICON | SHGSI_LARGEICON;
  if (FAILED(SHGetStockIconInfo(which, flags, &info))) return nullptr;
  return info.hIcon;
}

void EnsureToastIcons(HICON appIcon) {
  if (!gToastIcons.info && appIcon) gToastIcons.info = CopyIcon(appIcon);
  if (!gToastIcons.warn) gToastIcons.warn = LoadStockToastIcon(SIID_WARNING);
  if (!gToastIcons.crit) gToastIcons.crit = LoadStockToastIcon(SIID_ERROR);
}

HICON ToastIconForSeverity(int severity, HICON appIcon) {
  EnsureToastIcons(appIcon);
  if (severity >= 3 && gToastIcons.crit) return gToastIcons.crit;
  if (severity >= 2 && gToastIcons.warn) return gToastIcons.warn;
  if (gToastIcons.info) return gToastIcons.info;
  if (severity >= 3) return LoadStockToastIcon(SIID_ERROR);
  if (severity >= 2) return LoadStockToastIcon(SIID_WARNING);
  return LoadStockToastIcon(SIID_INFO);
}

void PlayNotificationSound(int soundVolume) {
  if (soundVolume <= 0 || soundVolume > 3) return;

  ISimpleAudioVolume* sessionVol = OpenProcessSimpleVolume();
  float previous = 1.0f;
  if (sessionVol) {
    sessionVol->GetMasterVolume(&previous);
    sessionVol->SetMasterVolume(GainForSoundLevel(soundVolume), nullptr);
  }

  const UINT sndFlags = SND_ALIAS | SND_SYNC | SND_NODEFAULT;
  if (!PlaySoundW(AliasForSoundLevel(soundVolume), nullptr, sndFlags) && soundVolume <= 1)
    PlaySoundW(L"Notification.Default", nullptr, sndFlags);

  if (sessionVol) {
    sessionVol->SetMasterVolume(previous, nullptr);
    sessionVol->Release();
  }
}

} // namespace

void BindTrayForNotifications(NOTIFYICONDATAW* tray) { gTrayRef = tray; }

void ApplyProcessAppIdentity() {
  SetCurrentProcessExplicitAppUserModelID(kAppAumid);
}

void InitWin10Notifications() { EnsureAppShortcuts(); }

void ShowWin10Notification(int severity, const wchar_t* title, const wchar_t* body, int soundVolume) {
  if (!title || !body || !gTrayRef || !gTrayRef->cbSize) return;

  NOTIFYICONDATAW nid = *gTrayRef;
  nid.cbSize = sizeof(NOTIFYICONDATAW);
  nid.uFlags = NIF_INFO;
  HICON balloon = ToastIconForSeverity(severity, gTrayRef->hIcon);
  if (balloon) {
    nid.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON | NIIF_NOSOUND;
    nid.hBalloonIcon = balloon;
  } else {
    const UINT icon = severity >= 3 ? (NIIF_ERROR | NIIF_LARGE_ICON)
                      : severity >= 2   ? (NIIF_WARNING | NIIF_LARGE_ICON)
                                        : (NIIF_INFO | NIIF_LARGE_ICON);
    nid.dwInfoFlags = icon | NIIF_NOSOUND;
  }

  wcsncpy_s(nid.szInfoTitle, title, _TRUNCATE);
  wcsncpy_s(nid.szInfo, body, _TRUNCATE);
  nid.uTimeout = 10000;
  Shell_NotifyIconW(NIM_MODIFY, &nid);

  if (soundVolume > 0) PlayNotificationSound(soundVolume);
}
