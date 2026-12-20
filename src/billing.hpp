#pragma once
#include <string>
#include <unordered_map>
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
  Statistics = 1,
  Accounts = 2,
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
  // Partie incluse (0-100) et depassement au-dela du forfait
  double includedQuotaPercent = -1;
  double additionalPercent = -1;
  double remaining = -1;
  double totalTokens = -1;
  std::string billingCycleStart;
  std::string billingCycleEnd;
  std::string planName;
  std::string displayMessage;
  std::string topModel;
  double topModelTokens = -1;
  std::vector<ModelUsage> models; // all, sorted by tokens desc
  std::vector<ModelUsage> cursorModels;
  std::vector<ModelUsage> otherModels;
  bool alertTriggered = false;
  int alertThreshold = 75;
  // Free / Plus : un seul plafond (pas de jauge API distincte cote Cursor)
  bool singleUsagePool = false;
  std::vector<double> hourlyTokenBuckets;
  std::vector<double> minuteTokenBuckets;
  std::vector<double> quarterHourTokenBuckets; // 12 h, pas 15 min
  std::string error;
};

struct DailyModelUsage {
  std::string name;
  int tier = 0;
  double tokens = 0;
  double costCents = 0;
};

struct DailyUsageDay {
  std::string date; // YYYY-MM-DD
  double totalTokens = 0;
  double totalCents = 0;
  std::string topModel;
  std::vector<DailyModelUsage> models;
};

BillingSnapshot FetchBillingSnapshot(const std::string& token,
                                     int alertThreshold = 75,
                                     const std::string& membershipHint = {});
std::vector<DailyUsageDay> FetchDailyUsageHistory(const std::string& token, int days = 14);
// Buckets de consommation (tokens) sur une fenetre glissante — bucketMinutes doit diviser windowMinutes.
std::vector<double> FetchTokenTimeBuckets(const std::string& token, int windowMinutes, int bucketMinutes);
void MergeBillingItemsPage(const std::string& jsonBody,
                           std::unordered_map<std::string, DailyUsageDay>& daysByDate);
BillingSnapshot ParsePeriodUsageJson(const std::string& periodJson,
                                     int alertThreshold = 75,
                                     const std::string& planName = {});
void MergeAggregatedModels(BillingSnapshot& snap, const std::string& aggregatedJson);
BillingSnapshot ParseBillingFromJson(const std::string& usageJson,
                                     const std::string& summaryJson,
                                     int alertThreshold = 75);