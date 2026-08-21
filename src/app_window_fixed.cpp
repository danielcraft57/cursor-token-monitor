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

// This file is a cleaned replacement for app_window.cpp with correct toggles
// for classic frame, always-on-top, tray menu, resizing hit-tests, and taskbar.

constexpr UINT WM_TRAYICON = WM_APP + 2;
constexpr UINT ID_TRAY_SHOW = 1001;
constexpr UINT ID_TRAY_REFRESH = 1002;
constexpr UINT ID_TRAY_ALWAYS_TOP = 1003;
constexpr UINT ID_TRAY_CLASSIC = 1004;
constexpr UINT ID_TRAY_QUIT = 1005;

NOTIFYICONDATAW gTrayFixed{};
AppState* gStateFixed = nullptr;

void EnsureTrayFixed(HWND hwnd) {
  if (gTrayFixed.cbSize) return;
  gTrayFixed = {};
  gTrayFixed.cbSize = sizeof(gTrayFixed);
  gTrayFixed.hWnd = hwnd;
  gTrayFixed.uID = 1;
  gTrayFixed.uFlags = NIF_MESSAGE | NIF_TIP | NIF_ICON;
  gTrayFixed.uCallbackMessage = WM_APP + 2;
  HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APPICON));
  if (!icon) icon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
  gTrayFixed.hIcon = icon;
  wcsncpy_s(gTrayFixed.szTip, L"Cursor Token Monitor", _TRUNCATE);
  Shell_NotifyIconW(NIM_ADD, &gTrayFixed);
}

void RemoveTrayFixed() {
  if (!gTrayFixed.cbSize) return;
  Shell_NotifyIconW(NIM_DELETE, &gTrayFixed);
  gTrayFixed = {};
}

int HitTestTabFixed(int windowW, int x, int y) {
  const int tabY0 = 30, tabY1 = 48;
  if (y < tabY0 || y >= tabY1) return -1;
  const int tabW = (windowW - 40) / 3;
  if (x < 10 || x >= 10 + tabW * 3) return -1;
  return (x - 10) / tabW;
}

RECT GetCloseRectFixed(int windowW) {
  RECT r; r.left = windowW - 28; r.top = 6; r.right = windowW - 6; r.bottom = 28; return r;
}
bool HitCloseFixed(int windowW,int x,int y){RECT r=GetCloseRectFixed(windowW);return x>=r.left&&x<r.right&&y>=r.top&&y<r.bottom;}

void PositionTopRightFixed(HWND hwnd,int width,int height) {
  HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO mi{}; mi.cbSize = sizeof(mi); GetMonitorInfoW(mon,&mi);
  const int margin=12; int x = mi.rcWork.right - width - margin; int y = mi.rcWork.top + margin;
  HWND z = HWND_NOTOPMOST; if (gStateFixed && gStateFixed->alwaysOnTop) z = HWND_TOPMOST;
  SetWindowPos(hwnd, z, x, y, width, height, SWP_SHOWWINDOW);
}

