#include "billing.hpp"
#include <nlohmann/json.hpp>
#include <windows.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <sstream>
#include <unordered_map>

using json = nlohmann::json;

void MergeBillingItemsPage(const std::string& jsonBody,
                           std::unordered_map<std::string, DailyUsageDay>& daysByDate);

static std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return {};
  int size = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring out(size, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), size);
  return out;
}

static bool HttpRequest(const std::wstring& host, const std::wstring& path, const std::wstring& method,
                 const std::wstring& extraHeaders, const std::string& body, std::string& outBody,
                 DWORD& status) {
  outBody.clear();
  status = 0;
  HINTERNET session = WinHttpOpen(L"CursorTokenMonitor/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) return false;
  HINTERNET connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
  if (!connect) {
    WinHttpCloseHandle(session);
    return false;
  }
  HINTERNET request = WinHttpOpenRequest(connect, method.c_str(), path.c_str(), nullptr,
                                         WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         WINHTTP_FLAG_SECURE);
  if (!request) {
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return false;
  }
  std::wstring headers = L"Accept: application/json\r\nUser-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64)\r\n";
  if (!body.empty()) headers += L"Content-Type: application/json\r\n";
  headers += extraHeaders;
  BOOL ok = WinHttpSendRequest(request, headers.c_str(), (DWORD)-1L,
                               body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(),
                               (DWORD)body.size(), (DWORD)body.size(), 0);
  if (ok) ok = WinHttpReceiveResponse(request, nullptr);
  if (ok) {
    DWORD statusSize = sizeof(status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(request, &avail) && avail > 0) {
      std::string chunk(avail, '\0');
      DWORD read = 0;
      if (!WinHttpReadData(request, chunk.data(), avail, &read)) break;
      chunk.resize(read);
      outBody += chunk;
      avail = 0;
    }
  }
  WinHttpCloseHandle(request);
  WinHttpCloseHandle(connect);
  WinHttpCloseHandle(session);
  return ok == TRUE;
}

std::string UrlEncode(const std::string& s) {
  std::ostringstream oss;
  oss << std::uppercase;
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
        c == '_' || c == '.' || c == '~')
      oss << (char)c;
    else
      oss << '%' << std::hex << (int)c << std::dec;
  }
  return oss.str();
}

std::string Base64UrlDecode(const std::string& in) {
  std::string b64 = in;
  for (char& c : b64) {
    if (c == '-') c = '+';
    else if (c == '_') c = '/';
  }
  while (b64.size() % 4) b64.push_back('=');
  DWORD outLen = 0;
  if (!CryptStringToBinaryA(b64.c_str(), (DWORD)b64.size(), CRYPT_STRING_BASE64, nullptr, &outLen, nullptr,
                            nullptr))
    return {};
  std::string out(outLen, '\0');
  if (!CryptStringToBinaryA(b64.c_str(), (DWORD)b64.size(), CRYPT_STRING_BASE64, (BYTE*)out.data(), &outLen,
                            nullptr, nullptr))
    return {};
  out.resize(outLen);
  return out;
}

std::string JwtSubClaim(const std::string& jwt) {
  auto dot1 = jwt.find('.');
  if (dot1 == std::string::npos) return {};
  auto dot2 = jwt.find('.', dot1 + 1);
  if (dot2 == std::string::npos) return {};
  std::string payload = Base64UrlDecode(jwt.substr(dot1 + 1, dot2 - dot1 - 1));
  if (payload.empty()) return {};
  try {
    json p = json::parse(payload);
    if (p.contains("sub") && p["sub"].is_string()) return p["sub"].get<std::string>();
  } catch (...) {
  }
  return {};
}

double MeterVal(const json& usage, const char* key) {
  if (!usage.is_object() || !usage.contains(key)) return 0;
  const auto& v = usage[key];
  if (v.is_number()) return v.get<double>() > 0 ? v.get<double>() : 0;
  if (v.is_string()) {
    try {
      double d = std::stod(v.get<std::string>());
      return d > 0 ? d : 0;
    } catch (...) {
    }
  }
  return 0;
}

