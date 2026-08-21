#include "app_window.hpp"
#include "token.hpp"
#include "billing.hpp"
#include "resource.h"
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <thread>
#include <string>

namespace {
constexpr int kCompactW = 340;
constexpr int kCompactH = 230;
constexpr int kExpandedW = 420;
constexpr int kExpandedH = 420;

constexpr UINT WM_APP_BILLING_DONE = WM_APP + 1;
constexpr UINT WM_TRAYICON = WM_APP + 2;

constexpr UINT ID_TRAY_SHOW = 1001;
constexpr UINT ID_TRAY_REFRESH = 1002;
constexpr UINT ID_TRAY_ALWAYS_TOP = 1003;
constexpr UINT ID_TRAY_CLASSIC = 1004;
constexpr UINT ID_TRAY_QUIT = 1005;

NOTIFYICONDATAW gTray{};
AppState* gState = nullptr;

void EnsureTray(HWND hwnd) {
  if (gTray.cbSize) return;
  gTray = {};
  gTray.cbSize = sizeof(gTray);
  gTray.hWnd = hwnd;
  gTray.uID = 1;
  gTray.uFlags = NIF_MESSAGE | NIF_TIP | NIF_ICON;
  gTray.uCallbackMessage = WM_TRAYICON;
  HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APPICON));
  if (!icon) icon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
  gTray.hIcon = icon;
  wcsncpy_s(gTray.szTip, L"Cursor Token Monitor", _TRUNCATE);
  Shell_NotifyIconW(NIM_ADD, &gTray);
}

void RemoveTray() {
  if (!gTray.cbSize) return;
  Shell_NotifyIconW(NIM_DELETE, &gTray);
  gTray = {};
}

void ShowTrayMenu(HWND hwnd) {
  POINT pt;
  GetCursorPos(&pt);
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING, ID_TRAY_SHOW, L"Afficher / masquer");
  AppendMenuW(menu, MF_STRING, ID_TRAY_REFRESH, L"Rafraichir");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  
  UINT topFlags = MF_STRING;
  if (gState && gState->alwaysOnTop) topFlags |= MF_CHECKED;
  AppendMenuW(menu, topFlags, ID_TRAY_ALWAYS_TOP, L"Toujours au premier plan");
  
  UINT classicFlags = MF_STRING;
  if (gState && gState->useClassicFrame) classicFlags |= MF_CHECKED;
  AppendMenuW(menu, classicFlags, ID_TRAY_CLASSIC, L"Cadre Windows classique");
  
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, ID_TRAY_QUIT, L"Quitter");
  SetForegroundWindow(hwnd);
  TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
  DestroyMenu(menu);
}
} // namespace

void PositionTopRight(HWND hwnd, int width, int height) {
  HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  GetMonitorInfoW(mon, &mi);
  const int margin = 12;
  int x = mi.rcWork.right - width - margin;
  int y = mi.rcWork.top + margin;
  
  HWND zOrder = (gState && gState->alwaysOnTop) ? HWND_TOPMOST : HWND_NOTOPMOST;
  SetWindowPos(hwnd, zOrder, x, y, width, height, SWP_SHOWWINDOW);
}

void RefreshBillingAsync(AppState* state) {
  if (!state || !state->hwnd) return;
  state->loading = true;
  InvalidateRect(state->hwnd, nullptr, FALSE);

  std::thread([state]() {
    auto token = GetLocalCursorToken();
    BillingSnapshot snap;
    if (token.token.empty()) {
      snap.error = token.error.empty() ? "Token introuvable" : token.error;
      PostMessageW(state->hwnd, WM_APP_BILLING_DONE, 0,
                   reinterpret_cast<LPARAM>(new BillingSnapshot(std::move(snap))));
      state->tokenOk = false;
      state->tokenSource = token.source;
      return;
    }
    state->tokenOk = true;
    state->tokenSource = token.source;
    snap = FetchBillingSnapshot(token.token, state->alertThreshold);
    PostMessageW(state->hwnd, WM_APP_BILLING_DONE, 1,
                 reinterpret_cast<LPARAM>(new BillingSnapshot(std::move(snap))));
  }).detach();
}

