#include "billing.hpp"
#include <nlohmann/json.hpp>
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <sstream>
#include <cmath>

using json = nlohmann::json;

static std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return {};
  int size = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring out(size, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), size);
  return out;
}

static std::string NowIso() {
  auto now = std::chrono::system_clock::now();
  std::time_t t = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
#if defined(_WIN32)
  localtime_s(&tm, &t);
#else
  tm = *std::localtime(&t);
#endif
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d",
                tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
  return buf;
}

static bool HttpRequest(const std::wstring& host,
                 const std::wstring& path,
                 const std::wstring& method,
                 const std::wstring& extraHeaders,
                 const std::string& body,
                 std::string& outBody,
                 DWORD& status) {
  outBody.clear();
  status = 0;
  HINTERNET session = WinHttpOpen(L"CursorTokenMonitor/1.0",
                                  WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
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

  BOOL ok = WinHttpSendRequest(
      request, headers.c_str(), (DWORD)-1L,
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
  if (j[key].is_number()) return std::to_string(j[key].get<long long>());
  return {};
}

std::string MsEpochToDate(const std::string& ms) {
  if (ms.empty()) return {};
  try {
    long long v = std::stoll(ms);
    if (v > 1000000000000LL) v /= 1000; // ms -> s
    std::time_t t = (std::time_t)v;
    std::tm tm{};
    gmtime_s(&tm, &t);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    return buf;
  } catch (...) {
    return ms;
  }
}

std::string LowerPlan(std::string plan) {
  for (char& c : plan)
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
  return plan;
}

bool IsFreePlan(const std::string& planLower) {
  if (planLower.empty()) return false;
  if (planLower == "free" || planLower == "hobby") return true;
  return planLower.find("free") != std::string::npos;
}

bool IsPlusPlan(const std::string& planLower) {
  if (planLower.empty()) return false;
  if (planLower == "plus") return true;
  if (planLower.find("pro+") != std::string::npos || planLower.find("pro_plus") != std::string::npos)
    return false;
  return planLower.find("plus") != std::string::npos;
}

bool IsSingleUsagePoolPlan(const std::string& planLower) {
  return IsFreePlan(planLower) || IsPlusPlan(planLower);
}

bool QuotaLooksUnified(const BillingSnapshot& snap) {
  if (snap.apiPercentUsed != 0) return false;
  if (snap.autoPercentUsed < 0 || snap.totalPercentUsed < 0) return false;
  if (snap.totalPercentUsed <= snap.autoPercentUsed * 0.6) return true;
  return std::abs(snap.totalPercentUsed - snap.autoPercentUsed) <= 2.5;
}

void FinalizePercents(BillingSnapshot& snap) {
  const std::string plan = LowerPlan(snap.planName);
  snap.singleUsagePool =
      IsSingleUsagePoolPlan(plan) || (plan.empty() && QuotaLooksUnified(snap));

  if (snap.singleUsagePool) {
    const bool freeStyle = IsFreePlan(plan) || snap.alertThreshold >= 90 ||
                           (snap.autoPercentUsed >= 0 && snap.totalPercentUsed >= 0 &&
                            snap.totalPercentUsed <= snap.autoPercentUsed * 0.6);
    if (freeStyle) {
      if (snap.autoPercentUsed >= 0 && snap.apiPercentUsed >= 0) {
        snap.usagePercent = (snap.autoPercentUsed + snap.apiPercentUsed) / 2.0;
        snap.usagePercent *= 2.0;
      } else if (snap.autoPercentUsed >= 0) {
        snap.usagePercent = snap.autoPercentUsed;
      } else if (snap.totalPercentUsed >= 0) {
        snap.usagePercent = snap.totalPercentUsed * 2.0;
      }
    } else {
      if (snap.totalPercentUsed >= 0)
        snap.usagePercent = snap.totalPercentUsed;
      else if (snap.autoPercentUsed >= 0)
        snap.usagePercent = snap.autoPercentUsed;
    }
  } else if (snap.autoPercentUsed >= 0 && snap.apiPercentUsed >= 0) {
    snap.usagePercent = (snap.autoPercentUsed + snap.apiPercentUsed) / 2.0;
    if (snap.alertThreshold >= 90) snap.usagePercent *= 2.0;
  } else if (snap.autoPercentUsed >= 0) {
    snap.usagePercent = snap.autoPercentUsed;
  } else if (snap.apiPercentUsed >= 0) {
    snap.usagePercent = snap.apiPercentUsed;
  } else if (snap.totalPercentUsed >= 0) {
    snap.usagePercent = snap.totalPercentUsed;
  }

  if (snap.spendLimit > 0 && snap.includedSpend >= 0) {
    snap.premiumUsage = snap.includedSpend;
    snap.maxPremiumUsage = snap.spendLimit;
    snap.remaining = snap.spendLimit - snap.includedSpend;
    if (snap.remaining < 0) snap.remaining = 0;
  }

  if (snap.usagePercent >= 0) {
    if (snap.usagePercent > 125.0) snap.usagePercent = 125.0;
    snap.includedQuotaPercent = snap.usagePercent > 100.0 ? 100.0 : snap.usagePercent;
    snap.additionalPercent = snap.usagePercent > 100.0 ? snap.usagePercent - 100.0 : 0.0;
    snap.alertTriggered = snap.usagePercent >= snap.alertThreshold;
  }
}

BillingSnapshot ParsePeriodUsageJson(const std::string& periodJson, int alertThreshold,
                                     const std::string& planName) {
  BillingSnapshot snap;
  snap.fetchedAt = NowIso();
  snap.alertThreshold = alertThreshold;
  if (!planName.empty()) snap.planName = planName;
  if (periodJson.empty()) {
    snap.error = "Reponse period usage vide";
    return snap;
  }

  try {
    json root = json::parse(periodJson);
    snap.billingCycleStart = MsEpochToDate(StrOrEmpty(root, "billingCycleStart"));
    snap.billingCycleEnd = MsEpochToDate(StrOrEmpty(root, "billingCycleEnd"));
    snap.displayMessage = StrOrEmpty(root, "displayMessage");
    if (snap.displayMessage.empty())
      snap.displayMessage = StrOrEmpty(root, "autoModelSelectedDisplayMessage");

    if (root.contains("planUsage") && root["planUsage"].is_object()) {
      const json& p = root["planUsage"];
      snap.totalSpend = NumOrNeg(p, "totalSpend");
      snap.includedSpend = NumOrNeg(p, "includedSpend");
      snap.spendLimit = NumOrNeg(p, "limit");
      snap.autoPercentUsed = NumOrNeg(p, "autoPercentUsed");
      snap.apiPercentUsed = NumOrNeg(p, "apiPercentUsed");
      snap.totalPercentUsed = NumOrNeg(p, "totalPercentUsed");
    }

    // Les modeles detailles viennent de GetAggregatedUsageEvents (MergeAggregatedModels)

    FinalizePercents(snap);
  } catch (const std::exception& e) {
    snap.error = std::string("JSON period: ") + e.what();
  }
  return snap;
}

static std::string PrettyModelName(const std::string& raw) {
  if (raw == "default") return "auto";
  return raw;
}

static bool IsCursorTierModel(const std::string& name, int tier) {
  if (tier == 2) return true;
  if (tier == 1) return false;
  // heuristics fallback
  if (name == "default" || name == "auto") return true;
  if (name.rfind("cursor-", 0) == 0) return true;
  if (name.rfind("composer", 0) == 0) return true;
  if (name.rfind("grok", 0) == 0) return true;
  if (name.rfind("vega", 0) == 0) return true;
  return false;
}

static double TokenFieldsSum(const json& row) {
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

void MergeAggregatedModels(BillingSnapshot& snap, const std::string& aggregatedJson) {
  if (aggregatedJson.empty()) return;
  try {
    json root = json::parse(aggregatedJson);
    if (!root.contains("aggregations") || !root["aggregations"].is_array()) return;

    snap.models.clear();
    snap.cursorModels.clear();
    snap.otherModels.clear();

    double grand = 0;
    double totalCursorCost = 0;
    double totalOtherCost = 0;
    for (const auto& row : root["aggregations"]) {
      if (!row.is_object()) continue;
      ModelUsage m;
      m.name = PrettyModelName(StrOrEmpty(row, "modelIntent"));
      if (m.name.empty()) m.name = "unknown";
      m.tokens = TokenFieldsSum(row);
      m.costCents = NumOrNeg(row, "totalCents");
      if (m.costCents < 0) m.costCents = 0;
      m.tier = (int)NumOrNeg(row, "tier");
      if (m.tier < 0) m.tier = 0;
      if (m.tokens <= 0 && m.costCents <= 0) continue;
      grand += m.tokens;
      if (IsCursorTierModel(m.name, m.tier))
        totalCursorCost += m.costCents;
      else
        totalOtherCost += m.costCents;
      snap.models.push_back(m);
    }

    if (snap.singleUsagePool && snap.usagePercent >= 0) {
      const double totalCost = totalCursorCost + totalOtherCost;
      if (totalCost > 0) {
        snap.autoPercentUsed = snap.usagePercent * (totalCursorCost / totalCost);
        snap.apiPercentUsed = snap.usagePercent * (totalOtherCost / totalCost);
      }
    }

    snap.totalTokens = grand > 0 ? grand : NumOrNeg(root, "totalInputTokens");
    if (snap.totalTokens < 0) {
      // sum totals if present as strings/numbers
      double ti = NumOrNeg(root, "totalInputTokens");
      double to = NumOrNeg(root, "totalOutputTokens");
      double tw = NumOrNeg(root, "totalCacheWriteTokens");
      double tr = NumOrNeg(root, "totalCacheReadTokens");
      snap.totalTokens = 0;
      if (ti > 0) snap.totalTokens += ti;
      if (to > 0) snap.totalTokens += to;
      if (tw > 0) snap.totalTokens += tw;
      if (tr > 0) snap.totalTokens += tr;
      if (snap.totalTokens <= 0) snap.totalTokens = grand;
    }

    for (auto& m : snap.models) {
      if (snap.totalTokens > 0) m.percent = (m.tokens / snap.totalTokens) * 100.0;
      if (IsCursorTierModel(m.name, m.tier)) snap.cursorModels.push_back(m);
      else snap.otherModels.push_back(m);
    }

    auto byTokens = [](const ModelUsage& a, const ModelUsage& b) { return a.tokens > b.tokens; };
    std::sort(snap.models.begin(), snap.models.end(), byTokens);
    std::sort(snap.cursorModels.begin(), snap.cursorModels.end(), byTokens);
    std::sort(snap.otherModels.begin(), snap.otherModels.end(), byTokens);

    if (!snap.models.empty()) {
      snap.topModel = snap.models.front().name;
      snap.topModelTokens = snap.models.front().tokens;
    }
  } catch (...) {
  }
}

BillingSnapshot ParseBillingFromJson(const std::string& usageJson,
                                     const std::string& summaryJson,
                                     int alertThreshold) {
  BillingSnapshot snap;
  snap.fetchedAt = NowIso();
  snap.alertThreshold = alertThreshold;

  try {
    if (!usageJson.empty()) {
      json usage = json::parse(usageJson);
      if (usage.contains("gpt-4")) {
        snap.premiumUsage = NumOrNeg(usage["gpt-4"], "numRequestsTotal");
        snap.maxPremiumUsage = NumOrNeg(usage["gpt-4"], "maxRequestUsage");
      }
      if (usage.contains("gpt-3.5-turbo")) {
        snap.basicUsage = NumOrNeg(usage["gpt-3.5-turbo"], "numRequestsTotal");
      }
    }
  } catch (...) {
  }

  try {
    if (!summaryJson.empty()) {
      json summary = json::parse(summaryJson);
      // Nouveau format GetCurrentPeriodUsage
      if (summary.contains("planUsage")) {
        return ParsePeriodUsageJson(summaryJson, alertThreshold);
      }

      snap.billingCycleStart = StrOrEmpty(summary, "billingCycleStart");
      if (snap.billingCycleStart.empty()) snap.billingCycleStart = StrOrEmpty(summary, "billing_cycle_start");
      snap.billingCycleEnd = StrOrEmpty(summary, "billingCycleEnd");
      if (snap.billingCycleEnd.empty()) snap.billingCycleEnd = StrOrEmpty(summary, "billing_cycle_end");
      snap.planName = StrOrEmpty(summary, "membershipType");
      if (snap.planName.empty()) snap.planName = StrOrEmpty(summary, "planName");

      json individual = json::object();
      if (summary.contains("individualUsage") && summary["individualUsage"].is_object())
        individual = summary["individualUsage"];
      else if (summary.contains("usage") && summary["usage"].is_object())
        individual = summary["usage"];

      if (individual.contains("plan") && individual["plan"].is_object()) {
        double n = NumOrNeg(individual["plan"], "numRequests");
        if (n < 0) n = NumOrNeg(individual["plan"], "numRequestsTotal");
        double m = NumOrNeg(individual["plan"], "maxRequestUsage");
        if (m < 0) m = NumOrNeg(individual["plan"], "limit");
        if (n >= 0) snap.premiumUsage = n;
        if (m >= 0) snap.maxPremiumUsage = m;
      }

      for (auto it = individual.begin(); it != individual.end(); ++it) {
        if (!it.value().is_object()) continue;
        if (it.key() == "plan") continue;
        ModelUsage m;
        m.name = it.key();
        m.tokens = NumOrNeg(it.value(), "totalTokens");
        if (m.tokens < 0) m.tokens = NumOrNeg(it.value(), "numTokens");
        if (m.tokens < 0) m.tokens = NumOrNeg(it.value(), "tokens");
        if (m.tokens < 0) m.tokens = NumOrNeg(it.value(), "numRequestsTotal");
        if (m.tokens < 0) m.tokens = 0;
        m.percent = NumOrNeg(it.value(), "percent");
        if (m.percent < 0) m.percent = NumOrNeg(it.value(), "percentage");
        if (m.percent < 0) m.percent = 0;
        if (m.tokens > 0 || m.percent > 0) snap.models.push_back(m);
      }
      std::sort(snap.models.begin(), snap.models.end(),
                [](const ModelUsage& a, const ModelUsage& b) { return a.tokens > b.tokens; });
    }
  } catch (...) {
  }

  if (snap.premiumUsage >= 0 && snap.maxPremiumUsage > 0) {
    snap.usagePercent = (snap.premiumUsage / snap.maxPremiumUsage) * 100.0;
    if (snap.usagePercent > 125.0) snap.usagePercent = 125.0;
    snap.includedQuotaPercent = snap.usagePercent > 100.0 ? 100.0 : snap.usagePercent;
    snap.additionalPercent = snap.usagePercent > 100.0 ? snap.usagePercent - 100.0 : 0.0;
    snap.remaining = snap.maxPremiumUsage - snap.premiumUsage;
    if (snap.remaining < 0) snap.remaining = 0;
    snap.alertTriggered = snap.usagePercent >= alertThreshold;
  }

  if (usageJson.empty() && summaryJson.empty()) {
    snap.error = "Impossible de joindre les API Cursor";
  }
  return snap;
}

BillingSnapshot FetchBillingSnapshot(const std::string& token, int alertThreshold,
                                     const std::string& membershipHint) {
  BillingSnapshot empty;
  empty.fetchedAt = NowIso();
  empty.alertThreshold = alertThreshold;
  if (token.empty()) {
    empty.error = "Token vide";
    return empty;
  }

  std::wstring authHeader = L"Authorization: Bearer " + Utf8ToWide(token) +
                            L"\r\nConnect-Protocol-Version: 1\r\n";

  std::string periodBody;
  DWORD status = 0;
  // Endpoint reel du dashboard billing (tokens / % auto & API)
  bool ok = HttpRequest(
      L"api2.cursor.sh",
      L"/aiserver.v1.DashboardService/GetCurrentPeriodUsage",
      L"POST",
      authHeader,
      "{}",
      periodBody,
      status);

  if (ok && status == 200 && !periodBody.empty()) {
    auto snap = ParsePeriodUsageJson(periodBody, alertThreshold, membershipHint);
    if (!membershipHint.empty() && snap.planName.empty()) snap.planName = membershipHint;

    std::string aggBody;
    DWORD aggStatus = 0;
    if (HttpRequest(
            L"api2.cursor.sh",
            L"/aiserver.v1.DashboardService/GetAggregatedUsageEvents",
            L"POST",
            authHeader,
            "{}",
            aggBody,
            aggStatus) &&
        aggStatus == 200) {
      MergeAggregatedModels(snap, aggBody);
    }

    // Plan name
    std::string planBody;
    DWORD planStatus = 0;
    if (HttpRequest(L"api2.cursor.sh", L"/aiserver.v1.DashboardService/GetPlanInfo", L"POST",
                    authHeader, "{}", planBody, planStatus) &&
        planStatus == 200) {
      try {
        json plan = json::parse(planBody);
        if (plan.contains("planInfo") && plan["planInfo"].is_object()) {
          snap.planName = StrOrEmpty(plan["planInfo"], "planName");
        }
      } catch (...) {
      }
    }

    if (snap.error.empty() && snap.usagePercent < 0 && snap.autoPercentUsed < 0 && snap.models.empty()) {
      snap.error = "Period usage sans donnees exploitables";
    }
    return snap;
  }

  // Fallbacks historiques
  std::string usageBody;
  std::string summaryBody;
  HttpRequest(L"www.cursor.com", L"/api/usage", L"GET", authHeader, "", usageBody, status);
  HttpRequest(L"www.cursor.com", L"/api/usage-summary", L"GET", authHeader, "", summaryBody, status);

  auto snap = ParseBillingFromJson(usageBody, summaryBody, alertThreshold);
  if (periodBody.empty() && usageBody.empty() && summaryBody.empty()) {
    snap.error = "API Cursor inaccessible (HTTP " + std::to_string(status) + ")";
  } else if (snap.usagePercent < 0 && snap.premiumUsage < 0) {
    snap.error = "Period usage HTTP " + std::to_string(status);
  }
  return snap;
}