std::string EventLocalDate(const std::string& iso) {
  if (iso.size() < 19) return {};
  int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
  if (sscanf_s(iso.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &se) < 3) return {};
  std::tm tmUtc{};
  tmUtc.tm_year = y - 1900;
  tmUtc.tm_mon = mo - 1;
  tmUtc.tm_mday = d;
  tmUtc.tm_hour = h;
  tmUtc.tm_min = mi;
  tmUtc.tm_sec = se;
  std::time_t t = _mkgmtime(&tmUtc);
  if (t == (std::time_t)-1) return {};
  std::tm tmLocal{};
  localtime_s(&tmLocal, &t);
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tmLocal.tm_year + 1900, tmLocal.tm_mon + 1,
                tmLocal.tm_mday);
  return buf;
}

std::string PrettyModel(const std::string& raw) {
  return raw == "default" ? "auto" : raw;
}

int CountTokenDays(const std::vector<DailyUsageDay>& days) {
  int n = 0;
  for (const auto& d : days)
    if (d.totalTokens > 0) ++n;
  return n;
}

std::string DateOffset(int daysBack) {
  auto now = std::chrono::system_clock::now();
  auto t = std::chrono::system_clock::to_time_t(now - std::chrono::hours(24 * daysBack));
  std::tm tm{};
  localtime_s(&tm, &t);
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
  return buf;
}

bool DayBoundsMs(const std::string& ymd, long long& startMs, long long& endMs) {
  if (ymd.size() < 10) return false;
  int y = 0, m = 0, d = 0;
  if (sscanf_s(ymd.c_str(), "%d-%d-%d", &y, &m, &d) != 3) return false;
  std::tm tm{};
  tm.tm_year = y - 1900;
  tm.tm_mon = m - 1;
  tm.tm_mday = d;
  tm.tm_hour = 0;
  tm.tm_min = 0;
  tm.tm_sec = 0;
  std::time_t t0 = mktime(&tm);
  if (t0 == (std::time_t)-1) return false;
  startMs = (long long)t0 * 1000LL;
  endMs = startMs + 86400000LL - 1;
  return true;
}

static double NumOrNeg(const json& j, const char* key) {
  if (!j.contains(key) || j[key].is_null()) return -1;
  if (j[key].is_number()) return j[key].get<double>();
  if (j[key].is_string()) {
    try {
      return std::stod(j[key].get<std::string>());
    } catch (...) {
      return -1;
    }
  }
  return -1;
}

static std::string StrOrEmpty(const json& j, const char* key) {
  if (!j.contains(key) || j[key].is_null()) return {};
  if (j[key].is_string()) return j[key].get<std::string>();
  return {};
}

double TokenFieldsSum(const json& row) {
  double in = NumOrNeg(row, "inputTokens");
  double out = NumOrNeg(row, "outputTokens");
  double cw = NumOrNeg(row, "cacheWriteTokens");
  double cr = NumOrNeg(row, "cacheReadTokens");
  double total = 0;
  if (in > 0) total += in;
  if (out > 0) total += out;
  if (cw > 0) total += cw;
  if (cr > 0) total += cr;
  return total;
}

DailyUsageDay ParseDayAggregation(const std::string& date, const std::string& jsonBody) {
  DailyUsageDay day;
  day.date = date;
  if (jsonBody.empty()) return day;
  try {
    json root = json::parse(jsonBody);
    if (!root.contains("aggregations") || !root["aggregations"].is_array()) return day;
    double bestTokens = -1;
    for (const auto& row : root["aggregations"]) {
      if (!row.is_object()) continue;
      double tok = TokenFieldsSum(row);
      double cents = NumOrNeg(row, "totalCents");
      if (cents < 0) cents = 0;
      if (tok <= 0 && cents <= 0) continue;
      day.totalTokens += tok > 0 ? tok : 0;
      day.totalCents += cents;
      std::string name = PrettyModel(StrOrEmpty(row, "modelIntent"));
      if (tok > bestTokens) {
        bestTokens = tok;
        day.topModel = name;
      }
    }
  } catch (...) {
  }
  return day;
}