LRESULT CALLBACK AppWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  AppState* state = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (!state && msg != WM_NCCREATE && msg != WM_CREATE) {
    return DefWindowProcW(hwnd, msg, wParam, lParam);
  }

  switch (msg) {
    case WM_CREATE: {
      auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
      state = reinterpret_cast<AppState*>(cs->lpCreateParams);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
      state->hwnd = hwnd;
      gState = state;

      BOOL dark = TRUE;
      DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
      MARGINS margins{0, 0, 0, 0};
      DwmExtendFrameIntoClientArea(hwnd, &margins);

      PositionTopRight(hwnd, kCompactW, kCompactH);
      EnsureTray(hwnd);
      SetTimer(hwnd, state->timerId, state->pollMs, nullptr);
      RefreshBillingAsync(state);
      return 0;
    }
    case WM_TIMER:
      RefreshBillingAsync(state);
      return 0;
    case WM_APP_BILLING_DONE: {
      auto* snap = reinterpret_cast<BillingSnapshot*>(lParam);
      state->loading = false;
      if (snap) {
        state->snapshot = *snap;
        state->statusError = snap->error;
        if (wParam == 0) state->tokenOk = false;
        else state->tokenOk = snap->error.empty() || snap->premiumUsage >= 0 || snap->usagePercent >= 0;

        if (snap->alertTriggered && state->alertArmed) {
          state->alertArmed = false;
          MessageBoxW(hwnd, L"Usage tokens Cursor au-dessus du seuil (80%).", L"Cursor Token Monitor",
                      MB_OK | MB_ICONWARNING | MB_TOPMOST);
        }
        if (!snap->alertTriggered) state->alertArmed = true;

        wchar_t tip[128];
        if (snap->usagePercent >= 0)
          swprintf_s(tip, L"Cursor Token Monitor — %.1f%%", snap->usagePercent);
        else
          wcsncpy_s(tip, L"Cursor Token Monitor", _TRUNCATE);
        wcsncpy_s(gTray.szTip, tip, _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &gTray);
        delete snap;
      }
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC hdc = BeginPaint(hwnd, &ps);
      PaintWidget(hwnd, hdc, *state);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_LBUTTONUP: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      RECT rc{};
      GetClientRect(hwnd, &rc);
      const int ww = rc.right - rc.left;
      if (HitTestCloseButton(ww, pt.x, pt.y)) {
        DestroyWindow(hwnd);
        return 0;
      }
      if (HitTestMinimizeButton(ww, pt.x, pt.y)) {
        ShowWindow(hwnd, SW_MINIMIZE);
        return 0;
      }
      int tab = HitTestTab(ww, pt.x, pt.y);
      if (tab >= 0) {
        state->viewMode = static_cast<ViewMode>(tab);
        if (tab != 0 && !state->expanded) {
          state->expanded = true;
          PositionTopRight(hwnd, kExpandedW, kExpandedH);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      return 0;
    }
    case WM_LBUTTONDBLCLK: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      RECT rc{};
      GetClientRect(hwnd, &rc);
      const int ww = rc.right - rc.left;
      if (HitTestCloseButton(ww, pt.x, pt.y)) {
        DestroyWindow(hwnd);
        return 0;
      }
      if (HitTestMinimizeButton(ww, pt.x, pt.y)) {
        ShowWindow(hwnd, SW_MINIMIZE);
        return 0;
      }
      state->expanded = !state->expanded;
      PositionTopRight(hwnd, state->expanded ? kExpandedW : kCompactW,
                       state->expanded ? kExpandedH : kCompactH);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }
    case WM_RBUTTONUP: {
      RefreshBillingAsync(state);
      return 0;
    }
    case WM_NCHITTEST: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ScreenToClient(hwnd, &pt);
      RECT rc{};
      GetClientRect(hwnd, &rc);
      const int ww = rc.right - rc.left;

      if (HitTestCloseButton(ww, pt.x, pt.y) || HitTestMinimizeButton(ww, pt.x, pt.y) || HitTestTab(ww, pt.x, pt.y) >= 0) {
        return HTCLIENT;
      }

      if (state->useClassicFrame) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
      }

      const int border = 8;
      bool left = pt.x < border;
      bool right = pt.x >= ww - border;
      bool top = pt.y < border;
      bool bottom = pt.y >= (rc.bottom - rc.top) - border;

      if (left && top) return HTTOPLEFT;
      if (right && top) return HTTOPRIGHT;
      if (left && bottom) return HTBOTTOMLEFT;
      if (right && bottom) return HTBOTTOMRIGHT;
      if (top) return HTTOP;
      if (bottom) return HTBOTTOM;
      if (left) return HTLEFT;
      if (right) return HTRIGHT;

      return HTCAPTION;
    }
    case WM_TRAYICON:
      if (lParam == WM_RBUTTONUP) ShowTrayMenu(hwnd);
      if (lParam == WM_LBUTTONUP) {
        if (IsIconic(hwnd)) {
          ShowWindow(hwnd, SW_RESTORE);
          SetForegroundWindow(hwnd);
        } else if (IsWindowVisible(hwnd)) {
          ShowWindow(hwnd, SW_MINIMIZE);
        } else {
          ShowWindow(hwnd, SW_SHOW);
          SetForegroundWindow(hwnd);
        }
      }
      return 0;
    case WM_COMMAND:
      switch (LOWORD(wParam)) {
        case ID_TRAY_SHOW:
          if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
          else if (IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_MINIMIZE);
          else ShowWindow(hwnd, SW_SHOW);
          SetForegroundWindow(hwnd);
          break;
        case ID_TRAY_REFRESH:
          RefreshBillingAsync(state);
          break;
        case ID_TRAY_ALWAYS_TOP:
          state->alwaysOnTop = !state->alwaysOnTop;
          PositionTopRight(hwnd, state->expanded ? kExpandedW : kCompactW,
                           state->expanded ? kExpandedH : kCompactH);
          break;
        case ID_TRAY_CLASSIC: {
          state->useClassicFrame = !state->useClassicFrame;
          LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
          if (state->useClassicFrame) {
            style = WS_OVERLAPPEDWINDOW;
          } else {
            style = WS_POPUP;
          }
          SetWindowLongPtrW(hwnd, GWL_STYLE, style);
          SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
          break;
        }
        case ID_TRAY_QUIT:
          DestroyWindow(hwnd);
          break;
      }
      return 0;
    case WM_DESTROY:
      KillTimer(hwnd, state->timerId);
      RemoveTray();
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}
