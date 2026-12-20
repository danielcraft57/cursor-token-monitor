#include "app_window.hpp"
#include "notify_win10.hpp"
#include "resource.h"
#include <windows.h>
#include <gdiplus.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
  ApplyProcessAppIdentity();

  HANDLE instanceMutex =
      CreateMutexW(nullptr, TRUE, kSingleInstanceMutexName);
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    if (instanceMutex) CloseHandle(instanceMutex);
    for (int i = 0; i < 40; ++i) {
      if (ActivateMainWindowIfRunning()) return 0;
      Sleep(50);
    }
    return 0;
  }

  InitWin10Notifications();

  Gdiplus::GdiplusStartupInput gdiplusStartupInput;
  ULONG_PTR gdiplusToken = 0;
  Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

  AppState state;
  HICON appIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APPICON));
  if (!appIcon) appIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));

  const wchar_t* cls = kMainWindowClassName;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = AppWndProc;
  wc.hInstance = hInstance;
  wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
  wc.hbrBackground = nullptr;
  wc.lpszClassName = cls;
  wc.hIcon = appIcon;
  wc.hIconSm = appIcon;
  RegisterClassExW(&wc);

  // Use WS_EX_APPWINDOW so the window shows in the taskbar; do not force TOPMOST here.
  HWND hwnd = CreateWindowExW(
      WS_EX_APPWINDOW | WS_EX_LAYERED,
      cls,
      L"Cursor Token Monitor",
      WS_POPUP,
      0, 0, 340, 230,
      nullptr, nullptr, hInstance, &state);

  // Soft opacity / per-pixel friendly layered window
  SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);

  ShowWindow(hwnd, nCmdShow);
  UpdateWindow(hwnd);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  Gdiplus::GdiplusShutdown(gdiplusToken);
  return (int)msg.wParam;
}