int FetchDashboardUserId(const std::string& token) {
  std::wstring authHeader = L"Authorization: Bearer " + Utf8ToWide(token) +
                            L"\r\nConnect-Protocol-Version: 1\r\n";
  std::string body;
  DWORD status = 0;
  if (!HttpRequest(L"api2.cursor.sh", L"/aiserver.v1.DashboardService/GetMe", L"POST", authHeader, "{}", body,
                   status) ||
      status != 200)
    return 0;
  try {
    json root = json::parse(body);
    double id = NumOrNeg(root, "userId");
    if (id > 0 && id < 2147483647.0) return (int)id;
  } catch (...) {
  }
  return 0;
}

std::vector<DailyUsageDay> FetchDailyUsageFromBillingItems(const std::string& token, int days) {
  std::vector<DailyUsageDay> out;
  std::string sub = JwtSubClaim(token);
  if (sub.empty()) return out;

  auto now = std::chrono::system_clock::now();
  auto endT = std::chrono::system_clock::to_time_t(now + std::chrono::hours(24));
  auto startT =
      std::chrono::system_clock::to_time_t(now - std::chrono::hours(24 * std::max(1, days)));
  std::tm tmStart{}, tmEnd{};
  gmtime_s(&tmStart, &startT);
  gmtime_s(&tmEnd, &endT);
  char isoStart[32], isoEnd[32];
  std::snprintf(isoStart, sizeof(isoStart), "%04d-%02d-%02dT%02d:%02d:%02dZ", tmStart.tm_year + 1900,
                tmStart.tm_mon + 1, tmStart.tm_mday, 0, 0, 0);
  std::snprintf(isoEnd, sizeof(isoEnd), "%04d-%02d-%02dT%02d:%02d:%02dZ", tmEnd.tm_year + 1900,
                tmEnd.tm_mon + 1, tmEnd.tm_mday, 23, 59, 59);

  std::string cookie = "WorkosCursorSessionToken=" + sub + "%3A%3A" + token;
  std::wstring extra = L"Cookie: " + Utf8ToWide(cookie) +
                       L"\r\nOrigin: https://cursor.com\r\nReferer: https://cursor.com/dashboard?tab=usage\r\n";

  std::unordered_map<std::string, DailyUsageDay> byDate;
  std::string cursor;
  for (int page = 0; page < 200; ++page) {
    std::string path = "/api/dashboard/v2/query-billing-items?scope=user&pageSize=500&startTime=" +
                       UrlEncode(isoStart) + "&endTime=" + UrlEncode(isoEnd);
    if (!cursor.empty()) path += "&cursor=" + UrlEncode(cursor);

    std::string resp;
    DWORD status = 0;
    if (!HttpRequest(L"cursor.com", Utf8ToWide(path), L"GET", extra, "", resp, status) || status != 200 ||
        resp.empty())
      break;

    MergeBillingItemsPage(resp, byDate);

    bool hasMore = false;
    cursor.clear();
    try {
      json root = json::parse(resp);
      if (root.contains("pagination") && root["pagination"].is_object()) {
        hasMore = root["pagination"].value("hasMore", false);
        cursor = StrOrEmpty(root["pagination"], "nextCursor");
      }
    } catch (...) {
      break;
    }
    if (!hasMore || cursor.empty()) break;
  }

  if (byDate.empty()) return out;
  for (int i = days - 1; i >= 0; --i) {
    std::string date = DateOffset(i);
    auto it = byDate.find(date);
    if (it != byDate.end())
      out.push_back(it->second);
    else {
      DailyUsageDay empty;
      empty.date = date;
      out.push_back(empty);
    }
  }
  return out;
}

