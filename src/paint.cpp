#include "app_window.hpp"
#include "history.hpp"
#include "stats.hpp"
#include "tokens_format.hpp"
#include <gdiplus.h>
#include <string>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <ctime>

using namespace Gdiplus;

namespace {

// Ligne « Additionnel » sous l'anneau : code conserve, UI masquee pour l'instant.
constexpr bool kShowAdditionalQuotaRow = false;

wchar_t* FormatPct(double v, wchar_t* buf, size_t n) {
  if (v < 0) {
    wcsncpy_s(buf, n, L"-", _TRUNCATE);
    return buf;
  }
  swprintf_s(buf, n, L"%.1f%%", v);
  return buf;
}

void FormatQuotaRingPct(double v, wchar_t* buf, size_t n) {
  if (v < 0) {
    wcsncpy_s(buf, n, L"-", _TRUNCATE);
    return;
  }
  if (v > 100.0) {
    swprintf_s(buf, n, L"%.1f%%", v);
    return;
  }
  const double t1 = std::round(v * 10.0) / 10.0;
  const double t2 = std::round(v * 100.0) / 100.0;
  if (std::fabs(v - t1) > 0.0005)
    swprintf_s(buf, n, L"%.2f%%", t2);
  else
    swprintf_s(buf, n, L"%.1f%%", t1);
}

Color UsageColorLevel(int level) {
  static const Color kLevels[] = {
      Color(255, 16, 185, 129),  Color(255, 34, 197, 94),   Color(255, 52, 211, 153),
      Color(255, 132, 204, 22),  Color(255, 163, 230, 53), Color(255, 250, 204, 21),
      Color(255, 251, 191, 36),  Color(255, 251, 146, 60), Color(255, 251, 113, 133),
      Color(255, 244, 63, 94),
  };
  if (level < 0) return kLevels[0];
  if (level > 9) return kLevels[9];
  return kLevels[level];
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

void DrawRing(Graphics& g, REAL cx, REAL cy, REAL radius, REAL thickness, double percent, bool /*alert*/,
              int /*warnFrom*/ = 80, double totalTokens = -1, double centerPercent = -1) {
  RectF box(cx - radius, cy - radius, radius * 2, radius * 2);
  Pen bg(Color(40, 255, 255, 255), thickness);
  bg.SetStartCap(LineCapRound);
  bg.SetEndCap(LineCapRound);
  g.DrawArc(&bg, box, 0, 360);

  double base = percent < 0 ? 0 : (percent > 100.0 ? 100.0 : percent);
  for (int seg = 0; seg < 10; ++seg) {
    double segStart = seg * 10.0;
    double segEnd = (seg + 1) * 10.0;
    if (base <= segStart) break;
    double fillInSeg = std::min(base, segEnd) - segStart;
    REAL sweep = (REAL)(fillInSeg / 100.0 * 360.0);
    REAL startAngle = -90.0f + (REAL)(segStart / 100.0 * 360.0);
    Color c = base >= 100.0 ? UsageColorLevel(9) : UsageColorLevel(seg);
    Pen fg(c, thickness);
    fg.SetStartCap(LineCapRound);
    fg.SetEndCap(LineCapRound);
    g.DrawArc(&fg, box, startAngle, sweep);
  }

  if (percent > 100.0) {
    double over = std::min(percent - 100.0, 25.0);
    REAL sweep = (REAL)(over / 25.0 * 72.0);
    Pen extra(Color(255, 251, 113, 133), thickness - 1);
    extra.SetStartCap(LineCapRound);
    extra.SetEndCap(LineCapRound);
    g.DrawArc(&extra, box, -90.0f, sweep);
  }

  wchar_t pct[32];
  const double shown = centerPercent >= 0 ? centerPercent : percent;
  FormatQuotaRingPct(shown, pct, 32);

  FontFamily ff(L"Segoe UI");
  const REAL pctSize = std::max(14.0f, radius * (totalTokens > 0 ? 0.34f : 0.42f));
  const REAL tokSize = std::max(10.5f, radius * 0.19f);
  Font pctFont(&ff, pctSize, FontStyleBold, UnitPixel);
  Font tokFont(&ff, tokSize, FontStyleRegular, UnitPixel);
  SolidBrush white(Color(255, 248, 250, 252));
  SolidBrush mutedTok(Color(255, 176, 190, 203));

  StringFormat fmt;
  fmt.SetAlignment(StringAlignmentCenter);
  if (totalTokens > 0) {
    fmt.SetLineAlignment(StringAlignmentCenter);
    const REAL lineH = std::max(12.0f, radius * 0.24f);
    g.DrawString(pct, -1, &pctFont, RectF(cx - radius, cy - lineH - 4, radius * 2, lineH * 2), &fmt,
                 &white);
    wchar_t tokLine[40];
    FormatTokCompact(totalTokens, tokLine, 40);
    g.DrawString(tokLine, -1, &tokFont, RectF(cx - radius, cy + 4, radius * 2, lineH * 2), &fmt,
                 &mutedTok);
  } else {
    fmt.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(pct, -1, &pctFont, RectF(cx - radius, cy - radius, radius * 2, radius * 2), &fmt, &white);
  }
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
  Color fill = active ? Color(48, 16, 185, 129) : Color(18, 255, 255, 255);
  Color stroke = active ? Color(90, 52, 211, 153) : Color(35, 255, 255, 255);
  DrawRoundRect(g, r, 10, fill, stroke);
  FontFamily ff(L"Segoe UI");
  Font font(&ff, 12, active ? FontStyleBold : FontStyleRegular, UnitPixel);
  SolidBrush text(active ? Color(255, 236, 253, 245) : Color(190, 148, 163, 184));
  StringFormat fmt;
  fmt.SetAlignment(StringAlignmentCenter);
  fmt.SetLineAlignment(StringAlignmentCenter);
  g.DrawString(label, -1, &font, r, &fmt, &text);
}

void DrawPill(Graphics& g, const RectF& r, const wchar_t* text, Font& font, const Color& fill,
              const Color& stroke, const Color& textColor) {
  DrawRoundRect(g, r, r.Height / 2, fill, stroke);
  SolidBrush brush(textColor);
  StringFormat fmt;
  fmt.SetAlignment(StringAlignmentCenter);
  fmt.SetLineAlignment(StringAlignmentCenter);
  g.DrawString(text, -1, &font, r, &fmt, &brush);
}

void FillPanelGradient(Graphics& g, int w, int h) {
  LinearGradientBrush grad(Point(0, 0), Point(0, h), Color(255, 14, 20, 33), Color(255, 8, 12, 22));
  g.FillRectangle(&grad, RectF(0, 0, (REAL)w, (REAL)h));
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

static REAL DrawMetricRow(Graphics& g, REAL x, REAL y, REAL width, const wchar_t* label, const wchar_t* value,
                          Font& font, SolidBrush& labelBrush, SolidBrush& valueBrush) {
  const REAL rowH = 17;
  StringFormat farFmt;
  farFmt.SetAlignment(StringAlignmentFar);
  farFmt.SetLineAlignment(StringAlignmentNear);
  g.DrawString(label, -1, &font, PointF(x, y), &labelBrush);
  g.DrawString(value, -1, &font, RectF(x, y, width, rowH + 2), &farFmt, &valueBrush);
  return y + rowH + 5;
}

static std::wstring IsoToDisplayStamp(const std::string& iso) {
  if (iso.size() < 10) return {};
  int y = 0, m = 0, d = 0;
  if (sscanf_s(iso.c_str(), "%d-%d-%d", &y, &m, &d) != 3) return {};
  wchar_t buf[24];
  swprintf_s(buf, L"%02d/%02d/%04d", d, m, y);
  return buf;
}

static void FormatHoverValueLine(const ChartHoverPoint& hp, wchar_t* buf, size_t n) {
  if (hp.asPercent) {
    swprintf_s(buf, n, L"%.0f %% du quota", hp.value);
    return;
  }
  FormatTokCompact(hp.value, buf, n);
}

static void FormatHoverMetric(bool asPercent, double v, wchar_t* buf, size_t n) {
  if (asPercent)
    swprintf_s(buf, n, L"%.0f %%", v);
  else
    FormatTokCompact(v, buf, n);
}

static Color ColorFromArgb(UINT32 argb) {
  return Color((BYTE)((argb >> 24) & 0xff), (BYTE)((argb >> 16) & 0xff), (BYTE)((argb >> 8) & 0xff),
               (BYTE)(argb & 0xff));
}

static UINT32 ToArgb(const Color& c) {
  return ((UINT32)c.GetA() << 24) | ((UINT32)c.GetR() << 16) | ((UINT32)c.GetG() << 8) | (UINT32)c.GetB();
}

static void DrawStepSeries(Graphics& g, const std::vector<PointF>& pts, const std::vector<bool>& ok, const Pen& pen) {
  const int n = (int)pts.size();
  for (int i = 0; i + 1 < n; ++i) {
    if (!ok[(size_t)i] || !ok[(size_t)i + 1]) continue;
    const PointF& a = pts[(size_t)i];
    const PointF& b = pts[(size_t)i + 1];
    const PointF mid(b.X, a.Y);
    g.DrawLine(&pen, a, mid);
    g.DrawLine(&pen, mid, b);
  }
}

static void FormatAxisValue(double v, bool asPercent, wchar_t* buf, size_t n) {
  if (asPercent) {
    if (v >= 10.0 || v == 0.0) swprintf_s(buf, n, L"%.0f%%", v);
    else swprintf_s(buf, n, L"%.1f%%", v);
    return;
  }
  FormatTokAxisTick(v, buf, n);
}

// Serie temps reel : pas d'abscisse selon l'inactivite recente (revient a 1 min des qu'il y a de l'activite)
struct AdaptiveBucketSeries {
  std::vector<double> values;
  int bucketMinutes = 1;
  int windowMinutes = 30;
};

static int CountIdleMinuteTail(const std::vector<double>& perMinute) {
  int idleTail = 0;
  for (int i = (int)perMinute.size() - 1; i >= 0; --i) {
    if (perMinute[i] > 0) break;
    ++idleTail;
  }
  return idleTail;
}

static void AggregateMinuteWindow(const std::vector<double>& perMinute, int keepMinutes, int stepMinutes,
                                  AdaptiveBucketSeries& out) {
  out.bucketMinutes = stepMinutes;
  out.windowMinutes = keepMinutes;
  if (keepMinutes < stepMinutes) keepMinutes = stepMinutes;
  keepMinutes = (keepMinutes / stepMinutes) * stepMinutes;
  const int nOut = keepMinutes / stepMinutes;
  out.values.assign(nOut, 0);
  if (perMinute.empty()) return;

  int keep = std::min(keepMinutes, (int)perMinute.size());
  keep = (keep / stepMinutes) * stepMinutes;
  if (keep < stepMinutes) keep = stepMinutes;
  const int start = (int)perMinute.size() - keep;
  out.windowMinutes = keep;
  for (int i = 0; i < keep; ++i)
    out.values[i / stepMinutes] += perMinute[start + i];
}

static AdaptiveBucketSeries BuildAdaptiveRealtime(const std::vector<double>& perMinute) {
  AdaptiveBucketSeries out;
  if (perMinute.empty()) {
    out.values.assign(30, 0);
    return out;
  }

  const int idleTail = CountIdleMinuteTail(perMinute);
  int step = 1;
  int keep = 30;
  if (idleTail <= 3) {
    step = 1;
    keep = 30;
  } else if (idleTail <= 12) {
    step = 5;
    keep = 60;
  } else if (idleTail <= 40) {
    step = 15;
    keep = 120;
  } else {
    step = 30;
    keep = 180;
  }

  AggregateMinuteWindow(perMinute, keep, step, out);
  return out;
}

// Meme logique d'inactivite que le graphique temps reel, fenetre plus longue (12 h max).
static AdaptiveBucketSeries BuildAdaptiveLongChart(const std::vector<double>& perMinute,
                                                   const std::vector<double>& quarterHourBuckets) {
  AdaptiveBucketSeries out;
  const int idleTail = perMinute.empty() ? 999 : CountIdleMinuteTail(perMinute);

  int step = 15;
  int keep = 12 * 60;
  if (idleTail <= 3) {
    step = 15;
    keep = 12 * 60;
  } else if (idleTail <= 12) {
    step = 15;
    keep = 8 * 60;
  } else if (idleTail <= 40) {
    step = 30;
    keep = 6 * 60;
  } else {
    step = 30;
    keep = 3 * 60;
  }

  const int merge = step / 15;
  int needBuckets = keep / 15;
  std::vector<double> src = quarterHourBuckets;
  if (src.empty() && !perMinute.empty()) {
    src.assign((perMinute.size() + 14) / 15, 0.0);
    for (size_t i = 0; i < perMinute.size(); ++i) src[i / 15] += perMinute[i];
  }
  if (src.empty()) {
    out.bucketMinutes = step;
    out.windowMinutes = keep;
    out.values.assign(std::max(1, keep / step), 0.0);
    return out;
  }

  if (needBuckets > (int)src.size()) needBuckets = (int)src.size();
  if (needBuckets < merge) needBuckets = merge;
  needBuckets = (needBuckets / merge) * merge;
  const int start = (int)src.size() - needBuckets;
  const int nOut = needBuckets / merge;
  out.values.assign(nOut, 0.0);
  out.bucketMinutes = step;
  out.windowMinutes = nOut * step;
  for (int i = 0; i < needBuckets; ++i) out.values[i / merge] += src[start + i];
  return out;
}

static void DrawLineSeriesChart(Graphics& g, REAL x, REAL y, REAL w, REAL h, const std::vector<double>& values,
                                Font& tiny, SolidBrush& muted, const std::vector<std::wstring>* pointLabels,
                                bool asPercent, AppState* state,
                                const std::vector<std::wstring>* stamps = nullptr, bool allowGaps = false,
                                bool hoverByColumn = false, REAL xLabelHalfW = 14.0f) {
  auto drawable = [&](double v) { return allowGaps ? v >= 0 : true; };
  const REAL yAxisW = 46;
  const REAL padR = 10;
  const REAL padTop = 10;
  const REAL labelBand = 16;
  SolidBrush panel(Color(255, 12, 16, 24));
  g.FillRectangle(&panel, RectF(x, y, w, h));
  Pen panelStroke(Color(50, 148, 163, 184), 1.0f);
  g.DrawRectangle(&panelStroke, RectF(x + 0.5f, y + 0.5f, w - 1, h - 1));

  if (state) {
    RECT area{(LONG)x, (LONG)y, (LONG)(x + w), (LONG)(y + h)};
    state->chartAreas.push_back(area);
  }

  if (values.empty()) {
    StringFormat center;
    center.SetAlignment(StringAlignmentCenter);
    center.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(L"Aucune donnee", -1, &tiny, RectF(x, y, w, h), &center, &muted);
    return;
  }

  double maxVal = 0;
  for (double v : values) {
    if (!drawable(v)) continue;
    maxVal = std::max(maxVal, v);
  }
  if (maxVal < 0.01) maxVal = asPercent ? 1.0 : 1.0;
  double axisMax = asPercent ? 100.0 : NiceTokAxisMax(maxVal);

  const REAL plotX = x + yAxisW;
  const REAL plotW = std::max(20.0f, w - yAxisW - padR);
  const REAL plotY = y + padTop;
  const REAL plotH = std::max(14.0f, h - padTop - labelBand - 2);
  const int n = (int)values.size();

  Pen grid(Color(36, 100, 116, 139), 1.0f);
  StringFormat yFmt;
  yFmt.SetAlignment(StringAlignmentFar);
  yFmt.SetLineAlignment(StringAlignmentCenter);
  for (int tick = 0; tick <= 2; ++tick) {
    double frac = tick / 2.0;
    REAL gy = plotY + plotH - (REAL)frac * plotH;
    g.DrawLine(&grid, plotX, gy, plotX + plotW, gy);
    wchar_t ylbl[24];
    FormatAxisValue(axisMax * frac, asPercent, ylbl, 24);
    g.DrawString(ylbl, -1, &tiny, RectF(x + 2, gy - 8, yAxisW - 6, 16), &yFmt, &muted);
  }

  std::vector<PointF> pts((size_t)n);
  std::vector<bool> ok((size_t)n);
  for (int i = 0; i < n; ++i) {
    ok[i] = drawable(values[i]);
    REAL t = n == 1 ? 0.5f : (REAL)i / (REAL)(n - 1);
    REAL fx = plotX + t * plotW;
    const double v = ok[i] ? values[i] : 0;
    REAL ratio = (REAL)(v / axisMax);
    pts[i] = PointF(fx, plotY + plotH - ratio * plotH);
  }

  const Color lineColor = Color(255, 52, 211, 153);
  auto strokeConnected = [&](int a, int b) { return a >= 0 && b < n && ok[a] && ok[b]; };
  for (int i = 0; i < n;) {
    while (i < n && !ok[i]) ++i;
    if (i >= n) break;
    int j = i;
    while (j + 1 < n && strokeConnected(j, j + 1)) ++j;
    if (j > i) {
      GraphicsPath area;
      area.StartFigure();
      area.AddLine(pts[i].X, plotY + plotH, pts[i].X, pts[i].Y);
      for (int k = i + 1; k <= j; ++k) area.AddLine(pts[k - 1].X, pts[k - 1].Y, pts[k].X, pts[k].Y);
      area.AddLine(pts[j].X, pts[j].Y, pts[j].X, plotY + plotH);
      area.CloseFigure();
      SolidBrush fill(Color(48, 16, 185, 129));
      g.FillPath(&fill, &area);
    }
    i = j + 1;
  }

  Pen pen(lineColor, 2.0f);
  pen.SetStartCap(LineCapRound);
  pen.SetEndCap(LineCapRound);
  pen.SetLineJoin(LineJoinRound);
  if (asPercent && allowGaps)
    DrawStepSeries(g, pts, ok, pen);
  else {
    for (int i = 1; i < n; ++i) {
      if (!ok[i - 1] || !ok[i]) continue;
      g.DrawLine(&pen, pts[i - 1], pts[i]);
    }
  }

  SolidBrush dot(lineColor);
  SolidBrush tip(Color(255, 248, 250, 252));
  for (int i = 0; i < n; ++i) {
    if (!ok[i]) continue;
    const bool edge = i == 0 || i == n - 1 || (i > 0 && !ok[i - 1]) || (i + 1 < n && !ok[i + 1]);
    if (edge || n <= 16) {
      g.FillEllipse(&dot, RectF(pts[i].X - 2.5f, pts[i].Y - 2.5f, 5, 5));
      if (edge) g.FillEllipse(&tip, RectF(pts[i].X - 1.2f, pts[i].Y - 1.2f, 2.4f, 2.4f));
    }
  }

  if (state) {
    REAL colHalf = 12.0f;
    if (n > 1) {
      colHalf = plotW / (REAL)(n - 1) * 0.5f;
      if (colHalf < 8.0f) colHalf = 8.0f;
      if (colHalf > 26.0f) colHalf = 26.0f;
    } else {
      colHalf = plotW * 0.35f;
    }
    for (int i = 0; i < n; ++i) {
      if (!ok[i]) continue;
      ChartHoverPoint hp;
      hp.x = pts[i].X;
      hp.y = pts[i].Y;
      hp.value = values[i];
      hp.asPercent = asPercent;
      if (pointLabels && i < (int)pointLabels->size()) hp.xLabel = (*pointLabels)[i];
      if (stamps && i < (int)stamps->size() && !(*stamps)[i].empty())
        hp.stamp = (*stamps)[i];
      else if (!hp.xLabel.empty())
        hp.stamp = hp.xLabel;
      hp.detail = asPercent ? L"Quota du cycle" : L"tok sur ce creneau";
      if (hoverByColumn) {
        hp.hitHalfWidth = colHalf;
        hp.crossY0 = plotY;
        hp.crossY1 = plotY + plotH;
        hp.tipMinY = y + 2;
        hp.markerYs.push_back(pts[i].Y);
        hp.markerColors.push_back(ToArgb(lineColor));
      }
      state->chartHits.push_back(std::move(hp));
    }
  }

  StringFormat fmt;
  fmt.SetAlignment(StringAlignmentCenter);
  fmt.SetLineAlignment(StringAlignmentNear);
  const int maxLabels = std::max(4, (int)(plotW / 42.0f));
  const int step = std::max(1, (n + maxLabels - 1) / maxLabels);
  auto drawX = [&](int i) {
    wchar_t lbl[12];
    if (pointLabels && i < (int)pointLabels->size() && !(*pointLabels)[i].empty())
      wcsncpy_s(lbl, (*pointLabels)[i].c_str(), _TRUNCATE);
    else
      swprintf_s(lbl, L"%d", i + 1);
    const REAL half = std::max(12.0f, xLabelHalfW);
    g.DrawString(lbl, -1, &tiny, RectF(pts[i].X - half, y + h - labelBand, half * 2, labelBand), &fmt,
                 &muted);
  };
  for (int i = 0; i < n; i += step) drawX(i);
  if (n > 1 && (n - 1) % step != 0) drawX(n - 1);
}

static void DrawMultiLineSeriesChart(Graphics& g, REAL x, REAL y, REAL w, REAL h,
                                     const std::vector<std::wstring>& dayLabels,
                                     const std::vector<std::vector<double>>& series,
                                     const std::vector<std::wstring>& legend, const Color* colors,
                                     int colorCount, Font& tiny, SolidBrush& muted, AppState* state,
                                     bool asPercent, const std::vector<std::string>* isoDates,
                                     bool breakOnCycleReset) {
  const REAL yAxisW = 46;
  const REAL padR = 10;
  const REAL labelBand = 16;
  const int seriesCount = (int)series.size();
  const int n = seriesCount > 0 ? (int)series[0].size() : 0;
  const int legendRows = (seriesCount + 1) / 2;
  const REAL legBand = seriesCount > 0 ? (REAL)(legendRows * 14 + 4) : 0;
  const REAL padTop = 10;
  SolidBrush panel(Color(255, 12, 16, 24));
  g.FillRectangle(&panel, RectF(x, y, w, h));
  Pen panelStroke(Color(50, 148, 163, 184), 1.0f);
  g.DrawRectangle(&panelStroke, RectF(x + 0.5f, y + 0.5f, w - 1, h - 1));

  if (state) {
    RECT area{(LONG)x, (LONG)y, (LONG)(x + w), (LONG)(y + h)};
    state->chartAreas.push_back(area);
  }

  if (seriesCount == 0 || n == 0) {
    StringFormat center;
    center.SetAlignment(StringAlignmentCenter);
    center.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(L"Pas encore assez d'historique", -1, &tiny, RectF(x, y, w, h), &center, &muted);
    return;
  }

  double maxVal = 0;
  for (const auto& s : series)
    for (double v : s)
      if (v >= 0) maxVal = std::max(maxVal, v);
  if (maxVal < 0.01) {
    StringFormat center;
    center.SetAlignment(StringAlignmentCenter);
    center.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(L"Pas de courbe sur cette periode", -1, &tiny, RectF(x, y, w, h), &center, &muted);
    return;
  }
  double axisMax = asPercent ? 100.0 : NiceTokAxisMax(maxVal);

  const REAL plotX = x + yAxisW;
  const REAL plotW = std::max(20.0f, w - yAxisW - padR);
  const REAL plotY = y + padTop;
  const REAL plotH = std::max(14.0f, h - padTop - labelBand - legBand - 4);

  Pen grid(Color(36, 100, 116, 139), 1.0f);
  StringFormat yFmt;
  yFmt.SetAlignment(StringAlignmentFar);
  yFmt.SetLineAlignment(StringAlignmentCenter);
  for (int tick = 0; tick <= 2; ++tick) {
    double frac = tick / 2.0;
    REAL gy = plotY + plotH - (REAL)frac * plotH;
    g.DrawLine(&grid, plotX, gy, plotX + plotW, gy);
    wchar_t ylbl[24];
    FormatAxisValue(axisMax * frac, asPercent, ylbl, 24);
    g.DrawString(ylbl, -1, &tiny, RectF(x + 2, gy - 8, yAxisW - 6, 16), &yFmt, &muted);
  }

  (void)breakOnCycleReset;

  std::vector<std::vector<PointF>> allPts((size_t)seriesCount);
  std::vector<std::vector<bool>> allOk((size_t)seriesCount);

  for (int s = 0; s < seriesCount; ++s) {
    const auto& values = series[s];
    if ((int)values.size() != n) continue;
    Color c = colors[s % colorCount];
    Pen pen(c, 2.0f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);

    allPts[(size_t)s].assign((size_t)n, PointF());
    allOk[(size_t)s].assign((size_t)n, false);
    auto& pts = allPts[(size_t)s];
    auto& ok = allOk[(size_t)s];
    for (int i = 0; i < n; ++i) {
      ok[i] = values[i] >= 0;
      REAL t = n == 1 ? 0.5f : (REAL)i / (REAL)(n - 1);
      REAL fx = plotX + t * plotW;
      REAL ratio = ok[i] ? (REAL)(values[i] / axisMax) : 0;
      pts[i] = PointF(fx, plotY + plotH - ratio * plotH);
    }
    if (asPercent)
      DrawStepSeries(g, pts, ok, pen);
    else {
      for (int i = 1; i < n; ++i) {
        if (!ok[i - 1] || !ok[i]) continue;
        g.DrawLine(&pen, pts[i - 1], pts[i]);
      }
    }
    SolidBrush dotBrush(c);
    for (int i = 0; i < n; ++i) {
      if (!ok[i]) continue;
      const bool edge = i == 0 || i == n - 1 || (i > 0 && !ok[i - 1]) || (i + 1 < n && !ok[i + 1]);
      if (!edge && n > 18 && i % 3 != 0) continue;
      g.FillEllipse(&dotBrush, RectF(pts[i].X - 2.2f, pts[i].Y - 2.2f, 4.4f, 4.4f));
    }
  }

  if (state && seriesCount > 0) {
    for (int i = 0; i < n; ++i) {
      ChartHoverPoint hp;
      hp.asPercent = asPercent;
      hp.crossY0 = plotY;
      hp.crossY1 = plotY + plotH;
      hp.tipMinY = y + 2;
      REAL colHalf = 12.0f;
      if (n > 1) {
        colHalf = plotW / (REAL)(n - 1) * 0.5f;
        if (colHalf < 8.0f) colHalf = 8.0f;
        if (colHalf > 26.0f) colHalf = 26.0f;
      } else {
        colHalf = plotW * 0.35f;
      }
      hp.hitHalfWidth = colHalf;
      REAL sumY = 0;
      int count = 0;
      double soloValue = -1;
      for (int s = 0; s < seriesCount; ++s) {
        if ((int)allPts[(size_t)s].size() != n || !allOk[(size_t)s][(size_t)i]) continue;
        const auto& values = series[s];
        if ((int)values.size() != n) continue;
        if (count == 0) hp.x = allPts[(size_t)s][(size_t)i].X;
        const float py = allPts[(size_t)s][(size_t)i].Y;
        sumY += py;
        soloValue = values[i];
        ++count;
        Color c = colors[s % colorCount];
        hp.markerYs.push_back(py);
        hp.markerColors.push_back(ToArgb(c));
        const std::wstring& who = s < (int)legend.size() ? legend[s] : L"Compte";
        std::wstring label = who.size() > 22 ? who.substr(0, 20) + L"…" : who;
        wchar_t metric[40];
        FormatHoverMetric(asPercent, values[i], metric, 40);
        wchar_t row[96];
        swprintf_s(row, L"%s  %s", label.c_str(), metric);
        hp.accountLines.emplace_back(row);
      }
      if (count == 0) continue;
      hp.y = sumY / (REAL)count;
      if (i < (int)dayLabels.size()) hp.xLabel = dayLabels[i];
      if (isoDates && i < (int)isoDates->size()) {
        const std::wstring ds = IsoToDisplayStamp((*isoDates)[i]);
        if (!ds.empty()) hp.stamp = ds;
      } else if (!hp.xLabel.empty()) {
        hp.stamp = hp.xLabel;
      }
      hp.value = soloValue;
      state->chartHits.push_back(std::move(hp));
    }
  }

  const int maxLabels = std::max(4, (int)(plotW / 42.0f));
  const int step = std::max(1, (n + maxLabels - 1) / maxLabels);
  StringFormat fmt;
  fmt.SetAlignment(StringAlignmentCenter);
  fmt.SetLineAlignment(StringAlignmentNear);
  auto drawX = [&](int i) {
    wchar_t lbl[12];
    if (i < (int)dayLabels.size() && !dayLabels[i].empty())
      wcsncpy_s(lbl, dayLabels[i].c_str(), _TRUNCATE);
    else
      swprintf_s(lbl, L"%d", i + 1);
    REAL t = n == 1 ? 0.5f : (REAL)i / (REAL)(n - 1);
    REAL fx = plotX + t * plotW;
    g.DrawString(lbl, -1, &tiny, RectF(fx - 12, y + h - labelBand - legBand, 24, labelBand), &fmt, &muted);
  };
  for (int i = 0; i < n; i += step) drawX(i);
  if (n > 1 && (n - 1) % step != 0) drawX(n - 1);

  REAL legY = y + h - legBand + 2;
  const REAL colW = (w - 16) / 2.0f;
  for (int s = 0; s < seriesCount && s < (int)legend.size(); ++s) {
    Color c = colors[s % colorCount];
    SolidBrush b(c);
    const int col = s % 2;
    const int row = s / 2;
    REAL lx = x + 8 + col * colW;
    REAL ly = legY + row * 14;
    g.FillRectangle(&b, RectF(lx, ly + 5, 14, 3));
    std::wstring name = legend[s];
    if (name.size() > 18) name = name.substr(0, 16) + L"…";
    g.DrawString(name.c_str(), -1, &tiny, PointF(lx + 18, ly), &muted);
  }
}

static bool DaysHaveTokenTotals(const std::vector<DailyRecord>& days) {
  for (const auto& d : days)
    if (d.totalTokens > 0) return true;
  return false;
}

static void DrawDailyHistoryChart(Graphics& g, REAL x, REAL y, REAL w, REAL h,
                                  const std::vector<DailyRecord>& days, Font& tiny, SolidBrush& muted,
                                  AppState* state) {
  if (days.empty()) return;
  auto series = HistoryStore::Instance().BuildDailyChartSeries(days);
  DrawLineSeriesChart(g, x, y, w, h, series.values, tiny, muted, &series.dayLabels, series.asPercent, state,
                      &series.stamps, series.asPercent, true);
}

static void FormatBucketXLabel(wchar_t* lbl, size_t n, const std::tm& tm, size_t index, int bucketMinutes,
                               int windowMinutes) {
  const int minuteInWindow = (int)index * bucketMinutes;
  if (windowMinutes <= 90 && bucketMinutes <= 5) {
    swprintf_s(lbl, n, L"%d", minuteInWindow);
    return;
  }
  if (windowMinutes > 4 * 60 && bucketMinutes >= 15) {
    swprintf_s(lbl, n, L"%02dh", tm.tm_hour);
    return;
  }
  if (bucketMinutes >= 60) {
    swprintf_s(lbl, n, L"%02dh", tm.tm_hour);
    return;
  }
  if (bucketMinutes >= 15) {
    swprintf_s(lbl, n, L"%d:%02d", tm.tm_hour, tm.tm_min);
    return;
  }
  if (bucketMinutes >= 5) {
    swprintf_s(lbl, n, L"%02d:%02d", tm.tm_hour, tm.tm_min);
    return;
  }
  swprintf_s(lbl, n, L"%d", minuteInWindow);
}

static void DrawBucketLineChart(Graphics& g, REAL x, REAL y, REAL w, REAL h, const std::vector<double>& buckets,
                                int bucketMinutes, Font& tiny, SolidBrush& muted, AppState* state) {
  std::vector<std::wstring> labels(buckets.size());
  std::vector<std::wstring> stamps(buckets.size());
  const int windowMinutes = (int)buckets.size() * bucketMinutes;
  std::time_t now = std::time(nullptr);
  std::time_t windowStart = now - (std::time_t)windowMinutes * 60;
  for (size_t i = 0; i < buckets.size(); ++i) {
    std::time_t t = windowStart + (std::time_t)(i * bucketMinutes * 60);
    std::tm tm{};
    localtime_s(&tm, &t);
    wchar_t lbl[12];
    wchar_t stamp[40];
    FormatBucketXLabel(lbl, 12, tm, i, bucketMinutes, windowMinutes);
    if (bucketMinutes >= 60) {
      swprintf_s(stamp, L"%02d/%02d/%04d  %02d:00", tm.tm_mday, tm.tm_mon + 1, tm.tm_year + 1900,
                 tm.tm_hour);
    } else {
      swprintf_s(stamp, L"%02d/%02d/%04d  %02d:%02d", tm.tm_mday, tm.tm_mon + 1, tm.tm_year + 1900,
                 tm.tm_hour, tm.tm_min);
    }
    labels[i] = lbl;
    stamps[i] = stamp;
  }
  REAL xHalf = 14.0f;
  if (windowMinutes > 4 * 60 && bucketMinutes >= 15)
    xHalf = 12.0f;
  else if (bucketMinutes >= 15)
    xHalf = 18.0f;
  else if (windowMinutes <= 90 && bucketMinutes <= 5)
    xHalf = 11.0f;
  DrawLineSeriesChart(g, x, y, w, h, buckets, tiny, muted, &labels, false, state, &stamps, false,
                      true, xHalf);
}

static int CountActiveBuckets(const std::vector<double>& v) {
  int n = 0;
  for (double x : v)
    if (x > 0) ++n;
  return n;
}

static std::vector<double> MergeBuckets(const std::vector<double>& src, int factor) {
  if (factor <= 1 || src.empty()) return src;
  std::vector<double> out((src.size() + factor - 1) / factor, 0);
  for (size_t i = 0; i < src.size(); ++i) out[i / factor] += src[i];
  return out;
}

static double SumBucketTokens(const std::vector<double>& v) {
  double s = 0;
  for (double x : v) s += x;
  return s;
}

static double ResolveRingTokenTotal(const AppState& state) {
  const BillingSnapshot& snap = state.snapshot;
  if (snap.totalTokens > 0) return snap.totalTokens;

  double sum = 0;
  for (const auto& m : snap.models) sum += m.tokens;
  if (sum > 0) return sum;

  for (const auto& d : state.stats.last30Days) {
    if (d.totalTokens > 0) sum += d.totalTokens;
  }
  if (sum > 0) return sum;

  if (!state.accountEmail.empty()) {
    const auto days = HistoryStore::Instance().GetCalendarDays(30, state.accountEmail);
    for (const auto& d : days) {
      if (d.totalTokens > 0) sum += d.totalTokens;
    }
  }
  if (sum > 0) return sum;

  double recent = SumBucketTokens(state.hourlyTokenBuckets);
  if (recent <= 0) recent = SumBucketTokens(state.quarterHourTokenBuckets);
  if (recent <= 0) recent = SumBucketTokens(state.minuteTokenBuckets);
  return recent;
}

REAL DrawGlobalOverview(Graphics& g, AppState& state, int w, int h, Font& tiny, Font& small,
                        Font& /*mono*/, Font& /*hero*/, SolidBrush& white, SolidBrush& muted,
                        SolidBrush& /*mint*/, SolidBrush& sky, SolidBrush& amber) {
  const StatsSummary& st = state.stats;
  const REAL margin = 14;
  const REAL innerW = (REAL)w - 2 * margin;
  const REAL top = 82;
  const REAL footerHint =
      (!state.expanded && state.viewMode == ViewMode::Overview) ? 36.0f : 22.0f;

  const REAL metricsStackH = kShowAdditionalQuotaRow ? 86.0f : 52.0f;
  const REAL minChartsH = 118.0f;
  REAL ringSpace = (REAL)h - top - footerHint - metricsStackH - minChartsH;
  if (ringSpace < 96) ringSpace = 96;
  REAL ringR = std::min({innerW * 0.32f, ringSpace * 0.48f, 92.0f});
  if (ringR < 52) ringR = 52;
  REAL ringThick = std::max(10.0f, ringR * 0.17f);

  const REAL blockW = std::min(innerW, std::max(ringR * 2.2f + 16.0f, 252.0f));
  const REAL blockX = ((REAL)w - blockW) * 0.5f;

  const double pct = state.snapshot.usagePercent;
  const bool alert = state.snapshot.alertTriggered;
  const int warnFrom = state.alertThreshold > 0 ? state.alertThreshold : 75;

  const double total = state.snapshot.usagePercent;
  const double incl =
      state.snapshot.includedQuotaPercent >= 0 ? state.snapshot.includedQuotaPercent : total;
  const double add = state.snapshot.additionalPercent > 0 ? state.snapshot.additionalPercent : 0;

  const REAL ringCx = (REAL)w * 0.5f;
  const REAL ringCy = top + ringR + 2;
  const double ringTokens = ResolveRingTokenTotal(state);
  const double ringLabelPct = incl >= 0 ? incl : pct;
  DrawRing(g, ringCx, ringCy, ringR, ringThick, pct < 0 ? 0 : pct, alert, warnFrom, ringTokens,
           ringLabelPct);

  wchar_t line[160];
  wchar_t row[64];
  REAL rowY = ringCy + ringR + 12;
  SolidBrush rose(Color(255, 251, 113, 133));
  if (kShowAdditionalQuotaRow) {
    if (add > 0) {
      swprintf_s(row, L"%.1f%%", add);
      rowY = DrawMetricRow(g, blockX, rowY, blockW, L"Additionnel", row, tiny, muted, rose);
    } else if (incl >= 0) {
      rowY = DrawMetricRow(g, blockX, rowY, blockW, L"Additionnel", L"0%", tiny, muted, sky);
    }
  }
  (void)add;

  if (st.daysRemaining > 0) {
    if (st.daysRemaining == 1)
      swprintf_s(line, L"1 jour restant");
    else
      swprintf_s(line, L"%d jours restants", st.daysRemaining);
    if (st.projectedEndOfCycle >= 0)
      swprintf_s(line, L"%s · proj. %.0f%%", line, st.projectedEndOfCycle);
  } else if (!state.snapshot.billingCycleEnd.empty()) {
    std::wstring end(state.snapshot.billingCycleEnd.begin(), state.snapshot.billingCycleEnd.end());
    swprintf_s(line, L"Fin cycle %s", end.c_str());
  } else {
    wcsncpy_s(line, L"Cycle en cours", _TRUNCATE);
  }

  DrawPill(g, RectF(blockX, rowY + 2, blockW, 26), line, tiny, Color(32, 16, 185, 129),
           Color(60, 52, 211, 153), Color(255, 110, 231, 183));
  REAL bottom = rowY + 34;
  if (!state.snapshot.planName.empty()) {
    std::wstring plan(state.snapshot.planName.begin(), state.snapshot.planName.end());
    swprintf_s(line, L"Forfait %s", plan.c_str());
    StringFormat planFmt;
    planFmt.SetAlignment(StringAlignmentCenter);
    planFmt.SetLineAlignment(StringAlignmentNear);
    g.DrawString(line, -1, &tiny, RectF(blockX, bottom - 2, blockW, 14), &planFmt, &sky);
    bottom += 16;
  }
  (void)amber;

  REAL chartTop = bottom + 8;
  REAL chartBudget = (REAL)h - chartTop - footerHint;
  if (chartBudget < 52) return bottom + 4;

  std::vector<double> perMinute = state.minuteTokenBuckets;
  if (perMinute.empty()) perMinute.assign(180, 0);
  AdaptiveBucketSeries rt = BuildAdaptiveRealtime(perMinute);
  AdaptiveBucketSeries longRt = BuildAdaptiveLongChart(perMinute, state.quarterHourTokenBuckets);

  const REAL titleH = 16;
  const REAL gap = 10;
  const bool showHour = chartBudget >= 168;
  REAL minuteH = showHour ? std::max(70.0f, (chartBudget - titleH * 2 - gap) * 0.52f)
                          : std::max(48.0f, chartBudget - titleH - 4);
  REAL hourH = showHour ? std::max(58.0f, chartBudget - minuteH - titleH * 2 - gap) : 0;
  if (!showHour && minuteH > chartBudget - titleH)
    minuteH = std::max(44.0f, chartBudget - titleH - 2);

  wchar_t rtTitle[80];
  if (rt.bucketMinutes <= 1)
    swprintf_s(rtTitle, L"Temps reel · tok/min (%d min)", rt.windowMinutes);
  else
    swprintf_s(rtTitle, L"Temps reel · tok / %d min (%d min)", rt.bucketMinutes, rt.windowMinutes);
  g.DrawString(rtTitle, -1, &small, PointF(margin, chartTop), &white);
  chartTop += titleH;
  DrawBucketLineChart(g, margin, chartTop, innerW, minuteH, rt.values, rt.bucketMinutes, tiny, muted,
                      &state);
  if (CountActiveBuckets(rt.values) == 0) {
    StringFormat center;
    center.SetAlignment(StringAlignmentCenter);
    center.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(L"Pas encore d'activite recente", -1, &tiny,
                 RectF(margin, chartTop, innerW, minuteH - 16), &center, &muted);
  }
  chartTop += minuteH + gap;

  if (showHour && hourH > 0) {
    wchar_t hourTitle[80];
    const int winH = (longRt.windowMinutes + 59) / 60;
    if (longRt.bucketMinutes >= 60)
      swprintf_s(hourTitle, L"tok/h (%d h)", winH);
    else if (longRt.bucketMinutes > 1)
      swprintf_s(hourTitle, L"tok / %d min (%d h)", longRt.bucketMinutes, winH);
    else
      swprintf_s(hourTitle, L"tok/min (%d h)", winH);
    g.DrawString(hourTitle, -1, &small, PointF(margin, chartTop), &white);
    chartTop += titleH;
    DrawBucketLineChart(g, margin, chartTop, innerW, hourH, longRt.values, longRt.bucketMinutes, tiny,
                        muted, &state);
    if (CountActiveBuckets(longRt.values) == 0) {
      StringFormat center;
      center.SetAlignment(StringAlignmentCenter);
      center.SetLineAlignment(StringAlignmentCenter);
      g.DrawString(L"Pas encore d'activite sur cette fenetre", -1, &tiny,
                   RectF(margin, chartTop, innerW, hourH - 16), &center, &muted);
    }
    chartTop += hourH + 4;
  }
  return chartTop;
}

void DrawStatCard(Graphics& g, const RectF& r, const wchar_t* label, const wchar_t* value, Font& tiny,
                  Font& valueFont, SolidBrush& muted, SolidBrush& valueBrush) {
  DrawRoundRect(g, r, 10, Color(32, 255, 255, 255), Color(48, 255, 255, 255));
  g.DrawString(label, -1, &tiny, PointF(r.X + 8, r.Y + 6), &muted);
  StringFormat farFmt;
  farFmt.SetAlignment(StringAlignmentFar);
  farFmt.SetLineAlignment(StringAlignmentNear);
  g.DrawString(value, -1, &valueFont, RectF(r.X + 6, r.Y + 22, r.Width - 12, 24), &farFmt, &valueBrush);
}

void DrawStatsView(Graphics& g, AppState& state, int w, int h, Font& tiny, Font& mono, Font& small,
                   SolidBrush& white, SolidBrush& muted, SolidBrush& mint, SolidBrush& sky, SolidBrush& amber) {
  const StatsSummary& st = state.stats;
  wchar_t line[200];
  wchar_t a[40], b[40];

  const REAL margin = 14;
  const REAL innerW = (REAL)w - 2 * margin;
  const REAL top = 82;
  const bool showCycleFooter =
      !state.snapshot.billingCycleEnd.empty() &&
      (state.expanded || state.viewMode == ViewMode::Statistics);
  const REAL footerReserve = showCycleFooter ? 22.0f : 10.0f;

  const REAL cardGap = 6;
  REAL cardH = 48;
  REAL cardW = (innerW - cardGap * 2) / 3.0f;
  if (cardW < 88) cardW = (innerW - cardGap) / 2.0f;

  FontFamily ff(L"Segoe UI");
  Font cardVal(&ff, cardW < 95 ? 17.0f : 19.0f, FontStyleBold, UnitPixel);

  if (state.snapshot.usagePercent >= 0)
    swprintf_s(a, L"%.0f%%", state.snapshot.usagePercent);
  else
    wcsncpy_s(a, L"-", _TRUNCATE);
  if (st.projectedEndOfCycle >= 0)
    swprintf_s(b, L"%.0f%%", st.projectedEndOfCycle);
  else
    wcsncpy_s(b, L"-", _TRUNCATE);
  if (st.daysRemaining > 0)
    swprintf_s(line, L"%d j", st.daysRemaining);
  else
    wcsncpy_s(line, L"-", _TRUNCATE);

  const wchar_t* projLabel = cardW < 100 ? L"Proj. cycle" : L"Proj. fin cycle";

  REAL cardsBottom = 0;
  if (w >= 340) {
    DrawStatCard(g, RectF(margin, top, cardW, cardH), L"Usage actuel", a, tiny, cardVal, muted, white);
    DrawStatCard(g, RectF(margin + cardW + cardGap, top, cardW, cardH), projLabel, b, tiny, cardVal, muted,
                 st.projectedEndOfCycle > 90 ? amber : sky);
    DrawStatCard(g, RectF(margin + (cardW + cardGap) * 2, top, cardW, cardH), L"Restant", line, tiny, cardVal,
                 muted, mint);
    cardsBottom = top + cardH;
  } else {
    const REAL rowH = 48;
    DrawStatCard(g, RectF(margin, top, cardW, rowH), L"Usage", a, tiny, cardVal, muted, white);
    DrawStatCard(g, RectF(margin + cardW + cardGap, top, cardW, rowH), L"Restant", line, tiny, cardVal, muted,
                 mint);
    DrawStatCard(g, RectF(margin, top + rowH + cardGap, innerW, 44), projLabel, b, tiny, cardVal, muted,
                 st.projectedEndOfCycle > 90 ? amber : sky);
    cardsBottom = top + rowH + cardGap + 44;
  }
  (void)mono;

  REAL y = cardsBottom + 10;

  if (st.daysRecorded == 0) {
    g.DrawString(L"Sync API en cours ou aucune activite recente", -1, &tiny, PointF(margin, y), &amber);
    y += 18;
  }

  if (st.avgDailyTokens >= 0) {
    FormatTokPerDay(st.avgDailyTokens, line, 200);
    g.DrawString(line, -1, &tiny, PointF(margin, y), &muted);
  }
  if (st.daysRecorded > 0) {
    swprintf_s(line, L"%d jours avec activite", st.daysRecorded);
    StringFormat right;
    right.SetAlignment(StringAlignmentFar);
    g.DrawString(line, -1, &tiny, RectF(margin, y, innerW, 16), &right, &muted);
  }
  y += 18;

  const auto& month = st.last30Days;
  std::vector<DailyRecord> last14;
  if (!month.empty()) {
    last14 = month.size() > 14 ? std::vector<DailyRecord>(month.end() - 14, month.end()) : month;
  }

  const REAL titleH = 17;
  const REAL blockGap = 10;
  const REAL chartMin14 = 120;
  const REAL chartMinMonth = 100;

  REAL chartsBudget = (REAL)h - footerReserve - y;
  if (chartsBudget < chartMin14 + titleH) chartsBudget = chartMin14 + titleH;

  REAL chart14H = chartMin14;
  REAL chartMonthH = 0;
  const bool canShowMonth =
      !month.empty() && chartsBudget >= chartMin14 + chartMinMonth + titleH * 2 + blockGap + 8;
  if (canShowMonth) {
    chart14H = (chartsBudget - titleH * 2 - blockGap) * 0.55f;
    if (chart14H < chartMin14) chart14H = chartMin14;
    chartMonthH = chartsBudget - chart14H - titleH * 2 - blockGap;
    if (chartMonthH < chartMinMonth) {
      chartMonthH = 0;
      chart14H = std::max(chartMin14, chartsBudget - titleH - 4);
    }
  } else {
    chart14H = std::max(chartMin14, chartsBudget - titleH - 4);
  }

  // 1) 14 jours — points toutes les 6 h
  const bool chartTokens = DaysHaveTokenTotals(last14);
  if (!last14.empty()) {
    g.DrawString(chartTokens ? L"tok/jour · 14 derniers jours" : L"Quota (%), 14 derniers jours", -1, &small,
                 PointF(margin, y), &white);
    y += titleH;
    DrawDailyHistoryChart(g, margin, y, innerW, chart14H, last14, tiny, muted, &state);
    y += chart14H + blockGap;
  }

  // 2) mois (30 j)
  if (chartMonthH > 0 && !month.empty()) {
    const bool monthTokens = DaysHaveTokenTotals(month);
    g.DrawString(monthTokens ? L"tok/jour · 30 derniers jours" : L"Quota (%), 30 derniers jours", -1, &small,
                 PointF(margin, y), &white);
    y += titleH;
    DrawDailyHistoryChart(g, margin, y, innerW, chartMonthH, month, tiny, muted, &state);
  }
}

void DrawAccountsView(Graphics& g, AppState& state, int w, int h, Font& tiny, Font& small,
                      SolidBrush& white, SolidBrush& muted, SolidBrush& mint, SolidBrush& sky) {
  const REAL margin = 14;
  const REAL innerW = (REAL)w - 2 * margin;
  const REAL top = 82;
  const REAL footerReserve = 14.0f;

  auto accounts = HistoryStore::Instance().ListAccountOverviews(state.accountEmail);
  auto multi =
      HistoryStore::Instance().GetMultiAccountTokenSeries(30, state.accountEmail, 3);

  g.DrawString(L"Comptes enregistres ici", -1, &small, PointF(margin, top), &white);
  REAL y = top + 20;

  if (accounts.empty()) {
    g.DrawString(L"Ouvre Cursor avec un compte : les valeurs s'ajoutent au fil des synchros.", -1,
                 &tiny, RectF(margin, y, innerW, 40), nullptr, &muted);
    return;
  }

  const REAL rowH = 42;
  const int maxRows = 3;
  int shown = 0;
  SolidBrush rose(Color(255, 251, 113, 133));
  for (const auto& acc : accounts) {
    if (shown >= maxRows) break;
    Color stroke =
        acc.isActive ? Color(100, 52, 211, 153) : Color(40, 255, 255, 255);
    Color fill = acc.isActive ? Color(40, 16, 185, 129) : Color(28, 255, 255, 255);
    DrawRoundRect(g, RectF(margin, y, innerW, rowH - 4), 10, fill, stroke);

    std::wstring mail(acc.email.begin(), acc.email.end());
    if (mail.size() > 28) mail = mail.substr(0, 26) + L"…";
    g.DrawString(mail.c_str(), -1, &tiny, PointF(margin + 10, y + 6), acc.isActive ? &mint : &white);

    wchar_t pct[24];
    if (acc.latestUsagePercent >= 0)
      swprintf_s(pct, L"%.0f %%", acc.latestUsagePercent);
    else
      wcsncpy_s(pct, L"-", _TRUNCATE);

    wchar_t tok[24];
    FormatTokCompact(acc.latestTokens, tok, 24, true);

    StringFormat farFmt;
    farFmt.SetAlignment(StringAlignmentFar);
    farFmt.SetLineAlignment(StringAlignmentNear);
    wchar_t right[64];
    swprintf_s(right, L"%s  ·  %s", pct, tok);
    g.DrawString(right, -1, &tiny, RectF(margin + 8, y + 6, innerW - 16, 18), &farFmt,
                 acc.latestUsagePercent >= 90 ? &rose : &sky);

    if (acc.isActive) {
      g.DrawString(L"session actuelle", -1, &tiny, PointF(margin + 10, y + 22), &muted);
    } else if (!acc.planName.empty()) {
      std::wstring plan(acc.planName.begin(), acc.planName.end());
      g.DrawString(plan.c_str(), -1, &tiny, PointF(margin + 10, y + 22), &muted);
    }
    y += rowH;
    ++shown;
  }

  if ((int)accounts.size() > maxRows) {
    wchar_t more[48];
    swprintf_s(more, L"+%d autre(s) compte(s) dans l'historique", (int)accounts.size() - maxRows);
    g.DrawString(more, -1, &tiny, PointF(margin, y), &muted);
    y += 16;
  }

  y += 8;
  const REAL titleH = 17;
  const REAL chartMin = 120;
  REAL chartH = (REAL)h - footerReserve - y - titleH - 18;
  if (chartH < chartMin) chartH = chartMin;

  const wchar_t* chartTitle = multi.chartAsPercent ? L"Quota du cycle (%) · 30 jours"
                                                   : L"tok/jour · 30 jours";
  g.DrawString(chartTitle, -1, &small, PointF(margin, y), &white);
  y += titleH;
  g.DrawString(L"3 comptes · points relies (chute = nouveau cycle)", -1, &tiny, PointF(margin, y), &muted);
  y += 14;

  static const Color kSeriesColors[] = {
      Color(255, 52, 211, 153), Color(255, 56, 189, 248), Color(255, 251, 191, 36),
      Color(255, 251, 113, 133), Color(255, 167, 139, 250),
  };

  DrawMultiLineSeriesChart(g, margin, y, innerW, chartH, multi.dayLabels, multi.tokenValuesByAccount,
                           multi.legendLabels, kSeriesColors, 3, tiny, muted, &state,
                           multi.chartAsPercent, &multi.dates, multi.chartAsPercent);

  if (multi.tokenValuesByAccount.size() < 2) {
    g.DrawString(L"Connecte un autre compte Cursor pour une 2e courbe.", -1, &tiny,
                 PointF(margin, y + chartH + 4), &muted);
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
  const int tabY0 = 50;
  const int tabY1 = 76;
  if (y < tabY0 || y >= tabY1) return -1;
  const int kTabs = 3;
  const int tabW = (windowW - 40) / kTabs;
  if (x < 10 || x >= 10 + tabW * kTabs) return -1;
  if ((x - 10) / tabW >= kTabs) return -1;
  return (x - 10) / tabW;
}

int HitTestChartPoint(const AppState& state, int x, int y) {
  const float r2 = 11.0f * 11.0f;
  const float colR2 = 22.0f * 22.0f;
  int best = -1;
  float bestD = colR2;
  const bool inChart = PointInChartArea(state, x, y);
  for (int i = 0; i < (int)state.chartHits.size(); ++i) {
    const auto& hit = state.chartHits[i];
    float dx = hit.x - (float)x;
    float dy = hit.y - (float)y;
    const bool column = hit.hitHalfWidth > 0.5f;
    const bool grouped = !hit.accountLines.empty();
    float d;
    if ((column || grouped) && inChart) {
      const float half = column ? hit.hitHalfWidth : 24.0f;
      if (std::fabs(dx) > half) continue;
      if (column && hit.crossY1 > hit.crossY0 &&
          (y < hit.crossY0 || y > hit.crossY1))
        continue;
      d = column ? std::fabs(dx) : dx * dx + dy * dy * 0.1f;
    } else {
      d = dx * dx + dy * dy;
      if (d > r2) continue;
    }
    if (d <= bestD) {
      bestD = d;
      best = i;
    }
  }
  return best;
}

bool PointInChartArea(const AppState& state, int x, int y) {
  POINT pt{x, y};
  for (const RECT& r : state.chartAreas)
    if (PtInRect(&r, pt)) return true;
  return false;
}

bool UiMotionEnabled() {
  BOOL on = TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
  return on != FALSE;
}

float LoaderPhase01() {
  return (float)(GetTickCount64() % 1400) / 1400.0f;
}

void DrawShimmerBar(Graphics& g, const RectF& r, float phase, REAL radius = 8.0f) {
  DrawRoundRect(g, r, radius, Color(34, 255, 255, 255), Color(28, 255, 255, 255));
  const REAL span = r.Width + 48.0f;
  const REAL x0 = r.X - 24.0f + span * phase;
  LinearGradientBrush shine(
      PointF(x0, r.Y), PointF(x0 + span * 0.55f, r.Y),
      Color(0, 255, 255, 255), Color(90, 52, 211, 153));
  GraphicsPath clipPath;
  REAL d = radius * 2;
  clipPath.AddArc(r.X, r.Y, d, d, 180, 90);
  clipPath.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
  clipPath.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
  clipPath.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
  clipPath.CloseFigure();
  g.SetClip(&clipPath);
  g.FillRectangle(&shine, r);
  g.ResetClip();
}

void DrawIndeterminateRing(Graphics& g, REAL cx, REAL cy, REAL radius, REAL thickness, float phase,
                           bool motion) {
  RectF box(cx - radius, cy - radius, radius * 2, radius * 2);
  Pen track(Color(48, 255, 255, 255), thickness);
  track.SetStartCap(LineCapRound);
  track.SetEndCap(LineCapRound);
  g.DrawArc(&track, box, 0, 360);

  REAL start = motion ? -90.0f + phase * 360.0f : -90.0f;
  REAL sweep = motion ? 250.0f : 200.0f;
  BYTE alpha = motion ? (BYTE)255 : (BYTE)(190 + 50 * std::sin(phase * 3.14159265f * 2));
  Pen arc(Color(alpha, 52, 211, 153), thickness);
  arc.SetStartCap(LineCapRound);
  arc.SetEndCap(LineCapRound);
  g.DrawArc(&arc, box, start, sweep);
}

void DrawBootstrapLoader(Graphics& g, const AppState& state, int w, int h, Font& small, Font& tiny,
                         SolidBrush& white, SolidBrush& muted, SolidBrush& mint) {
  const REAL top = 82.0f;
  const REAL bottomPad = 26.0f;
  const REAL areaH = (REAL)h - top - bottomPad;
  const REAL margin = 14.0f;
  const REAL innerW = (REAL)w - 2 * margin;
  const bool motion = UiMotionEnabled();
  const float phase = LoaderPhase01();

  RectF panel(margin, top, innerW, areaH);
  DrawRoundRect(g, panel, 14, Color(22, 15, 23, 42), Color(42, 52, 211, 153));

  const REAL ringR = std::min(innerW * 0.22f, areaH * 0.18f);
  const REAL ringCx = (REAL)w * 0.5f;
  const REAL ringCy = top + areaH * 0.22f;
  DrawIndeterminateRing(g, ringCx, ringCy, std::max(ringR, 34.0f), 4.0f, phase, motion);

  ULONGLONG elapsed = state.loadingSince ? GetTickCount64() - state.loadingSince : 0;
  const wchar_t* status =
      elapsed < 500 ? L"Lancement…"
                    : (state.accountEmail.empty() ? L"Lecture du token Cursor…"
                                                  : L"Synchronisation du compte…");

  StringFormat center;
  center.SetAlignment(StringAlignmentCenter);
  center.SetLineAlignment(StringAlignmentNear);
  g.DrawString(status, -1, &small, RectF(margin, ringCy + ringR + 10, innerW, 22), &center, &white);

  REAL shY = ringCy + ringR + 44;
  const REAL barH = 12.0f;
  const REAL barGap = 10.0f;
  DrawShimmerBar(g, RectF(margin + innerW * 0.12f, shY, innerW * 0.76f, barH), phase);
  shY += barH + barGap;
  DrawShimmerBar(g, RectF(margin + innerW * 0.18f, shY, innerW * 0.52f, barH), phase + 0.12f);
  shY += barH + barGap;
  DrawShimmerBar(g, RectF(margin + innerW * 0.22f, shY, innerW * 0.44f, barH), phase + 0.24f);

  shY += barH + 18;
  const REAL chartH = std::max(52.0f, areaH - (shY - top) - 58);
  DrawShimmerBar(g, RectF(margin, shY, innerW, chartH * 0.48f), phase + 0.08f, 10);
  shY += chartH * 0.48f + 10;
  DrawShimmerBar(g, RectF(margin, shY, innerW, std::max(40.0f, chartH * 0.42f)), phase + 0.2f, 10);

  g.DrawString(L"Actuel · historique · comptes", -1, &tiny,
               RectF(margin, top + areaH - 22, innerW, 18), &center, &muted);
  (void)mint;
}

void DrawChartPopover(Graphics& g, const ChartHoverPoint& hp, Font& tiny, int windowW) {
  const bool multi = !hp.accountLines.empty();
  wchar_t val[48];
  if (!multi) FormatHoverValueLine(hp, val, 48);

  const std::wstring& when = !hp.stamp.empty() ? hp.stamp : hp.xLabel;
  wchar_t line1[64];
  if (!when.empty())
    swprintf_s(line1, L"%s", when.c_str());
  else
    wcsncpy_s(line1, L"Date inconnue", _TRUNCATE);

  const bool hasDetail = !multi && !hp.detail.empty();
  RectF m1;
  g.MeasureString(line1, -1, &tiny, PointF(0, 0), &m1);
  const REAL padX = 12;
  const REAL padY = 7;
  const REAL gap = 3;
  const REAL rowH = 14;
  REAL bw = m1.Width;
  if (!multi) {
    RectF m2, m3;
    g.MeasureString(val, -1, &tiny, PointF(0, 0), &m2);
    bw = std::max(bw, m2.Width);
    if (hasDetail) {
      g.MeasureString(hp.detail.c_str(), -1, &tiny, PointF(0, 0), &m3);
      bw = std::max(bw, m3.Width);
    }
  } else {
    for (const auto& row : hp.accountLines) {
      RectF mr;
      g.MeasureString(row.c_str(), -1, &tiny, PointF(0, 0), &mr);
      bw = std::max(bw, mr.Width);
    }
  }
  bw = std::min(bw + padX * 2, 248.0f);
  REAL bh = m1.Height + padY * 2 + gap;
  if (multi)
    bh += (REAL)hp.accountLines.size() * rowH;
  else {
    bh += rowH;
    if (hasDetail) bh += rowH + gap;
  }
  REAL bx = hp.x - bw / 2;
  if (windowW > 0) {
    if (bx < 8) bx = 8;
    if (bx + bw > (REAL)windowW - 8) bx = (REAL)windowW - 8 - bw;
  }
  REAL by = hp.y - bh - 12;
  if (hp.tipMinY > 0 && by < hp.tipMinY) by = std::min(hp.y + 14, hp.crossY1 - bh - 6);
  if (by < 8) by = hp.y + 14;

  if (hp.crossY1 > hp.crossY0 && !hp.markerYs.empty()) {
    Pen guide(Color(90, 100, 116, 139), 1.0f);
    guide.SetDashStyle(DashStyleDash);
    g.DrawLine(&guide, hp.x, hp.crossY0, hp.x, hp.crossY1);
    for (size_t m = 0; m < hp.markerYs.size(); ++m) {
      Color c = m < hp.markerColors.size() ? ColorFromArgb(hp.markerColors[m]) : Color(255, 52, 211, 153);
      SolidBrush ring(c);
      g.FillEllipse(&ring, RectF(hp.x - 4.5f, hp.markerYs[m] - 4.5f, 9, 9));
      SolidBrush core(Color(255, 12, 16, 24));
      g.FillEllipse(&core, RectF(hp.x - 2.0f, hp.markerYs[m] - 2.0f, 4, 4));
    }
  }

  DrawRoundRect(g, RectF(bx, by, bw, bh), 8, Color(248, 15, 23, 36), Color(100, 52, 211, 153));
  SolidBrush stampBrush(Color(220, 148, 163, 184));
  SolidBrush valueBrush(Color(255, 236, 253, 245));
  SolidBrush detailBrush(Color(200, 148, 163, 184));
  StringFormat centerFmt;
  centerFmt.SetAlignment(StringAlignmentCenter);
  centerFmt.SetLineAlignment(StringAlignmentNear);
  StringFormat leftFmt;
  leftFmt.SetAlignment(StringAlignmentNear);
  leftFmt.SetLineAlignment(StringAlignmentNear);
  REAL cy = by + padY;
  g.DrawString(line1, -1, &tiny, RectF(bx, cy, bw, m1.Height + 2), &centerFmt, &stampBrush);
  cy += m1.Height + gap;
  if (multi) {
    for (size_t ri = 0; ri < hp.accountLines.size(); ++ri) {
      Color c = ri < hp.markerColors.size() ? ColorFromArgb(hp.markerColors[ri]) : Color(255, 52, 211, 153);
      SolidBrush sw(c);
      g.FillEllipse(&sw, RectF(bx + 10, cy + 4, 7, 7));
      g.DrawString(hp.accountLines[ri].c_str(), -1, &tiny, RectF(bx + 22, cy, bw - 30, rowH), &leftFmt,
                   &valueBrush);
      cy += rowH;
    }
  } else {
    g.DrawString(val, -1, &tiny, RectF(bx, cy, bw, rowH), &centerFmt, &valueBrush);
    if (hasDetail) {
      cy += rowH + gap;
      g.DrawString(hp.detail.c_str(), -1, &tiny, RectF(bx, cy, bw, rowH), &centerFmt, &detailBrush);
    }
  }

  if (!multi) {
    SolidBrush ring(Color(255, 52, 211, 153));
    g.FillEllipse(&ring, RectF(hp.x - 5.5f, hp.y - 5.5f, 11, 11));
    SolidBrush core(Color(255, 248, 250, 252));
    g.FillEllipse(&core, RectF(hp.x - 2.5f, hp.y - 2.5f, 5, 5));
  }
}

void PaintWidget(HWND hwnd, HDC hdc, AppState& state) {
  RECT rc{};
  GetClientRect(hwnd, &rc);
  int w = rc.right - rc.left;
  int h = rc.bottom - rc.top;

  state.chartHits.clear();
  state.chartAreas.clear();

  Bitmap buffer(w, h, PixelFormat32bppPARGB);
  Graphics g(&buffer);
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
  g.Clear(Color(0, 0, 0, 0));

  GraphicsPath shell;
  REAL rad = 18;
  RectF shellR(1, 1, (REAL)w - 2, (REAL)h - 2);
  REAL d = rad * 2;
  shell.AddArc(shellR.X, shellR.Y, d, d, 180, 90);
  shell.AddArc(shellR.GetRight() - d, shellR.Y, d, d, 270, 90);
  shell.AddArc(shellR.GetRight() - d, shellR.GetBottom() - d, d, d, 0, 90);
  shell.AddArc(shellR.X, shellR.GetBottom() - d, d, d, 90, 90);
  shell.CloseFigure();
  g.SetClip(&shell);
  FillPanelGradient(g, w, h);
  g.ResetClip();
  DrawRoundRect(g, shellR, rad, Color(0, 0, 0, 0), Color(55, 52, 211, 153));

  FontFamily ff(L"Segoe UI");
  Font title(&ff, 15, FontStyleBold, UnitPixel);
  Font small(&ff, 14, FontStyleRegular, UnitPixel);
  Font mono(&ff, 22, FontStyleBold, UnitPixel);
  Font hero(&ff, 34, FontStyleBold, UnitPixel);
  Font tiny(&ff, 12, FontStyleRegular, UnitPixel);
  SolidBrush mint(Color(255, 52, 211, 153));
  SolidBrush white(Color(255, 248, 250, 252));
  SolidBrush muted(Color(255, 148, 163, 184));
  SolidBrush danger(Color(255, 251, 113, 133));
  SolidBrush sky(Color(255, 56, 189, 248));
  SolidBrush amber(Color(255, 251, 191, 36));

  g.DrawString(L"Token Monitor", -1, &title, PointF(14, 10), &white);
  SolidBrush mintDot(Color(255, 52, 211, 153));
  g.FillEllipse(&mintDot, RectF(4, 14, 6, 6));
  DrawMinimizeButton(g, w);
  DrawCloseButton(g, w);

  if (!state.accountEmail.empty()) {
    std::wstring mail(state.accountEmail.begin(), state.accountEmail.end());
    StringFormat mailFmt;
    mailFmt.SetTrimming(StringTrimmingEllipsisCharacter);
    mailFmt.SetFormatFlags(StringFormatFlagsNoWrap);
    g.DrawString(mail.c_str(), -1, &tiny, RectF(14, 28, (REAL)w - 58, 16), &mailFmt, &muted);
  }

  const REAL tabY = 50.0f;
  const REAL tabW = (REAL)((w - 40) / 3);
  DrawTab(g, RectF(10, tabY, tabW - 4, 26), L"Actuel", state.viewMode == ViewMode::Overview);
  DrawTab(g, RectF(10 + tabW, tabY, tabW - 4, 26), L"Historique",
          state.viewMode == ViewMode::Statistics);
  DrawTab(g, RectF(10 + tabW * 2, tabY, tabW - 4, 26), L"Comptes",
          state.viewMode == ViewMode::Accounts);

  wchar_t line[180];
  wchar_t a[40], b[40];
  const auto& models = state.snapshot.models;

  const bool bootstrap = state.loading && !state.initialLoadDone;

  REAL overviewBottom = 0;
  if (bootstrap) {
    DrawBootstrapLoader(g, state, w, h, small, tiny, white, muted, mint);
  } else if (state.viewMode == ViewMode::Overview) {
    overviewBottom =
        DrawGlobalOverview(g, state, w, h, tiny, small, mono, hero, white, muted, mint, sky, amber);
  } else if (state.viewMode == ViewMode::Statistics) {
    DrawStatsView(g, state, w, h, tiny, mono, small, white, muted, mint, sky, amber);
  } else {
    DrawAccountsView(g, state, w, h, tiny, small, white, muted, mint, sky);
  }

  if (!state.statusError.empty() || !state.tokenOk) {
    std::wstring err = state.statusError.empty()
                           ? L"Token Cursor introuvable"
                           : std::wstring(state.statusError.begin(), state.statusError.end());
    if (err.size() > 32) err = err.substr(0, 30) + L"..";
    g.DrawString(err.c_str(), -1, &small, PointF(12, (REAL)h - 26), &danger);
  } else if (!bootstrap && !state.expanded && state.viewMode == ViewMode::Overview) {
    g.DrawString(L"Double-clic pour le detail · historique dans l'onglet", -1, &tiny, PointF(14, (REAL)h - 38),
                 &muted);
  }

  // Modeles uniquement en vue etendue (sinon chevauche le graphique horaire)
  if (!bootstrap && state.viewMode == ViewMode::Overview && state.expanded) {
    const int maxRows = 8;
    REAL yStart = overviewBottom > 0 ? overviewBottom + 4 : 260.0f;
    if (!models.empty() && yStart + 40 < h - 24) {
      g.DrawString(L"Repartition modeles", -1, &tiny, PointF(14, yStart - 16), &muted);
      REAL y = yStart;
      int shown = 0;
      for (size_t i = 0; i < models.size() && shown < maxRows; ++i) {
        if (y + 30 > h - 28) break;
        const auto& m = models[i];
        std::wstring name(m.name.begin(), m.name.end());
        if (name.size() > 22) name = name.substr(0, 20) + L"..";
        FormatTokCompact(m.tokens, a, 40);
        FormatPct(m.percent, b, 40);

        DrawRoundRect(g, RectF(12, y, (REAL)w - 24, 26), 8, Color(24, 255, 255, 255), Color(35, 255, 255, 255));
        swprintf_s(line, L"%d. %s", shown + 1, name.c_str());
        g.DrawString(line, -1, &tiny, PointF(18, y + 4), &white);
        swprintf_s(line, L"%s · %s", a, b);
        g.DrawString(line, -1, &tiny, PointF((REAL)w - 132, y + 4), &muted);

        Color barColor = m.tier == 2 ? Color(220, 52, 211, 153) : Color(220, 56, 189, 248);
        DrawBar(g, 18, y + 20, (REAL)w - 36, 4, m.percent, barColor);
        y += 32;
        ++shown;
      }
    } else if (models.empty() && yStart + 18 < h - 28) {
      g.DrawString(L"Detail modeles apres la prochaine synchro API", -1, &tiny, PointF(14, yStart), &muted);
    }
  }

  if (!state.snapshot.billingCycleEnd.empty() && state.viewMode == ViewMode::Statistics) {
    std::wstring end(state.snapshot.billingCycleEnd.begin(), state.snapshot.billingCycleEnd.end());
    std::wstring plan(state.snapshot.planName.begin(), state.snapshot.planName.end());
    if (plan.empty()) plan = L"Pro";
    swprintf_s(line, L"%s · cycle -> %s", plan.c_str(), end.c_str());
    g.DrawString(line, -1, &tiny, PointF(14, (REAL)h - 18), &muted);
  }

  if (state.mouseX >= 0 && state.mouseY >= 0)
    state.hoverHit = HitTestChartPoint(state, state.mouseX, state.mouseY);
  if (state.hoverHit >= 0 && state.hoverHit < (int)state.chartHits.size())
    DrawChartPopover(g, state.chartHits[state.hoverHit], tiny, w);

  Graphics screen(hdc);
  screen.DrawImage(&buffer, 0, 0, w, h);
}
