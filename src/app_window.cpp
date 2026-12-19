#include "app_window.hpp"
#include "token.hpp"
#include "billing.hpp"
#include "history.hpp"
#include "stats.hpp"
#include "settings.hpp"
#include "notify_win10.hpp"
#include "resource.h"
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <thread>
#include <string>
#include <vector>

namespace {
constexpr int kCompactW = 400;
constexpr int kCompactH = 520;
constexpr int kExpandedW = 420;
constexpr int kExpandedH = 560;
constexpr int kStatsW = 420;
constexpr int kStatsH = 560;

constexpr UINT WM_APP_BILLING_DONE = WM_APP + 1;
constexpr UINT WM_TRAYICON = WM_APP + 2;

constexpr UINT ID_TRAY_SHOW = 1001;
constexpr UINT ID_TRAY_REFRESH = 1002;
constexpr UINT ID_TRAY_ALWAYS_TOP = 1003;
constexpr UINT ID_TRAY_CLASSIC = 1004;
constexpr UINT ID_TRAY_QUIT = 1005;
constexpr UINT ID_TRAY_STATS = 1006;
constexpr UINT ID_TRAY_EXPORT = 1007;

NOTIFYICONDATAW gTray{};
AppState* gState = nullptr;
} // namespace

namespace {
UINT gTaskbarCreatedMsg = 0;

HICON LoadTrayIcon() {
  HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APPICON),
                                 IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
  if (!icon)
    icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APPICON),
                             IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                             LR_DEFAULTCOLOR);
  if (!icon) icon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
  return icon;
}

void EnsureTray(HWND hwnd) {
  if (!gTaskbarCreatedMsg) gTaskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

  // Re-add even if already set (explorer restart / first show)
  if (gTray.cbSize) {
    Shell_NotifyIconW(NIM_DELETE, &gTray);
    gTray = {};
  }

  gTray = {};
  gTray.cbSize = sizeof(gTray);
  gTray.hWnd = hwnd;
  gTray.uID = 1;
  gTray.uFlags = NIF_MESSAGE | NIF_TIP | NIF_ICON | NIF_SHOWTIP;
  gTray.uCallbackMessage = WM_TRAYICON;
  gTray.hIcon = LoadTrayIcon();
  wcsncpy_s(gTray.szTip, L"Cursor Token Monitor", _TRUNCATE);
  Shell_NotifyIconW(NIM_ADD, &gTray);

  // Better Win10/11 tray messages (right-click -> WM_CONTEXTMENU)
  gTray.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &gTray);
  BindTrayForNotifications(&gTray);
}

void RemoveTray() {
  if (!gTray.cbSize) return;
  Shell_NotifyIconW(NIM_DELETE, &gTray);
  if (gTray.hIcon) {
    DestroyIcon(gTray.hIcon);
    gTray.hIcon = nullptr;
  }
  gTray = {};
}

static double SumLastBuckets(const std::vector<double>& v, int n) {
  if (v.empty() || n <= 0) return 0;
  double s = 0;
  int from = (int)v.size() - n;
  if (from < 0) from = 0;
  for (int i = from; i < (int)v.size(); ++i) s += v[i];
  return s;
}

static void FormatTokShort(double tokens, wchar_t* buf, size_t n) {
  if (tokens >= 1000000.0) swprintf_s(buf, n, L"%.1f M", tokens / 1000000.0);
  else if (tokens >= 1000.0) swprintf_s(buf, n, L"%.0f k", tokens / 1000.0);
  else swprintf_s(buf, n, L"%.0f", tokens);
}

