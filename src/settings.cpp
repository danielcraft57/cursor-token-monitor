#include "settings.hpp"
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <fstream>
#include <string>

namespace {

std::wstring ConfigPath() {
  wchar_t appData[MAX_PATH]{};
  if (!SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) return {};
  std::wstring dir = appData;
  dir += L"\\CursorTokenMonitor";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\window.txt";
}

} // namespace

bool LoadWindowGeometry(WindowGeometry& out) {
  std::wstring path = ConfigPath();
  if (path.empty()) return false;
  std::ifstream in(path.c_str());
  if (!in) return false;
  int x = 0, y = 0, w = 0, h = 0;
  if (!(in >> x >> y >> w >> h)) return false;
  if (w < 300 || h < 220) return false;
  out = {x, y, w, h};
  return true;
}

void SaveWindowGeometry(const WindowGeometry& geo) {
  if (geo.w < 300 || geo.h < 220) return;
  std::wstring path = ConfigPath();
  if (path.empty()) return;
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"w") != 0 || !f) return;
  std::fprintf(f, "%d %d %d %d\n", geo.x, geo.y, geo.w, geo.h);
  std::fclose(f);
}