std::vector<DailyUsageDay> FetchDailyUsageLegacyRpc(const std::string& token, int days, int userId) {
  std::vector<DailyUsageDay> out;
  std::wstring authHeader = L"Authorization: Bearer " + Utf8ToWide(token) +
                            L"\r\nConnect-Protocol-Version: 1\r\n";
  for (int i = days - 1; i >= 0; --i) {
    std::string date = DateOffset(i);
    long long startMs = 0, endMs = 0;
    if (!DayBoundsMs(date, startMs, endMs)) continue;
    char body[192];
  std::snprintf(body, sizeof(body),
                "{\"teamId\":0,\"userId\":%d,\"startDate\":%lld,\"endDate\":%lld}", userId, startMs,
                endMs);
    if (userId <= 0)
      std::snprintf(body, sizeof(body), "{\"teamId\":0,\"startDate\":%lld,\"endDate\":%lld}", startMs,
                    endMs);

    std::string resp;
    DWORD status = 0;
    bool ok = HttpRequest(L"api2.cursor.sh",
                          L"/aiserver.v1.DashboardService/GetAggregatedUsageEvents", L"POST", authHeader,
                          body, resp, status);
    if (!ok || status != 200 || resp.empty()) {
      std::wstring extra = authHeader + L"Origin: https://cursor.com\r\nReferer: https://cursor.com/dashboard\r\n";
      HttpRequest(L"cursor.com", L"/api/dashboard/get-aggregated-usage-events", L"POST", extra, body,
                  resp, status);
    }
    out.push_back(ParseDayAggregation(date, status == 200 ? resp : std::string{}));
  }
  return out;
}

static double BillingItemTokens(const json& item) {
  double tokens = 0;
  if (item.contains("totalTokens")) {
    if (item["totalTokens"].is_string()) {
      try {
        tokens = std::stod(item["totalTokens"].get<std::string>());
      } catch (...) {
      }
    } else if (item["totalTokens"].is_number())
      tokens = item["totalTokens"].get<double>();
  }
  if (tokens <= 0 && item.contains("usage") && item["usage"].is_object()) {
    const auto& u = item["usage"];
    tokens = MeterVal(u, "prompt-text-tokens") + MeterVal(u, "cached-prompt-text-tokens") +
             MeterVal(u, "cache-write-text-tokens") + MeterVal(u, "completion-text-tokens");
  }
  return tokens > 0 ? tokens : 0;
}

static std::time_t EventUnixLocal(const std::string& iso) {
  if (iso.size() < 19) return 0;
  int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
  if (sscanf_s(iso.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &se) < 6) return 0;
  std::tm tm{};
  tm.tm_year = y - 1900;
  tm.tm_mon = mo - 1;
  tm.tm_mday = d;
  tm.tm_hour = h;
  tm.tm_min = mi;
  tm.tm_sec = se;
  tm.tm_isdst = -1;
  // UTC explicite (Z / +00:00) -> _mkgmtime ; sinon heure locale
  const bool utc = iso.find('Z') != std::string::npos || iso.find("+00:00") != std::string::npos ||
                   iso.find("+0000") != std::string::npos;
  std::time_t t = utc ? _mkgmtime(&tm) : mktime(&tm);
  return t == (std::time_t)-1 ? 0 : t;
}

static void MergeBillingPageToBuckets(const std::string& jsonBody, std::vector<double>& buckets,
                                      std::time_t windowStart, int bucketMinutes) {
  if (jsonBody.empty() || buckets.empty() || bucketMinutes <= 0) return;
  const int bucketSec = bucketMinutes * 60;
  const int n = (int)buckets.size();
  try {
    json root = json::parse(jsonBody);
    if (!root.contains("data") || !root["data"].is_array()) return;
    for (const auto& item : root["data"]) {
      if (!item.is_object()) continue;
      std::string when = StrOrEmpty(item, "eventTime");
      if (when.empty()) when = StrOrEmpty(item, "timestamp");
      std::time_t t = EventUnixLocal(when);
      if (t < windowStart) continue;
      double tokens = BillingItemTokens(item);
      if (tokens <= 0) continue;
      int idx = (int)((t - windowStart) / bucketSec);
      if (idx < 0 || idx >= n) continue;
      buckets[idx] += tokens;
    }
  } catch (...) {
  }
}

