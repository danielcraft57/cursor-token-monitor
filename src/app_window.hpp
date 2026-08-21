#pragma once
#include "billing.hpp"
#include <windows.h>
#include <string>

struct AppState {
  HWND hwnd = nullptr;
  BillingSnapshot snapshot;
  bool expanded = false;
  bool loading = false;
  bool tokenOk = false;
  bool alwaysOnTop = false;
  ViewMode viewMode = ViewMode::Overview;
  bool useClassicFrame = false;
  std::string tokenSource;
  std::string statusError;
  int pollMs = 30000;
  int alertThreshold = 80;
  bool alertArmed = true;
  UINT_PTR timerId = 1;
};

void PositionTopRight(HWND hwnd, int width, int height);
void PaintWidget(HWND hwnd, HDC hdc, const AppState& state);
bool HitTestCloseButton(int windowW, int x, int y);
bool HitTestMinimizeButton(int windowW, int x, int y);
int HitTestTab(int windowW, int x, int y); // -1 none, 0 overview, 1 cursor, 2 other
void RefreshBillingAsync(AppState* state);
LRESULT CALLBACK AppWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
