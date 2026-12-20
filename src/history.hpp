#pragma once
#include "billing.hpp"
#include <ctime>
#include <string>
#include <vector>
#include <unordered_map>
#include <vector>

struct DailyRecord {
  std::string date;
  double usagePercent = -1;
  double autoPercent = -1;
  double apiPercent = -1;
  double totalTokens = -1;
  double totalSpend = -1; // dollars
  std::string topModel;
  int snapshotCount = 0;
};

struct DailyModelRow {
  std::string modelName;
  int tier = 0;
  double tokens = 0;
  double costCents = 0;
};

// Profil de debit 5 min calcule sur usage_ticks (~48 h), hors fenetre recente
struct AccountOverview {
  std::string email;
  std::string planName;
  double latestUsagePercent = -1;
  double latestTokens = -1;
  int snapshotDays = 0;
  bool isActive = false;
};

struct MultiAccountTokenSeries {
  std::vector<std::string> dates;
  std::vector<std::wstring> dayLabels;
  std::vector<std::string> accountEmails;
  std::vector<std::wstring> legendLabels;
  std::vector<std::vector<double>> tokenValuesByAccount; // [account][day]
  bool chartAsPercent = false;
  bool cumulative = false;
  bool weeklyBuckets = false;
};

struct DailyChartSeries {
  std::vector<double> values;
  std::vector<std::wstring> dayLabels;
  std::vector<std::wstring> stamps;
  bool asPercent = true;
};

struct BurnRateProfile {
  double median5 = -1;
  double p75_5 = -1;
  double p90_5 = -1;
  double p95_5 = -1;
  double medianPerMin = -1;
  int sampleWindows = 0; // fenetres 5 min dans l'historique
};

class HistoryStore {
public:
  static HistoryStore& Instance();

  void Init();
  void RecordSnapshot(const BillingSnapshot& snap, const std::string& email);
  void UpsertDailyFromApi(const DailyUsageDay& day, const std::string& email);
  void UpsertDailyBatch(const std::vector<DailyUsageDay>& days, const std::string& email);
  std::vector<DailyRecord> GetLastDays(int days, const std::string& email) const;
  std::vector<DailyRecord> GetCalendarDays(int days, const std::string& email) const;
  std::vector<DailyModelRow> GetTopModels(const std::string& email, int days = 14, int limit = 10) const;
  bool ExportCsv(const std::wstring& path, const std::string& email, int days = 90) const;
  int TotalDays(const std::string& email) const;
  bool NeedsHistorySync(const std::string& email, int minDays = 7) const;

  void RecordUsageTick(const std::string& email, double cumulativeTokens);
  std::vector<double> GetTokenBucketsFromTicks(const std::string& email, int windowMinutes,
                                               int bucketMinutes) const;
  std::vector<double> GetTokenBucketsFromTicksWindow(const std::string& email, std::time_t windowStartUnix,
                                                     int windowMinutes, int bucketMinutes) const;
  BurnRateProfile GetBurnRateProfile(const std::string& email, int lookbackHours = 48) const;
  std::vector<AccountOverview> ListAccountOverviews(const std::string& activeEmail) const;
  MultiAccountTokenSeries GetMultiAccountTokenSeries(int calendarDays,
                                                     const std::string& activeEmail,
                                                     int maxAccounts = 5) const;
  void ReconcileDailyTokensFromTicks(const std::string& email);
  DailyChartSeries BuildDailyChartSeries(const std::vector<DailyRecord>& days) const;

private:
  std::unordered_map<std::string, double> ComputeDailyTokensFromTicks(long long accountId) const;
  HistoryStore() = default;
  ~HistoryStore();
  HistoryStore(const HistoryStore&) = delete;
  HistoryStore& operator=(const HistoryStore&) = delete;

  bool Exec(const char* sql) const;
  long long EnsureAccount(const std::string& email);
  long long EnsureModel(const std::string& name, int tier);
  long long FindDailyUsageId(long long accountId, const std::string& date) const;
  long long UpsertDailyUsage(long long accountId, const std::string& date, double usagePct,
                             double autoPct, double apiPct, double tokens, double spendCents,
                             long long topModelId, bool updatePercents, bool updateTokens);

  struct sqlite3* db_ = nullptr;
  std::wstring dbPath_;
};
