#include "app_window.hpp"
#include "token.hpp"
#include "billing.hpp"
#include "history.hpp"
#include "stats.hpp"
#include "settings.hpp"
#include "notify_win10.hpp"
#include "tokens_format.hpp"
#include "resource.h"
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <thread>
#include <string>
#include <vector>
#include <algorithm>

namespace {
constexpr int kCompactW = 400;
constexpr int kCompactH = 520;
constexpr int kExpandedW = 420;
constexpr int kExpandedH = 560;
constexpr int kStatsW = 420;
constexpr int kStatsH = 560;
constexpr int kAccountsW = 440;
constexpr int kAccountsH = 620;

#ifndef NIN_BALLOONUSERCLICK
#define NIN_BALLOONUSERCLICK (WM_USER + 5)
#endif

constexpr UINT WM_APP_BILLING_DONE = WM_APP + 1;
constexpr UINT WM_TRAYICON = WM_APP + 2;
constexpr UINT_PTR kLoadAnimTimerId = 2;
constexpr UINT kLoadAnimIntervalMs = 40;

void BeginLoadingAnimation(AppState* state) {
  if (!state || !state->hwnd) return;
  state->loadingSince = GetTickCount64();
  SetTimer(state->hwnd, kLoadAnimTimerId, kLoadAnimIntervalMs, nullptr);
}

void EndLoadingAnimation(HWND hwnd) {
  KillTimer(hwnd, kLoadAnimTimerId);
}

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

void ShowMainWindow(HWND hwnd) {
  if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
  else ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
  BringWindowToTop(hwnd);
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

static double SumBucketsBeforeLast(const std::vector<double>& v, int skipLast, int count) {
  if (v.empty() || count <= 0) return 0;
  int end = (int)v.size() - skipLast;
  if (end <= 0) return 0;
  int start = end - count;
  if (start < 0) start = 0;
  double s = 0;
  for (int i = start; i < end; ++i) s += v[i];
  return s;
}

static double BaselinePerMinute(const std::vector<double>& mins) {
  if (mins.size() < 10) return 0;
  const int end = (int)mins.size() - 5;
  const int start = end > 15 ? end - 15 : 0;
  double prev15 = 0;
  for (int i = start; i < end; ++i) prev15 += mins[i];
  return prev15 / 15.0;
}

static int MinutesAboveRhythm(const std::vector<double>& mins, double perMinBaseline, double factor) {
  if (mins.empty()) return 0;
  const double floor = perMinBaseline >= 500.0 ? perMinBaseline : 500.0;
  const double thr = floor * factor;
  int count = 0;
  for (int i = (int)mins.size() - 1; i >= 0; --i) {
    if (mins[i] >= thr) ++count;
    else break;
  }
  return count;
}

static double ReferenceFiveMin(double prevRate5, double pace5, const BurnRateProfile& prof) {
  double ref5 = prevRate5 > 0 ? prevRate5 : 0;
  if (prof.median5 > 0) ref5 = std::max(ref5, prof.median5);
  if (pace5 > 0) ref5 = std::max(ref5, pace5 * 0.55);
  if (ref5 < 500.0 && prof.median5 > 0) ref5 = prof.median5;
  if (ref5 < 500.0 && pace5 > 0) ref5 = pace5;
  return ref5;
}

static int ClassifyBurnTier(double last5, double ref5, const BurnRateProfile& prof) {
  if (last5 <= 0 || ref5 < 400.0) return 0;
  if (prof.sampleWindows > 0 && prof.sampleWindows < 8) return 0;

  const double p75 = prof.p75_5 > 0 ? prof.p75_5 : ref5 * 2.0;
  const double p90 = prof.p90_5 > 0 ? prof.p90_5 : ref5 * 3.0;
  const double p95 = prof.p95_5 > 0 ? prof.p95_5 : ref5 * 4.0;

  int tier = 0;
  if (last5 >= p95 * 1.15 || last5 >= ref5 * 5.0 || last5 >= p90 * 1.85)
    tier = 3;
  else if (last5 >= p90 * 1.25 || last5 >= ref5 * 3.5 || last5 >= p75 * 1.65)
    tier = 2;

  if (tier == 0 && prof.sampleWindows < 6) {
    if (last5 >= ref5 * 5.5) tier = 3;
    else if (last5 >= ref5 * 3.8) tier = 2;
  }
  return tier;
}

static void FormatBurnNotification(wchar_t* body, size_t bodyChars, double last5, double prevRate5,
                                   int surgeMinutes, const BurnRateProfile& prof, double pct,
                                   int daysRemaining) {
  wchar_t tok[40];
  FormatTokCompact(last5, tok, 40);
  swprintf_s(body, bodyChars, L"%s en 5 min.", tok);

  const size_t baseLen = wcslen(body);
  wchar_t bit[128];
  if (prevRate5 >= 1500.0) {
    const double mult = last5 / prevRate5;
    wchar_t before[40];
    FormatTokCompact(prevRate5, before, 40);
    if (mult >= 1.35)
      swprintf_s(bit, L" Avant : ~%s (x%.1f).", before, mult);
    else
      swprintf_s(bit, L" Avant : ~%s.", before);
    if (baseLen + wcslen(bit) < bodyChars - 1) wcscat_s(body, bodyChars, bit);
  } else if (prof.median5 > 0 && prof.sampleWindows >= 6) {
    wchar_t med[40];
    FormatTokCompact(prof.median5, med, 40);
    swprintf_s(bit, L" Ta moyenne : ~%s / 5 min.", med);
    if (baseLen + wcslen(bit) < bodyChars - 1) wcscat_s(body, bodyChars, bit);
  }

  if (surgeMinutes >= 2) {
    swprintf_s(bit, L" Ca dure depuis ~%d min.", surgeMinutes);
    if (wcslen(body) + wcslen(bit) < bodyChars - 1) wcscat_s(body, bodyChars, bit);
  }

  if (daysRemaining > 0 && pct >= 0) {
    swprintf_s(bit, L" Quota : %.0f%%, %d j.", pct, daysRemaining);
    if (wcslen(body) + wcslen(bit) < bodyChars - 1) wcscat_s(body, bodyChars, bit);
  }
}

void EvaluateUsageAlerts(AppState* state, HWND /*hwnd*/, const BillingSnapshot& snap, bool isFree) {
  if (!state || snap.usagePercent < 0) return;

  const double pct = snap.usagePercent;

  // --- Paliers quota (une notif par palier franchi, rearmable si la conso redescend) ---
  // Free : 90 / 100
  // Plus/Pro : 75 (si rythme tendu) / 90 / 100
  int level = 0;
  if (pct >= 100.0) level = 100;
  else if (pct >= 90.0) level = 90;
  else if (!isFree && pct >= 75.0) level = 75;

  const bool tight75 =
      !isFree && level == 75 &&
      (state->stats.projectedEndOfCycle >= 95.0 || state->stats.daysRemaining <= 3 ||
       state->stats.daysRemaining <= 0);

  if (level > state->alertLevelShown && (level >= 90 || tight75)) {
    state->alertLevelShown = level;
    wchar_t title[72];
    wchar_t body[220];
    int sev = 1;
    if (level >= 100) {
      sev = 3;
      wcsncpy_s(title, L"Quota atteint", _TRUNCATE);
      swprintf_s(body, L"%.0f%% du forfait. Tu passes en usage additionnel.", pct);
    } else if (level >= 90) {
      sev = 3;
      wcsncpy_s(title, L"Quota a 90%", _TRUNCATE);
      if (state->stats.daysRemaining > 0)
        swprintf_s(body, L"%.0f%% utilises, %d j avant la fin du cycle.", pct, state->stats.daysRemaining);
      else
        swprintf_s(body, L"%.0f%% du quota utilises.", pct);
    } else {
      sev = 2;
      wcsncpy_s(title, L"Quota a 75%", _TRUNCATE);
      if (state->stats.projectedEndOfCycle >= 0)
        swprintf_s(body, L"%.0f%% maintenant. Fin de cycle prevue autour de %.0f%%.", pct,
                   state->stats.projectedEndOfCycle);
      else
        swprintf_s(body, L"%.0f%% du quota. Le rythme accélere.", pct);
    }
    const int sound = level >= 90 ? 3 : 2;
    ShowWin10Notification(sev, title, body, sound);
  }

  if (pct < 73.0) state->alertLevelShown = 0;
  else if (pct < 88.0 && state->alertLevelShown > 75) state->alertLevelShown = 75;
  else if (pct < 98.0 && state->alertLevelShown > 90) state->alertLevelShown = 90;
  else if (pct < 100.0 && state->alertLevelShown > 90) state->alertLevelShown = 90;

  // --- Paliers conso rapide (seuils derives de usage_ticks + moyenne journaliere) ---
  const auto& mins = state->minuteTokenBuckets;
  if (mins.size() < 20) return;

  BurnRateProfile prof;
  if (!state->accountEmail.empty())
    prof = HistoryStore::Instance().GetBurnRateProfile(state->accountEmail);

  const double last5 = SumLastBuckets(mins, 5);
  const double perMinBaseline = BaselinePerMinute(mins);
  const double prevRate5 = perMinBaseline * 5.0;
  const double pace5 =
      state->stats.avgDailyTokens > 0 ? state->stats.avgDailyTokens / 288.0 : -1; // 24h en tranches 5 min
  const double ref5 = ReferenceFiveMin(prevRate5, pace5, prof);

  double rhythmPerMin = perMinBaseline;
  if (prof.medianPerMin > 0) rhythmPerMin = std::max(rhythmPerMin, prof.medianPerMin);
  const int surgeMin = MinutesAboveRhythm(mins, rhythmPerMin, 1.85);

  const int burnTier = ClassifyBurnTier(last5, ref5, prof);

  if (burnTier > 0 && burnTier < state->burnAlertTierShown)
    state->burnAlertTierShown = burnTier;

  const ULONGLONG now = GetTickCount64();
  const ULONGLONG coolMs =
      burnTier >= 3 ? 12ULL * 60ULL * 1000ULL : 25ULL * 60ULL * 1000ULL;
  const bool cooled = (now - state->lastBurnAlertAt) > coolMs;
  const bool sustained = burnTier >= 3 ? surgeMin >= 4 : (surgeMin >= 7 && last5 >= ref5 * 3.2);
  if (burnTier >= 2 && sustained && burnTier > state->burnAlertTierShown && cooled) {
    state->lastBurnAlertAt = now;
    state->burnAlertTierShown = burnTier;
    wchar_t title[64];
    wchar_t body[256];
    int sev = 2;
    if (burnTier >= 3) {
      sev = 3;
      wcsncpy_s(title, L"Pic de consommation", _TRUNCATE);
    } else {
      wcsncpy_s(title, L"Conso en hausse", _TRUNCATE);
    }
    const int daysRem = state->stats.daysRemaining;
    FormatBurnNotification(body, 256, last5, prevRate5, surgeMin, prof, pct, daysRem);
    const int sound = burnTier >= 3 ? 3 : 1;
    ShowWin10Notification(sev, title, body, sound);
  }
  double calm5 = ref5 * 0.82;
  if (prof.median5 > 0) calm5 = std::min(calm5, prof.median5 * 1.15);
  if (calm5 < 2000.0) calm5 = 2000.0;
  if (burnTier == 0 && last5 < calm5) state->burnAlertTierShown = 0;

  // Creneau 30 / 60 min nettement au-dessus du creneau precedent (tokens)
  if (mins.size() >= 75) {
    const double last30 = SumLastBuckets(mins, 30);
    const double prev30 = SumBucketsBeforeLast(mins, 30, 30);
    const double last60 = SumLastBuckets(mins, 60);
    const double prev60 = SumBucketsBeforeLast(mins, 60, 60);
    const double pace30 = pace5 > 0 ? pace5 * 6.0 : -1;
    const double ref30 = std::max({prev30, pace30 > 0 ? pace30 * 0.65 : 0.0, 12000.0});
    const double ref60 = std::max({prev60, pace30 > 0 ? pace30 * 1.2 : 0.0, 22000.0});

    int gapHit = 0;
    if (last30 >= ref30 * 2.8 && last30 >= 20000.0 && last30 >= prev30 * 2.2 + 8000.0) gapHit = 30;
    else if (last60 >= ref60 * 2.5 && last60 >= 40000.0 && last60 >= prev60 * 2.0 + 15000.0) gapHit = 60;

    const ULONGLONG gapCooled = (now - state->lastGapAlertAt) > 20ULL * 60ULL * 1000ULL;
    if (gapHit > 0 && gapHit > state->gapWindowNotified && gapCooled) {
      state->lastGapAlertAt = now;
      state->gapWindowNotified = gapHit;
      wchar_t title[56];
      wchar_t body[200];
      wchar_t tok[40];
      FormatTokCompact(gapHit == 30 ? last30 : last60, tok, 40);
      swprintf_s(title, L"Gros ecart sur %d min", gapHit);
      wchar_t before[40];
      FormatTokCompact(gapHit == 30 ? prev30 : prev60, before, 40);
      swprintf_s(body, L"%s contre ~%s juste avant.", tok, before);
      if (pct >= 0) {
        wchar_t extra[48];
        swprintf_s(extra, L" Quota %.0f%%.", pct);
        wcscat_s(body, extra);
      }
      ShowWin10Notification(2, title, body, 2);
    }
    if (gapHit == 0 && last30 < ref30 * 1.1) state->gapWindowNotified = 0;
  }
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
  AppendMenuW(menu, MF_STRING, ID_TRAY_STATS, L"Historique");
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

HWND FindMainWindow() { return FindWindowW(kMainWindowClassName, nullptr); }

bool ActivateMainWindowIfRunning() {
  HWND hwnd = FindMainWindow();
  if (!hwnd) return false;
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid) AllowSetForegroundWindow(pid);
  PostMessageW(hwnd, WM_CTM_ACTIVATE, 0, 0);
  if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
  else ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
  BringWindowToTop(hwnd);
  return true;
}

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
  BeginLoadingAnimation(state);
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
    // Free : premiere alerte a 90%  |  Pro+ : 75%
    state->alertThreshold = isFree ? 90 : 75;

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
        HistoryStore::Instance().ReconcileDailyTokensFromTicks(token.email);
        state->historySynced = true;
      }
      snap.hourlyTokenBuckets = FetchTokenTimeBuckets(token.token, 24 * 60, 60);
      snap.quarterHourTokenBuckets = FetchTokenTimeBuckets(token.token, 12 * 60, 15);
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
      if (sumBuckets(snap.quarterHourTokenBuckets) <= 0)
        snap.quarterHourTokenBuckets =
            HistoryStore::Instance().GetTokenBucketsFromTicks(token.email, 12 * 60, 15);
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
    case WM_CTM_ACTIVATE:
      if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
      else ShowWindow(hwnd, SW_SHOW);
      SetForegroundWindow(hwnd);
      BringWindowToTop(hwnd);
      return 0;
    case WM_TIMER:
      if (wParam == kLoadAnimTimerId) {
        if (state->loading) InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      if (wParam == state->timerId) RefreshBillingAsync(state);
      return 0;
    case WM_APP_BILLING_DONE: {
      auto* snap = reinterpret_cast<BillingSnapshot*>(lParam);
      state->loading = false;
      EndLoadingAnimation(hwnd);
      state->initialLoadDone = true;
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
        else if (!plan.empty()) state->alertThreshold = 75;

        if (wParam == 1 && snap->error.empty()) {
          HistoryStore::Instance().RecordSnapshot(*snap, state->accountEmail);
          auto records = HistoryStore::Instance().GetCalendarDays(30, state->accountEmail);
          state->stats = ComputeStats(records, *snap);
          state->hourlyTokenBuckets = std::move(snap->hourlyTokenBuckets);
          state->quarterHourTokenBuckets = std::move(snap->quarterHourTokenBuckets);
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
        if (tab == 0) state->viewMode = ViewMode::Overview;
        else if (tab == 1) state->viewMode = ViewMode::Statistics;
        else state->viewMode = ViewMode::Accounts;
        if (tab != 0) state->expanded = true;
        if (tab == 1) {
          auto records = HistoryStore::Instance().GetCalendarDays(30, state->accountEmail);
          state->stats = ComputeStats(records, state->snapshot);
          if (!state->userSized) PositionTopRight(hwnd, kStatsW, kStatsH);
        } else if (tab == 2) {
          if (!state->userSized) PositionTopRight(hwnd, kAccountsW, kAccountsH);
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
      } else if (trayEvent == NIN_BALLOONUSERCLICK) {
        ShowMainWindow(hwnd);
      } else if (trayEvent == NIN_SELECT || trayEvent == NIN_KEYSELECT ||
                 trayEvent == WM_LBUTTONUP || trayEvent == WM_LBUTTONDBLCLK) {
        if (IsIconic(hwnd)) {
          ShowWindow(hwnd, SW_RESTORE);
          SetForegroundWindow(hwnd);
        } else if (IsWindowVisible(hwnd)) {
          ShowWindow(hwnd, SW_MINIMIZE);
        } else {
          ShowMainWindow(hwnd);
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
        EndLoadingAnimation(hwnd);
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
