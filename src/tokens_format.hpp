#pragma once
#include <cmath>
#include <cstdio>
#include <cwchar>

// Volumes LLM : pas d'unite SI ; usage courant k tok / M tok (cf. billing APIs).

inline void FormatTokNumber(double tokens, wchar_t* buf, size_t n) {
  if (tokens < 0) {
    wcsncpy_s(buf, n, L"-", _TRUNCATE);
    return;
  }
  if (tokens >= 1000000.0)
    swprintf_s(buf, n, L"%.1f M", tokens / 1000000.0);
  else if (tokens >= 10000.0)
    swprintf_s(buf, n, L"%.0f k", tokens / 1000.0);
  else if (tokens >= 1000.0)
    swprintf_s(buf, n, L"%.1f k", tokens / 1000.0);
  else
    swprintf_s(buf, n, L"%.0f", tokens);
}

inline void FormatTokCompact(double tokens, wchar_t* buf, size_t n, bool dashIfZero = false) {
  if (tokens < 0 || (dashIfZero && tokens == 0)) {
    wcsncpy_s(buf, n, L"-", _TRUNCATE);
    return;
  }
  wchar_t num[24];
  FormatTokNumber(tokens, num, 24);
  swprintf_s(buf, n, L"%s tok", num);
}

inline void FormatTokAxisTick(double v, wchar_t* buf, size_t n) {
  if (v < 0) {
    wcsncpy_s(buf, n, L"-", _TRUNCATE);
    return;
  }
  if (v >= 10000000.0)
    swprintf_s(buf, n, L"%.0fM", v / 1000000.0);
  else if (v >= 1000000.0)
    swprintf_s(buf, n, L"%.1fM", v / 1000000.0);
  else if (v >= 10000.0)
    swprintf_s(buf, n, L"%.0fk", v / 1000.0);
  else if (v >= 1000.0)
    swprintf_s(buf, n, L"%.1fk", v / 1000.0);
  else
    swprintf_s(buf, n, L"%.0f", v);
}

inline void FormatTokPerDay(double tokensPerDay, wchar_t* buf, size_t n) {
  wchar_t inner[32];
  FormatTokCompact(tokensPerDay, inner, 32);
  swprintf_s(buf, n, L"Moy. %s/j", inner);
}

inline double NiceTokAxisMax(double peak) {
  if (peak < 1.0) return 1.0;
  const double padded = peak * 1.06;
  const double mag = std::pow(10.0, std::floor(std::log10(padded)));
  const double f = padded / mag;
  double nice = 10.0;
  if (f <= 1.0)
    nice = 1.0;
  else if (f <= 1.5)
    nice = 1.5;
  else if (f <= 2.0)
    nice = 2.0;
  else if (f <= 2.5)
    nice = 2.5;
  else if (f <= 5.0)
    nice = 5.0;
  return nice * mag;
}