std::vector<double> FetchTokenTimeBuckets(const std::string& token, int windowMinutes, int bucketMinutes) {
  if (token.empty() || windowMinutes <= 0 || bucketMinutes <= 0 || windowMinutes % bucketMinutes != 0)
    return {};
  const int bucketCount = windowMinutes / bucketMinutes;
  std::vector<double> buckets(bucketCount, 0);

  std::string sub = JwtSubClaim(token);
  if (sub.empty()) return buckets;

  auto nowClock = std::chrono::system_clock::now();
  std::time_t now = std::chrono::system_clock::to_time_t(nowClock);
  std::time_t windowStart = now - (std::time_t)windowMinutes * 60;
  // Meme convention que le sync journalier : bornes UTC + suffixe Z (sinon l'API renvoie vide)
  auto endT = std::chrono::system_clock::to_time_t(nowClock + std::chrono::hours(1));
  auto startT = std::chrono::system_clock::to_time_t(nowClock - std::chrono::hours(
                    std::max(1, (windowMinutes + 59) / 60)));
  std::tm tmStart{}, tmEnd{};
  gmtime_s(&tmStart, &startT);
  gmtime_s(&tmEnd, &endT);
  char isoStart[32], isoEnd[32];
  std::snprintf(isoStart, sizeof(isoStart), "%04d-%02d-%02dT%02d:%02d:%02dZ", tmStart.tm_year + 1900,
                tmStart.tm_mon + 1, tmStart.tm_mday, tmStart.tm_hour, tmStart.tm_min, tmStart.tm_sec);
  std::snprintf(isoEnd, sizeof(isoEnd), "%04d-%02d-%02dT%02d:%02d:%02dZ", tmEnd.tm_year + 1900,
                tmEnd.tm_mon + 1, tmEnd.tm_mday, tmEnd.tm_hour, tmEnd.tm_min, tmEnd.tm_sec);
  (void)windowStart;

  std::string cookie = "WorkosCursorSessionToken=" + sub + "%3A%3A" + token;
  std::wstring extra = L"Cookie: " + Utf8ToWide(cookie) +
                       L"\r\nOrigin: https://cursor.com\r\nReferer: https://cursor.com/dashboard?tab=usage\r\n";

  std::string cursor;
  for (int page = 0; page < 80; ++page) {
    std::string path = "/api/dashboard/v2/query-billing-items?scope=user&pageSize=500&startTime=" +
                       UrlEncode(isoStart) + "&endTime=" + UrlEncode(isoEnd);
    if (!cursor.empty()) path += "&cursor=" + UrlEncode(cursor);

    std::string resp;
    DWORD status = 0;
    if (!HttpRequest(L"cursor.com", Utf8ToWide(path), L"GET", extra, "", resp, status) || status != 200 ||
        resp.empty())
      break;

    MergeBillingPageToBuckets(resp, buckets, now - (std::time_t)windowMinutes * 60, bucketMinutes);

    bool hasMore = false;
    cursor.clear();
    try {
      json root = json::parse(resp);
      if (root.contains("pagination") && root["pagination"].is_object()) {
        hasMore = root["pagination"].value("hasMore", false);
        cursor = StrOrEmpty(root["pagination"], "nextCursor");
      }
    } catch (...) {
      break;
    }
    if (!hasMore || cursor.empty()) break;
  }
  return buckets;
}

void MergeBillingItemsPage(const std::string& jsonBody,
                           std::unordered_map<std::string, DailyUsageDay>& daysByDate) {
  if (jsonBody.empty()) return;
  try {
    json root = json::parse(jsonBody);
    if (!root.contains("data") || !root["data"].is_array()) return;
    for (const auto& item : root["data"]) {
      if (!item.is_object()) continue;
      std::string date = EventLocalDate(StrOrEmpty(item, "eventTime"));
      if (date.empty()) continue;

      double tokens = BillingItemTokens(item);
      if (tokens <= 0) continue;

      DailyUsageDay& day = daysByDate[date];
      if (day.date.empty()) day.date = date;
      day.totalTokens += tokens;

      std::string model;
      if (item.contains("displayExtras") && item["displayExtras"].is_object())
        model = PrettyModel(StrOrEmpty(item["displayExtras"], "model"));
      if (!model.empty()) day.topModel = model;
    }
  } catch (...) {
  }
}

std::vector<DailyUsageDay> FetchDailyUsageHistory(const std::string& token, int days) {
  if (token.empty() || days <= 0) return {};
  if (days > 30) days = 30;

  auto billing = FetchDailyUsageFromBillingItems(token, days);
  if (CountTokenDays(billing) >= 2) return billing;

  int userId = FetchDashboardUserId(token);
  auto legacy = FetchDailyUsageLegacyRpc(token, days, userId);
  if (CountTokenDays(legacy) > CountTokenDays(billing)) return legacy;
  return CountTokenDays(billing) > 0 ? billing : legacy;
}