void EvaluateUsageAlerts(AppState* state, HWND /*hwnd*/, const BillingSnapshot& snap, bool isFree) {
  if (!state || snap.usagePercent < 0) return;

  const double pct = snap.usagePercent;

  // --- Paliers quota (une notif par palier franchi, rearmable si la conso redescend) ---
  // Free : 90 / 100
  // Plus/Pro : 70 (info) / 80 (warn) / 90 / 100
  int level = 0;
  if (pct >= 100.0) level = 100;
  else if (pct >= 90.0) level = 90;
  else if (!isFree && pct >= 80.0) level = 80;
  else if (!isFree && pct >= 70.0) level = 70;

  if (level > state->alertLevelShown) {
    state->alertLevelShown = level;
    wchar_t title[72];
    wchar_t body[220];
    int sev = 1;
    if (level >= 100) {
      sev = 3;
      wcsncpy_s(title, L"Token Monitor · quota epuise", _TRUNCATE);
      swprintf_s(body, L"%.0f%% du forfait inclus. Passage en usage additionnel / limite.", pct);
    } else if (level >= 90) {
      sev = 3;
      wcsncpy_s(title, L"Token Monitor · palier 90%", _TRUNCATE);
      if (state->stats.daysRemaining > 0)
        swprintf_s(body, L"%.0f%% utilises. Encore %d j sur le cycle.", pct, state->stats.daysRemaining);
      else
        swprintf_s(body, L"%.0f%% du quota global deja consommes.", pct);
    } else if (level >= 80) {
      sev = 2;
      wcsncpy_s(title, L"Token Monitor · palier 80%", _TRUNCATE);
      if (state->stats.projectedEndOfCycle >= 0)
        swprintf_s(body, L"%.0f%% maintenant. Projection fin de cycle : %.0f%%.", pct,
                   state->stats.projectedEndOfCycle);
      else
        swprintf_s(body, L"%.0f%% du quota. Surveille le rythme.", pct);
    } else {
      sev = 1;
      wcsncpy_s(title, L"Token Monitor · palier 70%", _TRUNCATE);
      swprintf_s(body, L"%.0f%% utilises. Rien d'urgent, juste un point de passage.", pct);
    }
    ShowWin10Notification(sev, title, body);
  }

  if (pct < 70.0) state->alertLevelShown = 0;
  else if (pct < 80.0 && state->alertLevelShown > 70) state->alertLevelShown = 70;
  else if (pct < 90.0 && state->alertLevelShown > 80) state->alertLevelShown = 80;
  else if (pct < 100.0 && state->alertLevelShown > 90) state->alertLevelShown = 90;

  // --- Paliers conso rapide (independants du %) ---
  // Tier 1 : pic modere | Tier 2 : pic fort — cooldown 12 min, escalade possible
  const auto& mins = state->minuteTokenBuckets;
  if (mins.size() < 20) return;

  const double last5 = SumLastBuckets(mins, 5);
  double prev15 = 0;
  {
    const int end = (int)mins.size() - 5;
    const int start = end > 15 ? end - 15 : 0;
    for (int i = start; i < end; ++i) prev15 += mins[i];
  }
  const double prevRate5 = prev15 / 3.0;
  int burnTier = 0;
  if (last5 >= 250000.0 || (last5 >= 100000.0 && last5 >= prevRate5 * 5.0 && prevRate5 >= 8000.0))
    burnTier = 2;
  else if (last5 >= 80000.0 || (last5 >= 40000.0 && last5 >= prevRate5 * 3.0 && prevRate5 >= 5000.0))
    burnTier = 1;

  const ULONGLONG now = GetTickCount64();
  const bool cooled = (now - state->lastBurnAlertAt) > 12ULL * 60ULL * 1000ULL;
  if (burnTier > 0 && burnTier > state->burnAlertTierShown && cooled) {
    state->lastBurnAlertAt = now;
    state->burnAlertTierShown = burnTier;
    wchar_t tok[32];
    FormatTokShort(last5, tok, 32);
    wchar_t title[72];
    wchar_t body[220];
    if (burnTier >= 2) {
      wcsncpy_s(title, L"Token Monitor · conso tres rapide", _TRUNCATE);
      swprintf_s(body, L"%s tokens en 5 min. Pic net — verifie le modele / les agents.", tok);
      ShowWin10Notification(3, title, body);
    } else {
      wcsncpy_s(title, L"Token Monitor · conso acceleree", _TRUNCATE);
      if (state->stats.daysRemaining > 0)
        swprintf_s(body, L"%s tokens en 5 min. Quota a %.0f%%, %d j restants.", tok, pct,
                   state->stats.daysRemaining);
      else
        swprintf_s(body, L"%s tokens en 5 min. Au-dessus de ton rythme habituel.", tok);
      ShowWin10Notification(2, title, body);
    }
  }
  if (burnTier == 0 && last5 < 20000.0) state->burnAlertTierShown = 0;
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
  AppendMenuW(menu, MF_STRING, ID_TRAY_STATS, L"Statistiques");
  AppendMenuW(menu, MF_STRING, ID_TRAY_EXPORT, L"Exporter historique (CSV)");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, ID_TRAY_QUIT, L"Quitter");

  SetForegroundWindow(hwnd);
  TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
  // Needed so the menu closes reliably on click outside
  PostMessageW(hwnd, WM_NULL, 0, 0);
  DestroyMenu(menu);
}
} // namespace

