#pragma once
#include "billing.hpp"
#include "stats.hpp"
#include <windows.h>
#include <string>
#include <vector>

inline constexpr wchar_t kMainWindowClassName[] = L"CursorTokenMonitorWidget";
inline constexpr wchar_t kSingleInstanceMutexName[] = L"Global\\CursorTokenMonitor.SingleInstance_v2";
inline constexpr UINT WM_CTM_ACTIVATE = WM_APP + 40;

struct ChartHoverPoint {
  float x = 0;
  float y = 0;
  double value = 0;
  bool asPercent = false;
  std::wstring xLabel;
  std::wstring stamp; // date lisible (jour)
  std::wstring detail; // compte + courte explication
  std::vector<std::wstring> accountLines; // multi-comptes (meme abscisse)
  std::vector<float> markerYs;            // y par compte (survol multi)
  std::vector<UINT32> markerColors;       // ARGB GDI+
  float crossY0 = 0;
  float crossY1 = 0;
  float tipMinY = 0; // ne pas recouvrir le titre au-dessus du graphique
  float hitHalfWidth = 0; // >0 = survol par bande verticale (historique)
};

struct AppState {
  HWND hwnd = nullptr;
  BillingSnapshot snapshot;
  StatsSummary stats;
  bool expanded = false;
  bool loading = false;
  bool initialLoadDone = false;
  ULONGLONG loadingSince = 0;
  bool tokenOk = false;
  bool alwaysOnTop = false;
  ViewMode viewMode = ViewMode::Overview;
  bool useClassicFrame = false;
  bool historySynced = false;
  bool userSized = false;
  int windowW = 360;
  int windowH = 250;
  std::string tokenSource;
  std::string accountEmail;
  std::string membershipType; // free, pro, ...
  std::string statusError;
  int pollMs = 30000;
  int alertThreshold = 75;
  // Paliers quota deja notifies : 0, 75, 90, 100 (75 reserve Pro+ rythme tendu)
  int alertLevelShown = 0;
  UINT_PTR timerId = 1;
  std::vector<double> hourlyTokenBuckets;   // ex. 24 x 1h
  std::vector<double> minuteTokenBuckets; // 1 min sur ~3 h (pas adapte a l'affichage)
  std::vector<double> quarterHourTokenBuckets; // 48 x 15 min sur 12 h
  // Survol graphiques
  std::vector<ChartHoverPoint> chartHits;
  std::vector<RECT> chartAreas;
  int hoverHit = -1;
  int mouseX = -1;
  int mouseY = -1;
  bool mouseTracked = false;
  ULONGLONG lastBurnAlertAt = 0;
  int burnAlertTierShown = 0; // 0, 1=hausse, 2=acceleree, 3=pic
  ULONGLONG lastGapAlertAt = 0;
  int gapWindowNotified = 0; // 0, 30, 60
};

HWND FindMainWindow();
bool ActivateMainWindowIfRunning();
void PositionTopRight(HWND hwnd, int width = -1, int height = -1);
void PaintWidget(HWND hwnd, HDC hdc, AppState& state);
bool HitTestCloseButton(int windowW, int x, int y);
bool HitTestMinimizeButton(int windowW, int x, int y);
int HitTestTab(int windowW, int x, int y); // -1 none, 0=Actuel 1=Historique 2=Comptes
int HitTestChartPoint(const AppState& state, int x, int y);
bool PointInChartArea(const AppState& state, int x, int y);
void RefreshBillingAsync(AppState* state);
LRESULT CALLBACK AppWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
