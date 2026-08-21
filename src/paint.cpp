#include "app_window.hpp"
#include <gdiplus.h>
#include <string>
#include <cstdio>
#include <algorithm>

using namespace Gdiplus;

namespace {

wchar_t* FormatPct(double v, wchar_t* buf, size_t n) {
  if (v < 0) {
    wcsncpy_s(buf, n, L"-", _TRUNCATE);
    return buf;
  }
  swprintf_s(buf, n, L"%.1f%%", v);
  return buf;
}

void FormatTokens(double tokens, wchar_t* buf, size_t n) {
  if (tokens < 0) {
    wcsncpy_s(buf, n, L"-", _TRUNCATE);
    return;
  }
  if (tokens >= 1000000.0) {
    swprintf_s(buf, n, L"%.1f M", tokens / 1000000.0);
  } else if (tokens >= 1000.0) {
    swprintf_s(buf, n, L"%.1f k", tokens / 1000.0);
  } else {
    swprintf_s(buf, n, L"%.0f", tokens);
  }
}

Color UsageColor(double percent, bool alert) {
  if (alert || percent >= 80.0) return Color(255, 244, 63, 94);
  if (percent >= 60.0) return Color(255, 251, 146, 60);
  return Color(255, 52, 211, 153);
}

void DrawRoundRect(Graphics& g, const RectF& r, REAL radius, const Color& fill, const Color& stroke) {
  GraphicsPath path;
  REAL d = radius * 2;
  path.AddArc(r.X, r.Y, d, d, 180, 90);
  path.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
  path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
  path.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
  path.CloseFigure();
  SolidBrush brush(fill);
  g.FillPath(&brush, &path);
  Pen pen(stroke, 1.2f);
  g.DrawPath(&pen, &path);
}

void DrawRing(Graphics& g, REAL cx, REAL cy, REAL radius, REAL thickness, double percent, bool alert) {
  RectF box(cx - radius, cy - radius, radius * 2, radius * 2);
  Pen bg(Color(40, 255, 255, 255), thickness);
  bg.SetStartCap(LineCapRound);
  bg.SetEndCap(LineCapRound);
  g.DrawArc(&bg, box, 0, 360);

  Pen fg(UsageColor(percent, alert), thickness);
  fg.SetStartCap(LineCapRound);
  fg.SetEndCap(LineCapRound);
  REAL sweep = (REAL)((percent < 0 ? 0 : percent) / 100.0 * 360.0);
  if (sweep > 360) sweep = 360;
  g.DrawArc(&fg, box, -90, sweep);

  wchar_t pct[32];
  if (percent < 0) wcsncpy_s(pct, L"-", _TRUNCATE);
  else swprintf_s(pct, L"%.0f%%", percent);
  FontFamily ff(L"Segoe UI");
  Font font(&ff, radius * 0.42f, FontStyleBold, UnitPixel);
  SolidBrush text(Color(255, 248, 250, 252));
  StringFormat fmt;
  fmt.SetAlignment(StringAlignmentCenter);
  fmt.SetLineAlignment(StringAlignmentCenter);
  RectF textBox(cx - radius, cy - radius, radius * 2, radius * 2);
  g.DrawString(pct, -1, &font, textBox, &fmt, &text);
}

void DrawMinimizeButton(Graphics& g, int windowW) {
  const REAL size = 18;
  const REAL x = (REAL)windowW - (size * 2) - 15;
  const REAL y = 8;
  RectF box(x, y, size, size);
  SolidBrush hover(Color(40, 255, 255, 255));
  g.FillEllipse(&hover, box);
  Pen xpen(Color(220, 248, 250, 252), 1.8f);
  xpen.SetStartCap(LineCapRound);
  xpen.SetEndCap(LineCapRound);
  const REAL pad = 5;
  g.DrawLine(&xpen, x + pad, y + size / 2 + 2, x + size - pad, y + size / 2 + 2);
}

void DrawCloseButton(Graphics& g, int windowW) {
  const REAL size = 18;
  const REAL x = (REAL)windowW - size - 10;
  const REAL y = 8;
  RectF box(x, y, size, size);
  SolidBrush hover(Color(40, 255, 255, 255));
  g.FillEllipse(&hover, box);
  Pen xpen(Color(220, 248, 250, 252), 1.8f);
  xpen.SetStartCap(LineCapRound);
  xpen.SetEndCap(LineCapRound);
  const REAL pad = 5;
  g.DrawLine(&xpen, x + pad, y + pad, x + size - pad, y + size - pad);
  g.DrawLine(&xpen, x + size - pad, y + pad, x + pad, y + size - pad);
}

void DrawTab(Graphics& g, const RectF& r, const wchar_t* label, bool active) {
  SolidBrush bg(active ? Color(70, 52, 211, 153) : Color(28, 255, 255, 255));
  g.FillRectangle(&bg, r);
  FontFamily ff(L"Segoe UI");
  Font font(&ff, 9, active ? FontStyleBold : FontStyleRegular, UnitPixel);
  SolidBrush text(active ? Color(255, 236, 253, 245) : Color(200, 148, 163, 184));
  StringFormat fmt;
  fmt.SetAlignment(StringAlignmentCenter);
  fmt.SetLineAlignment(StringAlignmentCenter);
  g.DrawString(label, -1, &font, r, &fmt, &text);
}

void DrawBar(Graphics& g, REAL x, REAL y, REAL w, REAL h, double pct, const Color& color) {
  SolidBrush track(Color(35, 255, 255, 255));
  g.FillRectangle(&track, RectF(x, y, w, h));
  REAL fill = (REAL)(std::max(0.0, std::min(100.0, pct)) / 100.0 * w);
  if (fill > 0) {
    SolidBrush bar(color);
    g.FillRectangle(&bar, RectF(x, y, fill, h));
  }
}

const std::vector<ModelUsage>& ModelsForView(const AppState& state) {
  switch (state.viewMode) {
    case ViewMode::CursorModels:
      return state.snapshot.cursorModels;
    case ViewMode::OtherModels:
      return state.snapshot.otherModels;
    default:
      return state.snapshot.models;
  }
}

double RingPercentForView(const AppState& state) {
  switch (state.viewMode) {
    case ViewMode::CursorModels:
      return state.snapshot.autoPercentUsed >= 0 ? state.snapshot.autoPercentUsed : state.snapshot.usagePercent;
    case ViewMode::OtherModels:
      return state.snapshot.apiPercentUsed;
    default:
      return state.snapshot.usagePercent;
  }
}

} // namespace