static void PersistWindow(HWND hwnd, const AppState* state) {
  if (!hwnd || !state) return;
  RECT wr{};
  GetWindowRect(hwnd, &wr);
  WindowGeometry geo{wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top};
  SaveWindowGeometry(geo);
}

void PositionTopRight(HWND hwnd, int width, int height) {
  if (width < 0 || height < 0) {
    RECT wr{};
    GetWindowRect(hwnd, &wr);
    width = wr.right - wr.left;
    height = wr.bottom - wr.top;
  }
  if (gState) {
    gState->windowW = width;
    gState->windowH = height;
  }

  HWND zOrder = (gState && gState->alwaysOnTop) ? HWND_TOPMOST : HWND_NOTOPMOST;
  if (gState && gState->userSized) {
    SetWindowPos(hwnd, zOrder, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    return;
  }

  HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  GetMonitorInfoW(mon, &mi);
  const int margin = 12;
  int x = mi.rcWork.right - width - margin;
  int y = mi.rcWork.top + margin;
  SetWindowPos(hwnd, zOrder, x, y, width, height, SWP_SHOWWINDOW);
}

void RefreshBillingAsync(AppState* state) {
  if (!state || !state->hwnd) return;
  if (state->loading) return;
  state->loading = true;
  InvalidateRect(state->hwnd, nullptr, FALSE);

  std::thread([state]() {
    auto token = GetLocalCursorToken();
    state->accountEmail = token.email;
    state->membershipType = token.membershipType;

    auto lower = [](std::string s) {
      for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
      return s;
    };
    const std::string plan = lower(token.membershipType);
    const bool isFree =
        plan == "free" || plan == "hobby" || (!plan.empty() && plan.find("free") != std::string::npos);
    // Free : premiere alerte a 90%  |  Pro+ : 80%
    state->alertThreshold = isFree ? 90 : 80;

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
    snap = FetchBillingSnapshot(token.token, state->alertThreshold, token.membershipType);

    // Historique journalier via API (premiere sync ou BDD incomplete)
    if (snap.error.empty()) {
      HistoryStore::Instance().Init();
      if (!state->historySynced || HistoryStore::Instance().NeedsHistorySync(token.email, 7)) {
        auto daily = FetchDailyUsageHistory(token.token, 30);
        HistoryStore::Instance().UpsertDailyBatch(daily, token.email);
        state->historySynced = true;
      }
      snap.hourlyTokenBuckets = FetchTokenTimeBuckets(token.token, 24 * 60, 60);
      // Base fine 1 min sur 3 h : le rendu adapte le pas (1/5/15/30) selon l'inactivite
      snap.minuteTokenBuckets = FetchTokenTimeBuckets(token.token, 180, 1);
      auto sumBuckets = [](const std::vector<double>& v) {
        double s = 0;
        for (double x : v) s += x;
        return s;
      };
      if (sumBuckets(snap.hourlyTokenBuckets) <= 0)
        snap.hourlyTokenBuckets =
            HistoryStore::Instance().GetTokenBucketsFromTicks(token.email, 24 * 60, 60);
      if (sumBuckets(snap.minuteTokenBuckets) <= 0)
        snap.minuteTokenBuckets =
            HistoryStore::Instance().GetTokenBucketsFromTicks(token.email, 180, 1);
    }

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

      WindowGeometry geo;
      if (LoadWindowGeometry(geo)) {
        if (geo.w < kCompactW) geo.w = kCompactW;
        if (geo.h < kCompactH) geo.h = kCompactH;
        state->windowW = geo.w;
        state->windowH = geo.h;
        state->userSized = true;
        HWND zOrder = state->alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST;
        SetWindowPos(hwnd, zOrder, geo.x, geo.y, geo.w, geo.h, SWP_SHOWWINDOW);
      } else {
        PositionTopRight(hwnd, kCompactW, kCompactH);
      }
      EnsureTray(hwnd);
      HistoryStore::Instance().Init();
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

        auto lower = [](std::string s) {
          for (char& c : s)
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
          return s;
        };
        const std::string plan = lower(state->membershipType.empty()
                                           ? (snap->planName.empty() ? "" : snap->planName)
                                           : state->membershipType);
        const bool isFree =
            plan == "free" || plan == "hobby" || (!plan.empty() && plan.find("free") != std::string::npos);
        if (isFree) state->alertThreshold = 90;
        else if (!plan.empty()) state->alertThreshold = 80;

        if (wParam == 1 && snap->error.empty()) {
          HistoryStore::Instance().RecordSnapshot(*snap, state->accountEmail);
          auto records = HistoryStore::Instance().GetCalendarDays(30, state->accountEmail);
          state->stats = ComputeStats(records, *snap);
          state->hourlyTokenBuckets = std::move(snap->hourlyTokenBuckets);
          state->minuteTokenBuckets = std::move(snap->minuteTokenBuckets);
          EvaluateUsageAlerts(state, hwnd, state->snapshot, isFree);
        }

        wchar_t tip[128];
        if (!state->accountEmail.empty() && snap->usagePercent >= 0) {
          std::wstring mail(state->accountEmail.begin(), state->accountEmail.end());
          if (mail.size() > 28) mail = mail.substr(0, 26) + L"..";
          swprintf_s(tip, L"%s — moy %.1f%%", mail.c_str(), snap->usagePercent);
        } else if (snap->usagePercent >= 0)
          swprintf_s(tip, L"Cursor Token Monitor — moy %.1f%%", snap->usagePercent);
        else if (!state->accountEmail.empty()) {
          std::wstring mail(state->accountEmail.begin(), state->accountEmail.end());
          wcsncpy_s(tip, mail.c_str(), _TRUNCATE);
        } else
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
    case WM_SIZE:
      if (state && wParam != SIZE_MINIMIZED) {
        state->windowW = LOWORD(lParam);
        state->windowH = HIWORD(lParam);
      }
      return DefWindowProcW(hwnd, msg, wParam, lParam);
    case WM_GETMINMAXINFO: {
      auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
      mmi->ptMinTrackSize.x = 340;
      mmi->ptMinTrackSize.y = 420;
      return 0;
    }
    case WM_EXITSIZEMOVE:
      if (state) {
        RECT wr{};
        GetWindowRect(hwnd, &wr);
        state->windowW = wr.right - wr.left;
        state->windowH = wr.bottom - wr.top;
        state->userSized = true;
        PersistWindow(hwnd, state);
      }
      return 0;
    case WM_MOUSEMOVE: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      state->mouseX = pt.x;
      state->mouseY = pt.y;
      if (!state->mouseTracked) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd;
        TrackMouseEvent(&tme);
        state->mouseTracked = true;
      }
      int hit = HitTestChartPoint(*state, pt.x, pt.y);
      if (hit != state->hoverHit) {
        state->hoverHit = hit;
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }
    case WM_MOUSELEAVE:
      state->mouseTracked = false;
      state->mouseX = -1;
      state->mouseY = -1;
      if (state->hoverHit >= 0) {
        state->hoverHit = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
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
        state->viewMode = tab == 0 ? ViewMode::Overview : ViewMode::Statistics;
        if (tab != 0) state->expanded = true;
        if (tab == 1) {
          auto records = HistoryStore::Instance().GetCalendarDays(30, state->accountEmail);
          state->stats = ComputeStats(records, state->snapshot);
          if (!state->userSized) PositionTopRight(hwnd, kStatsW, kStatsH);
        } else if (!state->userSized) {
          PositionTopRight(hwnd, state->expanded ? kExpandedW : kCompactW,
                           state->expanded ? kExpandedH : kCompactH);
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
      if (!state->userSized) {
        PositionTopRight(hwnd, state->expanded ? kExpandedW : kCompactW,
                         state->expanded ? kExpandedH : kCompactH);
      }
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }
    case WM_RBUTTONUP:
    case WM_NCRBUTTONUP:
    case WM_CONTEXTMENU:
      ShowTrayMenu(hwnd);
      return 0;
    case WM_NCHITTEST: {
      POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ScreenToClient(hwnd, &pt);
      RECT rc{};
      GetClientRect(hwnd, &rc);
      const int ww = rc.right - rc.left;

      if (HitTestCloseButton(ww, pt.x, pt.y) || HitTestMinimizeButton(ww, pt.x, pt.y) ||
          HitTestTab(ww, pt.x, pt.y) >= 0 || PointInChartArea(*state, pt.x, pt.y)) {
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
    case WM_TRAYICON: {
      // With NOTIFYICON_VERSION_4: LOWORD(lParam) = event, HIWORD unused for most
      // Without: lParam = WM_RBUTTONUP / WM_LBUTTONUP
      UINT trayEvent = LOWORD(lParam);
      if (trayEvent == WM_CONTEXTMENU || trayEvent == WM_RBUTTONUP || trayEvent == WM_RBUTTONDOWN) {
        ShowTrayMenu(hwnd);
      } else if (trayEvent == NIN_SELECT || trayEvent == NIN_KEYSELECT ||
                 trayEvent == WM_LBUTTONUP || trayEvent == WM_LBUTTONDBLCLK) {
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
    }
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
          PositionTopRight(hwnd);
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
        case ID_TRAY_STATS:
          state->viewMode = ViewMode::Statistics;
          state->expanded = true;
          {
            auto records = HistoryStore::Instance().GetCalendarDays(30, state->accountEmail);
            state->stats = ComputeStats(records, state->snapshot);
          }
          InvalidateRect(hwnd, nullptr, FALSE);
          if (!state->userSized) PositionTopRight(hwnd, kStatsW, kStatsH);
          if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
          else ShowWindow(hwnd, SW_SHOW);
          SetForegroundWindow(hwnd);
          break;
        case ID_TRAY_EXPORT: {
          wchar_t file[MAX_PATH] = L"cursor-token-history.csv";
          OPENFILENAMEW ofn{};
          ofn.lStructSize = sizeof(ofn);
          ofn.hwndOwner = hwnd;
          ofn.lpstrFilter = L"CSV (*.csv)\0*.csv\0Tous (*.*)\0*.*\0";
          ofn.lpstrFile = file;
          ofn.nMaxFile = MAX_PATH;
          ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
          ofn.lpstrDefExt = L"csv";
          if (GetSaveFileNameW(&ofn)) {
            bool ok = HistoryStore::Instance().ExportCsv(file, state->accountEmail, 90);
            MessageBoxW(hwnd, ok ? L"Export reussi." : L"Aucune donnee a exporter.",
                        L"Cursor Token Monitor", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONWARNING));
          }
          break;
        }
        case ID_TRAY_QUIT:
          DestroyWindow(hwnd);
          break;
      }
      return 0;
    case WM_DESTROY:
      if (state) {
        KillTimer(hwnd, state->timerId);
        if (state->userSized) PersistWindow(hwnd, state);
      }
      RemoveTray();
      PostQuitMessage(0);
      return 0;
  }

  // Explorer restarted: recreate tray icon
  if (gTaskbarCreatedMsg && msg == gTaskbarCreatedMsg) {
    EnsureTray(hwnd);
    return 0;
  }

  return DefWindowProcW(hwnd, msg, wParam, lParam);
}
