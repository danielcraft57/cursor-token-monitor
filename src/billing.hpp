#pragma once
#include <string>
#include <vector>

struct ModelUsage {
  std::string name;
  double tokens = 0;
  double percent = 0;
  double costCents = 0;
  int tier = 0; // 2 = cursor models, 1 = other
};

enum class ViewMode {
  Overview = 0,
  CursorModels = 1,
  OtherModels = 2,
};

struct BillingSnapshot {
  std::string fetchedAt;
  double includedSpend = -1;
  double totalSpend = -1;
  double spendLimit = -1;
  double autoPercentUsed = -1;
  double apiPercentUsed = -1;
  double totalPercentUsed = -1;
  double premiumUsage = -1;
  double maxPremiumUsage = -1;
  double basicUsage = -1;
  double usagePercent = -1;
  double remaining = -1;
  double totalTokens = -1;
  std::string billingCycleStart;
  std::string billingCycleEnd;
  std::string planName;
  std::string displayMessage;
  std::string topModel;
  double topModelTokens = -1;
  std::vector<ModelUsage> models;       // all, sorted by tokens desc
  std::vector<ModelUsage> cursorModels;
  std::vector<ModelUsage> otherModels;
  bool alertTriggered = false;
  int alertThreshold = 80;
  std::string error;
};

BillingSnapshot FetchBillingSnapshot(const std::string& token, int alertThreshold = 80);
BillingSnapshot ParsePeriodUsageJson(const std::string& periodJson, int alertThreshold = 80);
void MergeAggregatedModels(BillingSnapshot& snap, const std::string& aggregatedJson);
BillingSnapshot ParseBillingFromJson(const std::string& usageJson,
                                     const std::string& summaryJson,
                                     int alertThreshold = 80);
