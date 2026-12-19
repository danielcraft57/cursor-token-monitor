#include "stats.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>

namespace {

int ParseIsoDay(const std::string& iso) {
  if (iso.size() < 10) return -1;
  int y = 0, m = 0, d = 0;
  if (sscanf_s(iso.c_str(), "%d-%d-%d", &y, &m, &d) != 3) return -1;
  std::tm tm{};
  tm.tm_year = y - 1900;
  tm.tm_mon = m - 1;
  tm.tm_mday = d;
  tm.tm_hour = 12;
  std::time_t t = mktime(&tm);
  if (t == (std::time_t)-1) return -1;
  return (int)(t / 86400);
}

int TodayDay() {
  auto now = std::chrono::system_clock::now();
  std::time_t t = std::chrono::system_clock::to_time_t(now);
  return (int)(t / 86400);
}

} // namespace

StatsSummary ComputeStats(const std::vector<DailyRecord>& records, const BillingSnapshot& current) {
  StatsSummary s;
  s.daysRecorded = 0;
  for (const auto& r : records)
    if (r.totalTokens > 0 || r.usagePercent > 0) ++s.daysRecorded;

  if (records.empty()) return s;

  s.last30Days = records.size() > 30 ? std::vector<DailyRecord>(records.end() - 30, records.end()) : records;
  s.last7Days = records.size() > 7 ? std::vector<DailyRecord>(records.end() - 7, records.end()) : records;

  double sumTokens = 0;
  int tokenDays = 0;
  s.maxDayUsage = -1;
  s.minDayUsage = -1;

  for (const auto& r : records) {
    if (r.totalTokens > 0) {
      sumTokens += r.totalTokens;
      ++tokenDays;
      if (r.totalTokens > s.maxDayUsage) {
        s.maxDayUsage = r.totalTokens;
        s.busiestDay = r.date;
      }
      if (s.minDayUsage < 0 || r.totalTokens < s.minDayUsage) s.minDayUsage = r.totalTokens;
    }
  }

  if (tokenDays > 0) s.avgDailyTokens = sumTokens / tokenDays;

  // Tendance tokens / jour sur 7 derniers
  if (s.last7Days.size() >= 2) {
    double firstTok = s.last7Days.front().totalTokens;
    double lastTok = s.last7Days.back().totalTokens;
    int d0 = ParseIsoDay(s.last7Days.front().date);
    int d1 = ParseIsoDay(s.last7Days.back().date);
    if (d0 >= 0 && d1 > d0) s.trendPerDay = (lastTok - firstTok) / (d1 - d0);
  }

  if (current.usagePercent >= 0) s.avgDailyUsage = current.usagePercent;

  if (!current.billingCycleStart.empty() && !current.billingCycleEnd.empty()) {
    int startDay = ParseIsoDay(current.billingCycleStart);
    int endDay = ParseIsoDay(current.billingCycleEnd);
    int today = TodayDay();
    if (startDay >= 0 && endDay > startDay) {
      s.daysInCycle = endDay - startDay;
      s.daysRemaining = std::max(0, endDay - today);
      int elapsed = std::max(1, today - startDay);
      if (current.usagePercent >= 0 && elapsed > 0) {
        double rate = current.usagePercent / elapsed;
        s.projectedEndOfCycle = rate * s.daysInCycle;
        if (s.projectedEndOfCycle > 200) s.projectedEndOfCycle = 200;
      }
    }
  }

  return s;
}