LRESULT CALLBACK WndProcFixed(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  AppState* state = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (!state && msg != WM_CREATE && msg != WM_NCCREATE) return DefWindowProcW(hwnd,msg,wParam,lParam);
  switch(msg) {
    case WM_CREATE: {
      auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
      state = reinterpret_cast<AppState*>(cs->lpCreateParams);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
      state->hwnd = hwnd; gStateFixed = state;
      BOOL dark = TRUE; DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
      MARGINS m{0,0,0,0}; DwmExtendFrameIntoClientArea(hwnd,&m);
      PositionTopRightFixed(hwnd, state->expanded?420:340, state->expanded?420:230);
      EnsureTrayFixed(hwnd);
      SetTimer(hwnd, state->timerId, state->pollMs, nullptr);
      RefreshBillingAsync(state);
      return 0;
    }
    case WM_TIMER: RefreshBillingAsync(state); return 0;
    case WM_APP+1: { // billing done forwarded
      auto* snap = reinterpret_cast<BillingSnapshot*>(lParam);
      state->loading=false;
      if (snap) { state->snapshot = *snap; state->statusError = snap->error; delete snap; }
      InvalidateRect(hwnd,nullptr,FALSE);
      return 0;
    }
    case WM_NCHITTEST: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; ScreenToClient(hwnd,&pt);
      RECT rc; GetClientRect(hwnd,&rc); int ww = rc.right-rc.left;
      if (HitCloseFixed(ww,pt.x,pt.y) || HitTestTabFixed(ww,pt.x,pt.y)>=0) return HTCLIENT;
      if (state->useClassicFrame) return DefWindowProcW(hwnd,msg,wParam,lParam);
      const int border=8; bool left = pt.x < border; bool right = pt.x >= ww - border;
      bool top = pt.y < border; bool bottom = pt.y >= (rc.bottom-rc.top) - border;
      if (left && top) return HTTOPLEFT; if (right && top) return HTTOPRIGHT;
      if (left && bottom) return HTBOTTOMLEFT; if (right && bottom) return HTBOTTOMRIGHT;
      if (top) return HTTOP; if (bottom) return HTBOTTOM; if (left) return HTLEFT; if (right) return HTRIGHT;
      return HTCAPTION;
    }
    case WM_LBUTTONUP: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; RECT rc; GetClientRect(hwnd,&rc); int ww=rc.right-rc.left;
      if (HitCloseFixed(ww,pt.x,pt.y)) { DestroyWindow(hwnd); return 0; }
      int tab = HitTestTabFixed(ww,pt.x,pt.y);
      if (tab>=0) { state->viewMode = static_cast<ViewMode>(tab); if (tab!=0 && !state->expanded) { state->expanded=true; PositionTopRightFixed(hwnd,420,420);} InvalidateRect(hwnd,nullptr,FALSE); return 0;}
      return 0;
    }
    case WM_LBUTTONDBLCLK: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; RECT rc; GetClientRect(hwnd,&rc);
      if (HitCloseFixed(rc.right-rc.left,pt.x,pt.y)) { DestroyWindow(hwnd); return 0; }
      state->expanded = !state->expanded; PositionTopRightFixed(hwnd, state->expanded?420:340, state->expanded?420:230); InvalidateRect(hwnd,nullptr,FALSE); return 0;
    }
    case WM_TRAYICON:
      if (lParam==WM_RBUTTONUP) {
        POINT pt; GetCursorPos(&pt);
        HMENU menu = CreatePopupMenu();
AppendMenuW(menu,MF_STRING,ID_TRAY_SHOW,L"Afficher / masquer"); AppendMenuW(menu,MF_STRING,ID_TRAY_REFRESH,L"Rafraichir");
        AppendMenuW(menu,MF_SEPARATOR,0,0); AppendMenuW(menu,MF_STRING,ID_TRAY_ALWAYS_TOP,L"Toujours au premier plan"); AppendMenuW(menu,MF_STRING,ID_TRAY_CLASSIC,L"Cadre Windows classique"); AppendMenuW(menu,MF_SEPARATOR,0,0); AppendMenuW(menu,MF_STRING,ID_TRAY_QUIT,L"Quitter");
        SetForegroundWindow(hwnd); TrackPopupMenu(menu,TPM_RIGHTBUTTON,pt.x,pt.y,0,hwnd,nullptr); DestroyMenu(menu);
      } else if (lParam==WM_LBUTTONUP) {
        if (IsIconic(hwnd)) { ShowWindow(hwnd,SW_RESTORE); SetForegroundWindow(hwnd);} else { ShowWindow(hwnd,SW_MINIMIZE); }
      }
      return 0;
    case WM_COMMAND:
      switch(LOWORD(wParam)) {
        case ID_TRAY_SHOW: if (IsIconic(hwnd)) { ShowWindow(hwnd,SW_RESTORE); SetForegroundWindow(hwnd);} else { ShowWindow(hwnd,SW_MINIMIZE);} break;
        case ID_TRAY_REFRESH: RefreshBillingAsync(state); break;
        case ID_TRAY_ALWAYS_TOP: state->alwaysOnTop = !state->alwaysOnTop; PositionTopRightFixed(hwnd, state->expanded?420:340, state->expanded?420:230); break;
        case ID_TRAY_CLASSIC: {
          state->useClassicFrame = !state->useClassicFrame;
          LONG_PTR style = GetWindowLongPtrW(hwnd,GWL_STYLE);
          LONG_PTR ex = GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
          if (state->useClassicFrame) { style |= WS_OVERLAPPEDWINDOW; ex &= ~WS_EX_TOOLWINDOW; ex |= WS_EX_APPWINDOW; }
          else { style &= ~WS_OVERLAPPEDWINDOW; style |= WS_POPUP; ex &= ~WS_EX_APPWINDOW; ex |= WS_EX_TOOLWINDOW; }
          SetWindowLongPtrW(hwnd,GWL_STYLE,style); SetWindowLongPtrW(hwnd,GWL_EXSTYLE,ex);
          SetWindowPos(hwnd,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_FRAMECHANGED|SWP_SHOWWINDOW);
          } break;
        case ID_TRAY_QUIT: DestroyWindow(hwnd); break;
      }
      return 0;
    case WM_PAINT: { PAINTSTRUCT ps; HDC hdc = BeginPaint(hwnd,&ps); PaintWidget(hwnd,hdc,*state); EndPaint(hwnd,&ps); return 0; }
    case WM_DESTROY: KillTimer(hwnd,state->timerId); RemoveTrayFixed(); PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(hwnd,msg,wParam,lParam);
}

// CreateWindow wrapper
HWND CreateAppWindow(HINSTANCE hInstance, AppState* state) {
  const wchar_t* cls = L\"CursorTokenMonitorWidgetFixed\";
  WNDCLASSEXW wc{}; wc.cbSize = sizeof(wc); wc.style = CS_DBLCLKS|CS_HREDRAW|CS_VREDRAW; wc.lpfnWndProc = WndProcFixed; wc.hInstance = hInstance; wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); wc.hbrBackground = nullptr; wc.lpszClassName = cls;
  RegisterClassExW(&wc);
  HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW|WS_EX_LAYERED, cls, L\"Cursor Token Monitor\", WS_POPUP, 0,0,340,230, nullptr, nullptr, hInstance, state);
  SetLayeredWindowAttributes(hwnd,0,245,LWA_ALPHA);
  ShowWindow(hwnd,SW_SHOW);
  UpdateWindow(hwnd);
  return hwnd;
}