RECT GetCloseButtonRect(int windowW) {
  RECT r;
  r.left = windowW - 28;
  r.top = 6;
  r.right = windowW - 6;
  r.bottom = 28;
  return r;
}

RECT GetMinimizeButtonRect(int windowW) {
  RECT r;
  r.left = windowW - 52;
  r.top = 6;
  r.right = windowW - 30;
  r.bottom = 28;
  return r;
}

bool HitTestCloseButton(int windowW, int x, int y) {
  RECT r = GetCloseButtonRect(windowW);
  return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

bool HitTestMinimizeButton(int windowW, int x, int y) {
  RECT r = GetMinimizeButtonRect(windowW);
  return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

int HitTestTab(int windowW, int x, int y) {
  // tabs under title, left of close button
  const int tabY0 = 30;
  const int tabY1 = 48;
  if (y < tabY0 || y >= tabY1) return -1;
  const int tabW = (windowW - 40) / 3;
  if (x < 10 || x >= 10 + tabW * 3) return -1;
  return (x - 10) / tabW;
}

void PaintWidget(HWND hwnd, HDC hdc, const AppState& state) {
  RECT rc{};
  GetClientRect(hwnd, &rc);
  int w = rc.right - rc.left;
  int h = rc.bottom - rc.top;

  Bitmap buffer(w, h, PixelFormat32bppPARGB);
  Graphics g(&buffer);
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
  g.Clear(Color(0, 0, 0, 0));

  DrawRoundRect(g, RectF(1, 1, (REAL)w - 2, (REAL)h - 2), 16,
                Color(235, 17, 24, 39), Color(70, 255, 255, 255));

  FontFamily ff(L"Segoe UI");
  Font title(&ff, 13, FontStyleBold, UnitPixel);
  Font small(&ff, 12, FontStyleRegular, UnitPixel);
  Font mono(&ff, 16, FontStyleBold, UnitPixel);
  Font tiny(&ff, 11, FontStyleRegular, UnitPixel);
  SolidBrush mint(Color(255, 52, 211, 153));
  SolidBrush white(Color(255, 248, 250, 252));
  SolidBrush muted(Color(255, 148, 163, 184));
  SolidBrush danger(Color(255, 251, 113, 133));
  SolidBrush sky(Color(255, 56, 189, 248));
  SolidBrush amber(Color(255, 251, 191, 36));

  g.DrawString(L"Cursor Token Monitor", -1, &title, PointF(12, 8), &mint);
  DrawMinimizeButton(g, w);
  DrawCloseButton(g, w);

  // Tabs
  const REAL tabW = (REAL)((w - 40) / 3);
  DrawTab(g, RectF(10, 30, tabW - 2, 18), L"Top", state.viewMode == ViewMode::Overview);
  DrawTab(g, RectF(10 + tabW, 30, tabW - 2, 18), L"Cursor", state.viewMode == ViewMode::CursorModels);
  DrawTab(g, RectF(10 + tabW * 2, 30, tabW - 2, 18), L"Autres", state.viewMode == ViewMode::OtherModels);

  double pct = RingPercentForView(state);
  bool alert = state.snapshot.alertTriggered;
  DrawRing(g, 52, 100, 34, 7, pct < 0 ? 0 : pct, alert);

  wchar_t line[180];
  wchar_t a[40], b[40];
  const auto& models = ModelsForView(state);

  if (state.viewMode == ViewMode::Overview) {
    FormatPct(state.snapshot.autoPercentUsed, a, 40);
    FormatPct(state.snapshot.apiPercentUsed, b, 40);
    swprintf_s(line, L"Cursor %s", a);
    g.DrawString(line, -1, &mono, PointF(100, 58), &white);
    swprintf_s(line, L"Autres %s", b);
    g.DrawString(line, -1, &small, PointF(100, 80), &sky);

    if (!state.snapshot.topModel.empty()) {
      FormatTokens(state.snapshot.topModelTokens, a, 40);
      std::wstring top(state.snapshot.topModel.begin(), state.snapshot.topModel.end());
      if (top.size() > 16) top = top.substr(0, 14) + L"..";
      swprintf_s(line, L"#1 %s  %s", top.c_str(), a);
      g.DrawString(line, -1, &tiny, PointF(100, 102), &amber);
    }
  } else if (state.viewMode == ViewMode::CursorModels) {
    FormatPct(state.snapshot.autoPercentUsed, a, 40);
    double cursorTok = 0;
    for (const auto& m : state.snapshot.cursorModels) cursorTok += m.tokens;
    FormatTokens(cursorTok, b, 40);
    swprintf_s(line, L"%s · %s", a, b);
    g.DrawString(line, -1, &mono, PointF(100, 58), &white);
    g.DrawString(L"Cursor Models", -1, &tiny, PointF(100, 82), &muted);
  } else {
    FormatPct(state.snapshot.apiPercentUsed, a, 40);
    double otherTok = 0;
    for (const auto& m : state.snapshot.otherModels) otherTok += m.tokens;
    FormatTokens(otherTok, b, 40);
    swprintf_s(line, L"%s · %s", a, b);
    g.DrawString(line, -1, &mono, PointF(100, 58), &white);
    g.DrawString(L"Other Models", -1, &tiny, PointF(100, 82), &muted);
  }

  if (!state.statusError.empty() || !state.tokenOk) {
    std::wstring err = state.statusError.empty()
                           ? L"Token Cursor introuvable"
                           : std::wstring(state.statusError.begin(), state.statusError.end());
    if (err.size() > 42) err = err.substr(0, 40) + L"..";
    g.DrawString(err.c_str(), -1, &small, PointF(12, (REAL)h - 22), &danger);
  } else if (!state.expanded) {
    g.DrawString(L"clic onglet · dbl=detail · X=quit", -1, &tiny, PointF(100, 122), &muted);
  }

  // Ranking list (always a few rows; more when expanded)
  const int maxRows = state.expanded ? 8 : 3;
  REAL y = state.expanded ? 145.0f : 148.0f;
  if (!state.expanded) y = 140.0f;

  // In compact mode show mini ranking under the main stats when possible
  if (!models.empty()) {
    REAL listTop = state.expanded ? 145.0f : (h > 200 ? 140.0f : 140.0f);
    if (state.expanded || h >= 200) {
      y = listTop;
    } else {
      // compact: still show top 2 under tip line if space
      y = 138.0f;
    }

    int shown = 0;
    for (size_t i = 0; i < models.size() && shown < maxRows; ++i) {
      if (y + 18 > h - 8) break;
      const auto& m = models[i];
      std::wstring name(m.name.begin(), m.name.end());
      if (name.size() > 18) name = name.substr(0, 16) + L"..";
      FormatTokens(m.tokens, a, 40);
      FormatPct(m.percent, b, 40);

      swprintf_s(line, L"%d. %s", shown + 1, name.c_str());
      g.DrawString(line, -1, &tiny, PointF(14, y), &white);
      swprintf_s(line, L"%s (%s)", a, b);
      g.DrawString(line, -1, &tiny, PointF((REAL)w - 110, y), &muted);

      Color barColor = (m.tier == 2 || state.viewMode == ViewMode::CursorModels)
                           ? Color(200, 52, 211, 153)
                           : Color(200, 56, 189, 248);
      DrawBar(g, 14, y + 12, (REAL)w - 28, 4, m.percent, barColor);
      y += 20;
      ++shown;
    }
  } else if (state.expanded) {
    g.DrawString(L"Pas encore de detail modeles", -1, &tiny, PointF(14, 150), &muted);
  }

  if (state.expanded && !state.snapshot.billingCycleEnd.empty()) {
    std::wstring end(state.snapshot.billingCycleEnd.begin(), state.snapshot.billingCycleEnd.end());
    std::wstring plan(state.snapshot.planName.begin(), state.snapshot.planName.end());
    if (plan.empty()) plan = L"Pro";
    swprintf_s(line, L"%s · cycle -> %s", plan.c_str(), end.c_str());
    g.DrawString(line, -1, &tiny, PointF(14, (REAL)h - 18), &muted);
  }

  Graphics screen(hdc);
  screen.DrawImage(&buffer, 0, 0, w, h);
}
