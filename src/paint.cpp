#include "app_window.hpp"
#include "stats.hpp"
#include <gdiplus.h>
#include <string>
#include <cstdio>
#include <algorithm>
#include <ctime>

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
              int /*warnFrom*/ = 80) {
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
  if (percent < 0) wcsncpy_s(pct, L"-", _TRUNCATE);
  else if (percent > 100.0) swprintf_s(pct, L"%.1f%%", percent);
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

static void FormatAxisValue(double v, bool asPercent, wchar_t* buf, size_t n) {
  if (asPercent) {
    if (v >= 10.0 || v == 0.0) swprintf_s(buf, n, L"%.0f%%", v);
    else swprintf_s(buf, n, L"%.1f%%", v);
    return;
  }
  if (v >= 1000000.0) swprintf_s(buf, n, L"%.1f M", v / 1000000.0);
  else if (v >= 1000.0) swprintf_s(buf, n, L"%.0f k", v / 1000.0);
  else swprintf_s(buf, n, L"%.0f", v);
}

// Serie temps reel : pas d'abscisse selon l'inactivite recente (revient a 1 min des qu'il y a de l'activite)
struct AdaptiveRealtime {
  std::vector<double> values;
  int bucketMinutes = 1;
  int windowMinutes = 30;
};

static AdaptiveRealtime BuildAdaptiveRealtime(const std::vector<double>& perMinute) {
  AdaptiveRealtime out;
  if (perMinute.empty()) {
    out.values.assign(30, 0);
    return out;
  }

  int idleTail = 0;
  for (int i = (int)perMinute.size() - 1; i >= 0; --i) {
    if (perMinute[i] > 0) break;
    ++idleTail;
  }

  int step = 1;
  int keep = 30; // minutes de fenetre a partir de la fin
  if (idleTail <= 3) {
    // Activite recente (ou en cours) : resolution 1 min
    step = 1;
    keep = 30;
  } else if (idleTail <= 12) {
    // Calme depuis quelques minutes : pas de 5 min sur 1 h
    step = 5;
    keep = 60;
  } else if (idleTail <= 40) {
    step = 15;
    keep = 120;
  } else {
    step = 30;
    keep = 180;
  }

  if (keep > (int)perMinute.size()) keep = (int)perMinute.size();
  if (keep < step) keep = step;
  keep = (keep / step) * step; // multiple du pas

  const int start = (int)perMinute.size() - keep;
  const int nOut = keep / step;
  out.values.assign(nOut, 0);
  out.bucketMinutes = step;
  out.windowMinutes = keep;
  for (int i = 0; i < keep; ++i)
    out.values[i / step] += perMinute[start + i];
  return out;
}

static void DrawLineSeriesChart(Graphics& g, REAL x, REAL y, REAL w, REAL h, const std::vector<double>& values,
                                Font& tiny, SolidBrush& muted, const std::vector<std::wstring>* pointLabels,
                                bool asPercent, AppState* state,
                                const std::vector<std::wstring>* stamps = nullptr) {
  const REAL yAxisW = 44;
  const REAL padR = 8;
  const REAL padTop = 8;
  const REAL labelBand = 17;
  DrawRoundRect(g, RectF(x, y, w, h), 10, Color(24, 255, 255, 255), Color(42, 255, 255, 255));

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
  for (double v : values) maxVal = std::max(maxVal, v);
  if (maxVal < 0.01) maxVal = asPercent ? 1.0 : 1.0;
  // Echelle un peu au-dessus du max pour respirer
  double axisMax = maxVal * 1.08;
  if (asPercent && axisMax < 5) axisMax = 5;
  if (asPercent && axisMax > 100 && maxVal <= 100) axisMax = 100;

  const REAL plotX = x + yAxisW;
  const REAL plotW = std::max(20.0f, w - yAxisW - padR);
  const REAL plotY = y + padTop;
  const REAL plotH = std::max(14.0f, h - padTop - labelBand - 2);
  const int n = (int)values.size();

  // Grille + ordonnees
  Pen grid(Color(28, 148, 163, 184), 1.0f);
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
  for (int i = 0; i < n; ++i) {
    REAL t = n == 1 ? 0.5f : (REAL)i / (REAL)(n - 1);
    REAL fx = plotX + t * plotW;
    REAL ratio = (REAL)(values[i] / axisMax);
    pts[i] = PointF(fx, plotY + plotH - ratio * plotH);
  }

  if (n >= 2) {
    GraphicsPath area;
    area.StartFigure();
    area.AddLine(pts[0].X, plotY + plotH, pts[0].X, pts[0].Y);
    for (int i = 1; i < n; ++i) area.AddLine(pts[i - 1].X, pts[i - 1].Y, pts[i].X, pts[i].Y);
    area.AddLine(pts[n - 1].X, pts[n - 1].Y, pts[n - 1].X, plotY + plotH);
    area.CloseFigure();
    SolidBrush fill(Color(36, 16, 185, 129));
    g.FillPath(&fill, &area);
  }

  for (int i = 1; i < n; ++i) {
    int lvl = (int)(std::min(9.0, (values[i] / maxVal) * 9.0));
    Pen pen(UsageColorLevel(lvl), 2.4f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
    g.DrawLine(&pen, pts[i - 1], pts[i]);
  }

  for (int i = 0; i < n; ++i) {
    int lvl = (int)(std::min(9.0, (values[i] / std::max(maxVal, 0.01)) * 9.0));
    SolidBrush dot(UsageColorLevel(lvl));
    g.FillEllipse(&dot, RectF(pts[i].X - 3.5f, pts[i].Y - 3.5f, 7, 7));
    if (state) {
      ChartHoverPoint hp;
      hp.x = pts[i].X;
      hp.y = pts[i].Y;
      hp.value = values[i];
      hp.asPercent = asPercent;
      if (pointLabels && i < (int)pointLabels->size()) hp.xLabel = (*pointLabels)[i];
      if (stamps && i < (int)stamps->size()) hp.stamp = (*stamps)[i];
      else if (!hp.xLabel.empty()) hp.stamp = hp.xLabel;
      state->chartHits.push_back(std::move(hp));
    }
  }

  const int step = n > 16 ? 3 : (n > 10 ? 2 : 1);
  StringFormat fmt;
  fmt.SetAlignment(StringAlignmentCenter);
  fmt.SetLineAlignment(StringAlignmentNear);
  auto drawX = [&](int i) {
    wchar_t lbl[12];
    if (pointLabels && i < (int)pointLabels->size() && !(*pointLabels)[i].empty())
      wcsncpy_s(lbl, (*pointLabels)[i].c_str(), _TRUNCATE);
    else
      swprintf_s(lbl, L"%d", i + 1);
    g.DrawString(lbl, -1, &tiny, RectF(pts[i].X - 14, y + h - labelBand, 28, labelBand), &fmt, &muted);
  };
  for (int i = 0; i < n; i += step) drawX(i);
  if (n > 1 && (n - 1) % step != 0) drawX(n - 1);
}

static void DrawDailyLineChart(Graphics& g, REAL x, REAL y, REAL w, REAL h, const std::vector<DailyRecord>& days,
                               Font& tiny, SolidBrush& muted, AppState* state) {
  // Toujours la somme des tokens du jour (pas le % quota)
  std::vector<double> values;
  std::vector<std::wstring> labels;
  std::vector<std::wstring> stamps;
  values.reserve(days.size());
  labels.reserve(days.size());
  stamps.reserve(days.size());
  for (const auto& d : days) {
    values.push_back(d.totalTokens > 0 ? d.totalTokens : 0);
    wchar_t lbl[8] = {};
    wchar_t stamp[32] = {};
    if (d.date.size() >= 10) {
      lbl[0] = (wchar_t)d.date[8];
      lbl[1] = (wchar_t)d.date[9];
      swprintf_s(stamp, L"%c%c/%c%c/%c%c%c%c", d.date[8], d.date[9], d.date[5], d.date[6], d.date[0],
                 d.date[1], d.date[2], d.date[3]);
    }
    labels.push_back(lbl);
    stamps.push_back(stamp);
  }
  DrawLineSeriesChart(g, x, y, w, h, values, tiny, muted, &labels, false, state, &stamps);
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
    wchar_t lbl[8];
    wchar_t stamp[40];
    if (bucketMinutes >= 60) {
      swprintf_s(lbl, L"%02d", tm.tm_hour);
      swprintf_s(stamp, L"%02d/%02d/%04d  %02d:00", tm.tm_mday, tm.tm_mon + 1, tm.tm_year + 1900,
                 tm.tm_hour);
    } else {
      swprintf_s(lbl, L"%02d", tm.tm_min);
      swprintf_s(stamp, L"%02d/%02d/%04d  %02d:%02d", tm.tm_mday, tm.tm_mon + 1, tm.tm_year + 1900,
                 tm.tm_hour, tm.tm_min);
    }
    labels[i] = lbl;
    stamps[i] = stamp;
  }
  DrawLineSeriesChart(g, x, y, w, h, buckets, tiny, muted, &labels, false, state, &stamps);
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

REAL DrawGlobalOverview(Graphics& g, AppState& state, int w, int h, Font& tiny, Font& small,
                        Font& /*mono*/, Font& /*hero*/, SolidBrush& white, SolidBrush& muted,
                        SolidBrush& /*mint*/, SolidBrush& sky, SolidBrush& amber) {
  const StatsSummary& st = state.stats;
  const REAL margin = 14;
  const REAL innerW = (REAL)w - 2 * margin;
  const REAL top = 82;
  const REAL footerHint =
      (!state.expanded && state.viewMode == ViewMode::Overview) ? 36.0f : 22.0f;

  // Reserve 2 graphiques (minute + horaire) + metriques
  const REAL reservedBelow = 88 + 200 + footerHint;
  REAL ringSpace = (REAL)h - top - reservedBelow;
  if (ringSpace < 110) ringSpace = 110;
  REAL ringR = std::min({innerW * 0.30f, ringSpace * 0.46f, 88.0f});
  if (ringR < 54) ringR = 54;
  REAL ringThick = std::max(10.0f, ringR * 0.17f);

  const double pct = state.snapshot.usagePercent;
  const bool alert = state.snapshot.alertTriggered;
  const int warnFrom = state.alertThreshold > 0 ? state.alertThreshold : 80;

  const double total = state.snapshot.usagePercent;
  const double incl =
      state.snapshot.includedQuotaPercent >= 0 ? state.snapshot.includedQuotaPercent : total;
  const double add = state.snapshot.additionalPercent > 0 ? state.snapshot.additionalPercent : 0;

  const REAL ringCx = (REAL)w * 0.5f;
  const REAL ringCy = top + ringR + 2;
  DrawRing(g, ringCx, ringCy, ringR, ringThick, pct < 0 ? 0 : pct, alert, warnFrom);

  wchar_t line[160];
  wchar_t row[64];
  REAL rowY = ringCy + ringR + 12;
  SolidBrush rose(Color(255, 251, 113, 133));
  if (incl >= 0) {
    swprintf_s(row, incl >= 99.95 && add > 0 ? L"%.0f%%" : L"%.1f%%", incl);
    rowY = DrawMetricRow(g, margin, rowY, innerW, L"Quota global", row, tiny, muted, white);
  }
  if (add > 0) {
    swprintf_s(row, L"%.1f%%", add);
    rowY = DrawMetricRow(g, margin, rowY, innerW, L"Additionnel", row, tiny, muted, rose);
  } else if (incl >= 0) {
    rowY = DrawMetricRow(g, margin, rowY, innerW, L"Additionnel", L"0%", tiny, muted, sky);
  }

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

  DrawPill(g, RectF(margin, rowY + 2, innerW, 26), line, tiny, Color(32, 16, 185, 129),
           Color(60, 52, 211, 153), Color(255, 110, 231, 183));
  REAL bottom = rowY + 34;
  if (!state.snapshot.planName.empty()) {
    std::wstring plan(state.snapshot.planName.begin(), state.snapshot.planName.end());
    swprintf_s(line, L"Forfait %s", plan.c_str());
    g.DrawString(line, -1, &tiny, PointF(margin, bottom - 2), &sky);
    bottom += 16;
  }
  (void)amber;

  REAL chartTop = bottom + 4;
  REAL chartBudget = (REAL)h - chartTop - footerHint;
  if (chartBudget < 90) return bottom + 4;

  std::vector<double> perMinute = state.minuteTokenBuckets;
  if (perMinute.empty()) perMinute.assign(180, 0);
  AdaptiveRealtime rt = BuildAdaptiveRealtime(perMinute);

  std::vector<double> hourly = state.hourlyTokenBuckets;
  if (hourly.empty()) hourly.assign(24, 0);

  const int activeHours = CountActiveBuckets(hourly);
  const int hourBucket = (activeHours >= 8) ? 60 : 120;
  std::vector<double> hourSeries =
      (hourBucket == 60) ? hourly : MergeBuckets(hourly, 2);
  if (hourBucket == 60 && hourSeries.size() > 12)
    hourSeries = std::vector<double>(hourSeries.end() - 12, hourSeries.end());

  const REAL titleH = 16;
  const REAL gap = 10;
  const bool showHour = chartBudget >= 170;
  REAL minuteH = showHour ? std::max(72.0f, (chartBudget - titleH * 2 - gap) * 0.52f)
                          : std::max(90.0f, chartBudget - titleH - 4);
  REAL hourH = showHour ? std::max(64.0f, chartBudget - minuteH - titleH * 2 - gap) : 0;

  wchar_t rtTitle[80];
  if (rt.bucketMinutes <= 1)
    swprintf_s(rtTitle, L"Temps reel · tokens / min (%d min)", rt.windowMinutes);
  else
    swprintf_s(rtTitle, L"Temps reel · tokens / %d min (%d min)", rt.bucketMinutes, rt.windowMinutes);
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
    const wchar_t* title =
        hourBucket == 60 ? L"Tokens / heure (12 h)" : L"Tokens / 2 heures (24 h)";
    g.DrawString(title, -1, &small, PointF(margin, chartTop), &white);
    chartTop += titleH;
    DrawBucketLineChart(g, margin, chartTop, innerW, hourH, hourSeries, hourBucket, tiny, muted, &state);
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
    if (st.avgDailyTokens >= 1000000)
      swprintf_s(line, L"Moy. %.1f M tokens/j", st.avgDailyTokens / 1000000.0);
    else if (st.avgDailyTokens >= 1000)
      swprintf_s(line, L"Moy. %.1f k tokens/j", st.avgDailyTokens / 1000.0);
    else
      swprintf_s(line, L"Moy. %.0f tokens/j", st.avgDailyTokens);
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

  // 1) 14 jours toujours en premier — somme tokens
  if (!last14.empty()) {
    g.DrawString(L"Tokens, 14 derniers jours", -1, &small, PointF(margin, y), &white);
    y += titleH;
    DrawDailyLineChart(g, margin, y, innerW, chart14H, last14, tiny, muted, &state);
    y += chart14H + blockGap;
  }

  // 2) mois (30 j)
  if (chartMonthH > 0 && !month.empty()) {
    g.DrawString(L"Tokens, 30 derniers jours", -1, &small, PointF(margin, y), &white);
    y += titleH;
    DrawDailyLineChart(g, margin, y, innerW, chartMonthH, month, tiny, muted, &state);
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
  const int tabW = (windowW - 40) / 2;
  if (x < 10 || x >= 10 + tabW * 2) return -1;
  return (x - 10) / tabW;
}

int HitTestChartPoint(const AppState& state, int x, int y) {
  const float r2 = 11.0f * 11.0f;
  int best = -1;
  float bestD = r2;
  for (int i = 0; i < (int)state.chartHits.size(); ++i) {
    float dx = state.chartHits[i].x - (float)x;
    float dy = state.chartHits[i].y - (float)y;
    float d = dx * dx + dy * dy;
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

static void DrawChartPopover(Graphics& g, const ChartHoverPoint& hp, Font& tiny) {
  wchar_t val[40];
  FormatAxisValue(hp.value, hp.asPercent, val, 40);

  const std::wstring& when = !hp.stamp.empty() ? hp.stamp : hp.xLabel;
  wchar_t line1[64];
  wchar_t line2[48];
  if (!when.empty())
    wcsncpy_s(line1, when.c_str(), _TRUNCATE);
  else
    wcsncpy_s(line1, L"Point", _TRUNCATE);
  wcsncpy_s(line2, val, _TRUNCATE);

  RectF m1, m2;
  g.MeasureString(line1, -1, &tiny, PointF(0, 0), &m1);
  g.MeasureString(line2, -1, &tiny, PointF(0, 0), &m2);
  const REAL padX = 12;
  const REAL padY = 7;
  const REAL gap = 2;
  const REAL bw = std::max(m1.Width, m2.Width) + padX * 2;
  const REAL bh = m1.Height + m2.Height + gap + padY * 2;
  REAL bx = hp.x - bw / 2;
  REAL by = hp.y - bh - 14;
  if (bx < 8) bx = 8;
  if (by < 8) by = hp.y + 14;

  DrawRoundRect(g, RectF(bx, by, bw, bh), 8, Color(235, 15, 23, 36), Color(120, 52, 211, 153));
  SolidBrush stampBrush(Color(220, 148, 163, 184));
  SolidBrush valueBrush(Color(255, 236, 253, 245));
  StringFormat fmt;
  fmt.SetAlignment(StringAlignmentCenter);
  fmt.SetLineAlignment(StringAlignmentNear);
  g.DrawString(line1, -1, &tiny, RectF(bx, by + padY, bw, m1.Height + 2), &fmt, &stampBrush);
  g.DrawString(line2, -1, &tiny, RectF(bx, by + padY + m1.Height + gap, bw, m2.Height + 2), &fmt, &valueBrush);

  SolidBrush ring(Color(255, 52, 211, 153));
  g.FillEllipse(&ring, RectF(hp.x - 5.5f, hp.y - 5.5f, 11, 11));
  SolidBrush core(Color(255, 248, 250, 252));
  g.FillEllipse(&core, RectF(hp.x - 2.5f, hp.y - 2.5f, 5, 5));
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
    if (mail.size() > 34) mail = mail.substr(0, 32) + L"..";
    g.DrawString(mail.c_str(), -1, &tiny, PointF(14, 28), &muted);
  }

  const REAL tabY = 50.0f;
  const REAL tabW = (REAL)((w - 40) / 2);
  DrawTab(g, RectF(10, tabY, tabW - 6, 26), L"Global", state.viewMode == ViewMode::Overview);
  DrawTab(g, RectF(10 + tabW, tabY, tabW - 6, 26), L"Stats", state.viewMode == ViewMode::Statistics);

  wchar_t line[180];
  wchar_t a[40], b[40];
  const auto& models = state.snapshot.models;

  REAL overviewBottom = 0;
  if (state.viewMode == ViewMode::Overview) {
    overviewBottom =
        DrawGlobalOverview(g, state, w, h, tiny, small, mono, hero, white, muted, mint, sky, amber);
  } else {
    DrawStatsView(g, state, w, h, tiny, mono, small, white, muted, mint, sky, amber);
  }

  if (!state.statusError.empty() || !state.tokenOk) {
    std::wstring err = state.statusError.empty()
                           ? L"Token Cursor introuvable"
                           : std::wstring(state.statusError.begin(), state.statusError.end());
    if (err.size() > 32) err = err.substr(0, 30) + L"..";
    g.DrawString(err.c_str(), -1, &small, PointF(12, (REAL)h - 26), &danger);
  } else if (!state.expanded && state.viewMode == ViewMode::Overview) {
    g.DrawString(L"Double-clic pour le detail · stats dans l'onglet", -1, &tiny, PointF(14, (REAL)h - 38),
                 &muted);
  }

  // Modeles uniquement en vue etendue (sinon chevauche le graphique horaire)
  if (state.viewMode == ViewMode::Overview && state.expanded) {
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
        FormatTokens(m.tokens, a, 40);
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
    DrawChartPopover(g, state.chartHits[state.hoverHit], tiny);

  Graphics screen(hdc);
  screen.DrawImage(&buffer, 0, 0, w, h);
}
