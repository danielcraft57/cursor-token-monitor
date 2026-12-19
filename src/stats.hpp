#pragma once
#include "billing.hpp"
#include "history.hpp"
#include <string>
#include <vector>

struct StatsSummary {
  double avgDailyUsage = -1;
  double avgDailyTokens = -1;
  double projectedEndOfCycle = -1;
  int daysInCycle = 0;
  int daysRemaining = 0;
  int daysRecorded = 0;
  double trendPerDay = -1;
  double maxDayUsage = -1;
  double minDayUsage = -1;
  std::string busiestDay;
  std::vector<DailyRecord> last7Days;
  std::vector<DailyRecord> last30Days;
};

StatsSummary ComputeStats(const std::vector<DailyRecord>& records, const BillingSnapshot& current);
