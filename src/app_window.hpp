#pragma once
#include "billing.hpp"
#include "stats.hpp"
#include <windows.h>
#include <string>
#include <vector>

struct ChartHoverPoint {
  float x = 0;
  float y = 0;
  double value = 0;
  bool asPercent = false;
  std::wstring xLabel;
  std::wstring stamp; // horodate complete pour la bulle
};

struct AppState {
  HWND hwnd = nullptr;
  BillingSnapshot snapshot;
  StatsSummary stats;
  bool expanded = false;
  bool loading = false;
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
  int alertThreshold = 80;
  // Paliers quota deja notifies : 0, 70, 80, 90, 100
  int alertLevelShown = 0;
  UINT_PTR timerId = 1;
  std::vector<double> hourlyTokenBuckets;   // ex. 24 x 1h
  std::vector<double> minuteTokenBuckets; // 1 min sur ~3 h (pas adapte a l'affichage)
  // Survol graphiques
  std::vector<ChartHoverPoint> chartHits;
  std::vector<RECT> chartAreas;
  int hoverHit = -1;
  int mouseX = -1;
  int mouseY = -1;
  bool mouseTracked = false;
  ULONGLONG lastBurnAlertAt = 0;
  int burnAlertTierShown = 0; // 0, 1=modere, 2=fort
};

void PositionTopRight(HWND hwnd, int width = -1, int height = -1);
void PaintWidget(HWND hwnd, HDC hdc, AppState& state);
bool HitTestCloseButton(int windowW, int x, int y);
bool HitTestMinimizeButton(int windowW, int x, int y);
int HitTestTab(int windowW, int x, int y); // -1 none, 0=Global 1=Stats
int HitTestChartPoint(const AppState& state, int x, int y);
bool PointInChartArea(const AppState& state, int x, int y);
void RefreshBillingAsync(AppState* state);
LRESULT CALLBACK AppWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
