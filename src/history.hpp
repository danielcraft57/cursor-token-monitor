#pragma once
#include "billing.hpp"
#include <string>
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

private:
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
