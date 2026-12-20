#include "history.hpp"
#include <sqlite3.h>
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace {

std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
  if (a.empty()) return b;
  if (a.back() == L'\\' || a.back() == L'/') return a + b;
  return a + L"\\" + b;
}

std::string WideToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  int size = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string out(size, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), out.data(), size, nullptr, nullptr);
  return out;
}

std::string TodayDate() {
  auto now = std::chrono::system_clock::now();
  std::time_t t = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
  localtime_s(&tm, &t);
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
  return buf;
}

std::string NowIsoLocal() {
  auto now = std::chrono::system_clock::now();
  std::time_t t = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
  localtime_s(&tm, &t);
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1,
                tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
  return buf;
}

} // namespace

HistoryStore& HistoryStore::Instance() {
  static HistoryStore inst;
  return inst;
}

HistoryStore::~HistoryStore() {
  if (db_) {
    sqlite3_close(db_);
    db_ = nullptr;
  }
}

bool HistoryStore::Exec(const char* sql) const {
  if (!db_ || !sql) return false;
  char* err = nullptr;
  int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &err);
  if (err) sqlite3_free(err);
  return rc == SQLITE_OK;
}

void HistoryStore::Init() {
  if (db_) return;

  wchar_t appData[MAX_PATH]{};
  if (!SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) return;

  std::wstring dir = JoinPath(appData, L"CursorTokenMonitor");
  CreateDirectoryW(dir.c_str(), nullptr);
  // Nouveau fichier v2 (schema normalise) — l'ancien history.db plat est ignore
  dbPath_ = JoinPath(dir, L"usage.db");

  std::string pathUtf8 = WideToUtf8(dbPath_);
  if (sqlite3_open(pathUtf8.c_str(), &db_) != SQLITE_OK) {
    if (db_) sqlite3_close(db_);
    db_ = nullptr;
    return;
  }

  Exec("PRAGMA foreign_keys = ON;");
  Exec("PRAGMA journal_mode = WAL;");

  const char* schema = R"(
    CREATE TABLE IF NOT EXISTS accounts (
      id INTEGER PRIMARY KEY AUTOINCREMENT,
      email TEXT NOT NULL UNIQUE COLLATE NOCASE,
      membership_type TEXT,
      plan_name TEXT,
      created_at TEXT NOT NULL,
      updated_at TEXT NOT NULL
    );

    CREATE TABLE IF NOT EXISTS models (
      id INTEGER PRIMARY KEY AUTOINCREMENT,
      name TEXT NOT NULL UNIQUE COLLATE NOCASE,
      tier INTEGER NOT NULL DEFAULT 0 CHECK(tier IN (0, 1, 2)),
      created_at TEXT NOT NULL
    );

    CREATE TABLE IF NOT EXISTS billing_cycles (
      id INTEGER PRIMARY KEY AUTOINCREMENT,
      account_id INTEGER NOT NULL,
      start_date TEXT NOT NULL,
      end_date TEXT NOT NULL,
      UNIQUE(account_id, start_date, end_date),
      FOREIGN KEY (account_id) REFERENCES accounts(id) ON DELETE CASCADE
    );

    CREATE TABLE IF NOT EXISTS daily_usage (
      id INTEGER PRIMARY KEY AUTOINCREMENT,
      account_id INTEGER NOT NULL,
      usage_date TEXT NOT NULL,
      usage_percent REAL,
      auto_percent REAL,
      api_percent REAL,
      total_tokens REAL NOT NULL DEFAULT 0,
      total_spend_cents REAL NOT NULL DEFAULT 0,
      top_model_id INTEGER,
      snapshot_count INTEGER NOT NULL DEFAULT 0,
      fetched_at TEXT NOT NULL,
      UNIQUE(account_id, usage_date),
      FOREIGN KEY (account_id) REFERENCES accounts(id) ON DELETE CASCADE,
      FOREIGN KEY (top_model_id) REFERENCES models(id) ON DELETE SET NULL
    );

    CREATE TABLE IF NOT EXISTS usage_ticks (
      id INTEGER PRIMARY KEY AUTOINCREMENT,
      account_id INTEGER NOT NULL,
      recorded_unix INTEGER NOT NULL,
      total_tokens REAL NOT NULL,
      FOREIGN KEY (account_id) REFERENCES accounts(id) ON DELETE CASCADE
    );
    CREATE INDEX IF NOT EXISTS idx_usage_ticks_account_time ON usage_ticks(account_id, recorded_unix);

    CREATE TABLE IF NOT EXISTS daily_model_usage (
      id INTEGER PRIMARY KEY AUTOINCREMENT,
      daily_usage_id INTEGER NOT NULL,
      model_id INTEGER NOT NULL,
      tokens REAL NOT NULL DEFAULT 0,
      cost_cents REAL NOT NULL DEFAULT 0,
      UNIQUE(daily_usage_id, model_id),
      FOREIGN KEY (daily_usage_id) REFERENCES daily_usage(id) ON DELETE CASCADE,
      FOREIGN KEY (model_id) REFERENCES models(id) ON DELETE CASCADE
    );

    CREATE INDEX IF NOT EXISTS idx_daily_usage_date ON daily_usage(usage_date);
    CREATE INDEX IF NOT EXISTS idx_daily_usage_account ON daily_usage(account_id);
    CREATE INDEX IF NOT EXISTS idx_daily_model_daily ON daily_model_usage(daily_usage_id);
    CREATE INDEX IF NOT EXISTS idx_billing_cycles_account ON billing_cycles(account_id);
  )";
  Exec(schema);
}

long long HistoryStore::EnsureAccount(const std::string& email) {
  if (!db_) return 0;
  std::string key = email.empty() ? "unknown" : email;
  const std::string now = NowIsoLocal();

  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_, "SELECT id FROM accounts WHERE email = ? COLLATE NOCASE", -1, &stmt,
                         nullptr) == SQLITE_OK) {
    sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
      long long id = sqlite3_column_int64(stmt, 0);
      sqlite3_finalize(stmt);
      sqlite3_stmt* upd = nullptr;
      if (sqlite3_prepare_v2(db_, "UPDATE accounts SET updated_at = ? WHERE id = ?", -1, &upd, nullptr) ==
          SQLITE_OK) {
        sqlite3_bind_text(upd, 1, now.c_str(), -1, SQLITE_STATIC);
        sqlite3_bind_int64(upd, 2, id);
        sqlite3_step(upd);
        sqlite3_finalize(upd);
      }
      return id;
    }
    sqlite3_finalize(stmt);
  }

  if (sqlite3_prepare_v2(db_,
                         "INSERT INTO accounts (email, created_at, updated_at) VALUES (?, ?, ?)", -1,
                         &stmt, nullptr) != SQLITE_OK)
    return 0;
  sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_STATIC);
  sqlite3_bind_text(stmt, 2, now.c_str(), -1, SQLITE_STATIC);
  sqlite3_bind_text(stmt, 3, now.c_str(), -1, SQLITE_STATIC);
  if (sqlite3_step(stmt) != SQLITE_DONE) {
    sqlite3_finalize(stmt);
    return 0;
  }
  sqlite3_finalize(stmt);
  return sqlite3_last_insert_rowid(db_);
}

long long HistoryStore::EnsureModel(const std::string& name, int tier) {
  if (!db_ || name.empty()) return 0;
  if (tier < 0) tier = 0;
  if (tier > 2) tier = 2;

  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_, "SELECT id, tier FROM models WHERE name = ? COLLATE NOCASE", -1, &stmt,
                         nullptr) == SQLITE_OK) {
    sqlite3_bind_text(stmt, 1, name.c_str(), -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
      long long id = sqlite3_column_int64(stmt, 0);
      int oldTier = sqlite3_column_int(stmt, 1);
      sqlite3_finalize(stmt);
      if (tier > 0 && oldTier == 0) {
        sqlite3_stmt* upd = nullptr;
        if (sqlite3_prepare_v2(db_, "UPDATE models SET tier = ? WHERE id = ?", -1, &upd, nullptr) ==
            SQLITE_OK) {
          sqlite3_bind_int(upd, 1, tier);
          sqlite3_bind_int64(upd, 2, id);
          sqlite3_step(upd);
          sqlite3_finalize(upd);
        }
      }
      return id;
    }
    sqlite3_finalize(stmt);
  }

  const std::string now = NowIsoLocal();
  if (sqlite3_prepare_v2(db_, "INSERT INTO models (name, tier, created_at) VALUES (?, ?, ?)", -1,
                         &stmt, nullptr) != SQLITE_OK)
    return 0;
  sqlite3_bind_text(stmt, 1, name.c_str(), -1, SQLITE_STATIC);
  sqlite3_bind_int(stmt, 2, tier);
  sqlite3_bind_text(stmt, 3, now.c_str(), -1, SQLITE_STATIC);
  if (sqlite3_step(stmt) != SQLITE_DONE) {
    sqlite3_finalize(stmt);
    return 0;
  }
  sqlite3_finalize(stmt);
  return sqlite3_last_insert_rowid(db_);
}

long long HistoryStore::FindDailyUsageId(long long accountId, const std::string& date) const {
  if (!db_ || accountId <= 0 || date.empty()) return 0;
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_, "SELECT id FROM daily_usage WHERE account_id = ? AND usage_date = ?", -1,
                         &stmt, nullptr) != SQLITE_OK)
    return 0;
  sqlite3_bind_int64(stmt, 1, accountId);
  sqlite3_bind_text(stmt, 2, date.c_str(), -1, SQLITE_STATIC);
  long long id = 0;
  if (sqlite3_step(stmt) == SQLITE_ROW) id = sqlite3_column_int64(stmt, 0);
  sqlite3_finalize(stmt);
  return id;
}

long long HistoryStore::UpsertDailyUsage(long long accountId, const std::string& date, double usagePct,
                                        double autoPct, double apiPct, double tokens,
                                        double spendCents, long long topModelId, bool updatePercents,
                                        bool updateTokens) {
  if (!db_ || accountId <= 0 || date.empty()) return 0;
  const std::string now = NowIsoLocal();
  long long existing = FindDailyUsageId(accountId, date);

  if (existing == 0) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO daily_usage "
        "(account_id, usage_date, usage_percent, auto_percent, api_percent, "
        "total_tokens, total_spend_cents, top_model_id, snapshot_count, fetched_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, 1, ?)";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return 0;
    sqlite3_bind_int64(stmt, 1, accountId);
    sqlite3_bind_text(stmt, 2, date.c_str(), -1, SQLITE_STATIC);
    if (usagePct >= 0) sqlite3_bind_double(stmt, 3, usagePct);
    else sqlite3_bind_null(stmt, 3);
    if (autoPct >= 0) sqlite3_bind_double(stmt, 4, autoPct);
    else sqlite3_bind_null(stmt, 4);
    if (apiPct >= 0) sqlite3_bind_double(stmt, 5, apiPct);
    else sqlite3_bind_null(stmt, 5);
    sqlite3_bind_double(stmt, 6, tokens > 0 ? tokens : 0);
    sqlite3_bind_double(stmt, 7, spendCents > 0 ? spendCents : 0);
    if (topModelId > 0) sqlite3_bind_int64(stmt, 8, topModelId);
    else sqlite3_bind_null(stmt, 8);
    sqlite3_bind_text(stmt, 9, now.c_str(), -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) != SQLITE_DONE) {
      sqlite3_finalize(stmt);
      return 0;
    }
    sqlite3_finalize(stmt);
    return sqlite3_last_insert_rowid(db_);
  }

  // UPDATE partiel
  std::ostringstream sql;
  sql << "UPDATE daily_usage SET fetched_at = ?, snapshot_count = snapshot_count + 1";
  if (updatePercents) {
    if (usagePct >= 0) sql << ", usage_percent = ?";
    if (autoPct >= 0) sql << ", auto_percent = ?";
    if (apiPct >= 0) sql << ", api_percent = ?";
  }
  if (updateTokens) sql << ", total_tokens = ?, total_spend_cents = ?";
  if (topModelId > 0) sql << ", top_model_id = ?";
  sql << " WHERE id = ?";

  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_, sql.str().c_str(), -1, &stmt, nullptr) != SQLITE_OK) return existing;

  int i = 1;
  sqlite3_bind_text(stmt, i++, now.c_str(), -1, SQLITE_STATIC);
  if (updatePercents) {
    if (usagePct >= 0) sqlite3_bind_double(stmt, i++, usagePct);
    if (autoPct >= 0) sqlite3_bind_double(stmt, i++, autoPct);
    if (apiPct >= 0) sqlite3_bind_double(stmt, i++, apiPct);
  }
  if (updateTokens) {
    sqlite3_bind_double(stmt, i++, tokens > 0 ? tokens : 0);
    sqlite3_bind_double(stmt, i++, spendCents > 0 ? spendCents : 0);
  }
  if (topModelId > 0) sqlite3_bind_int64(stmt, i++, topModelId);
  sqlite3_bind_int64(stmt, i++, existing);
  sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  return existing;
}

void HistoryStore::RecordSnapshot(const BillingSnapshot& snap, const std::string& email) {
  if (!db_ || snap.usagePercent < 0) return;

  Exec("BEGIN IMMEDIATE;");
  long long accountId = EnsureAccount(email);
  if (accountId <= 0) {
    Exec("ROLLBACK;");
    return;
  }

  // Mettre a jour meta compte / cycle
  {
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_,
                           "UPDATE accounts SET plan_name = COALESCE(NULLIF(?, ''), plan_name), "
                           "updated_at = ? WHERE id = ?",
                           -1, &stmt, nullptr) == SQLITE_OK) {
      sqlite3_bind_text(stmt, 1, snap.planName.c_str(), -1, SQLITE_STATIC);
      std::string now = NowIsoLocal();
      sqlite3_bind_text(stmt, 2, now.c_str(), -1, SQLITE_STATIC);
      sqlite3_bind_int64(stmt, 3, accountId);
      sqlite3_step(stmt);
      sqlite3_finalize(stmt);
    }
  }

  if (!snap.billingCycleStart.empty() && !snap.billingCycleEnd.empty()) {
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_,
                           "INSERT OR IGNORE INTO billing_cycles (account_id, start_date, end_date) "
                           "VALUES (?, ?, ?)",
                           -1, &stmt, nullptr) == SQLITE_OK) {
      sqlite3_bind_int64(stmt, 1, accountId);
      sqlite3_bind_text(stmt, 2, snap.billingCycleStart.c_str(), -1, SQLITE_STATIC);
      sqlite3_bind_text(stmt, 3, snap.billingCycleEnd.c_str(), -1, SQLITE_STATIC);
      sqlite3_step(stmt);
      sqlite3_finalize(stmt);
    }
  }

  long long topModelId = 0;
  if (!snap.topModel.empty()) topModelId = EnsureModel(snap.topModel, 0);

  UpsertDailyUsage(accountId, TodayDate(), snap.usagePercent,
                   snap.autoPercentUsed >= 0 ? snap.autoPercentUsed : -1,
                   snap.apiPercentUsed >= 0 ? snap.apiPercentUsed : -1, 0, 0, topModelId, true, false);

  if (snap.totalTokens >= 0) RecordUsageTick(email, snap.totalTokens);

  Exec("COMMIT;");
  ReconcileDailyTokensFromTicks(email);
}

void HistoryStore::RecordUsageTick(const std::string& email, double cumulativeTokens) {
  if (!db_ || email.empty() || cumulativeTokens < 0) return;
  long long accountId = EnsureAccount(email);
  if (accountId <= 0) return;

  std::time_t now = std::time(nullptr);
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_,
                         "INSERT INTO usage_ticks (account_id, recorded_unix, total_tokens) VALUES (?, ?, ?)",
                         -1, &stmt, nullptr) != SQLITE_OK)
    return;
  sqlite3_bind_int64(stmt, 1, accountId);
  sqlite3_bind_int64(stmt, 2, (long long)now);
  sqlite3_bind_double(stmt, 3, cumulativeTokens);
  sqlite3_step(stmt);
  sqlite3_finalize(stmt);

  const long long cutoff = (long long)now - 35LL * 24 * 3600;
  if (sqlite3_prepare_v2(db_, "DELETE FROM usage_ticks WHERE account_id = ? AND recorded_unix < ?", -1, &stmt,
                         nullptr) == SQLITE_OK) {
    sqlite3_bind_int64(stmt, 1, accountId);
    sqlite3_bind_int64(stmt, 2, cutoff);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
  }
}

std::vector<double> HistoryStore::GetTokenBucketsFromTicks(const std::string& email, int windowMinutes,
                                                           int bucketMinutes) const {
  if (windowMinutes <= 0) return {};
  std::time_t now = std::time(nullptr);
  return GetTokenBucketsFromTicksWindow(email, now - (std::time_t)windowMinutes * 60, windowMinutes,
                                          bucketMinutes);
}

std::vector<double> HistoryStore::GetTokenBucketsFromTicksWindow(const std::string& email,
                                                                 std::time_t windowStartUnix,
                                                                 int windowMinutes,
                                                                 int bucketMinutes) const {
  if (!db_ || email.empty() || windowMinutes <= 0 || bucketMinutes <= 0 || windowMinutes % bucketMinutes != 0)
    return {};
  const int buckets = windowMinutes / bucketMinutes;
  std::vector<double> out(buckets, 0);

  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_,
                         "SELECT t.recorded_unix, t.total_tokens FROM usage_ticks t "
                         "JOIN accounts a ON a.id = t.account_id "
                         "WHERE a.email = ? COLLATE NOCASE AND t.recorded_unix >= ? "
                         "ORDER BY t.recorded_unix ASC",
                         -1, &stmt, nullptr) != SQLITE_OK)
    return out;
  sqlite3_bind_text(stmt, 1, email.c_str(), -1, SQLITE_STATIC);
  sqlite3_bind_int64(stmt, 2, (long long)windowStartUnix);

  double prevTokens = -1;
  const int bucketSec = bucketMinutes * 60;
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    long long ts = sqlite3_column_int64(stmt, 0);
    double tok = sqlite3_column_double(stmt, 1);
    if (prevTokens >= 0 && tok >= prevTokens) {
      double delta = tok - prevTokens;
      if (delta > 0) {
        int idx = (int)((ts - windowStartUnix) / bucketSec);
        if (idx >= 0 && idx < buckets) out[idx] += delta;
      }
    }
    prevTokens = tok;
  }
  sqlite3_finalize(stmt);
  return out;
}

namespace {

double PercentileInPlace(std::vector<double>& v, double q) {
  if (v.empty()) return -1;
  if (q <= 0) q = 0;
  if (q >= 1) q = 1;
  std::sort(v.begin(), v.end());
  const double pos = q * (double)(v.size() - 1);
  const size_t i = (size_t)pos;
  const double frac = pos - (double)i;
  if (i + 1 < v.size()) return v[i] * (1.0 - frac) + v[i + 1] * frac;
  return v[i];
}

} // namespace

BurnRateProfile HistoryStore::GetBurnRateProfile(const std::string& email, int lookbackHours) const {
  BurnRateProfile p;
  if (email.empty() || lookbackHours <= 0) return p;

  const int windowMinutes = lookbackHours * 60;
  std::vector<double> mins = GetTokenBucketsFromTicks(email, windowMinutes, 1);
  if (mins.size() < 25) return p;

  constexpr int kExcludeTailMin = 15;
  const int usable = (int)mins.size() - kExcludeTailMin;
  if (usable < 20) return p;

  std::vector<double> fiveActive;
  std::vector<double> fiveAll;
  fiveAll.reserve((size_t)usable);
  for (int i = 0; i + 5 <= usable; ++i) {
    double s = 0;
    for (int j = 0; j < 5; ++j) s += mins[i + j];
    fiveAll.push_back(s);
    if (s >= 400.0) fiveActive.push_back(s);
  }

  std::vector<double>& src = fiveActive.size() >= 8 ? fiveActive : fiveAll;
  p.sampleWindows = (int)src.size();
  if (src.empty()) return p;

  std::vector<double> sorted = src;
  p.median5 = PercentileInPlace(sorted, 0.50);
  sorted = src;
  p.p75_5 = PercentileInPlace(sorted, 0.75);
  sorted = src;
  p.p90_5 = PercentileInPlace(sorted, 0.90);
  sorted = src;
  p.p95_5 = PercentileInPlace(sorted, 0.95);

  std::vector<double> perMinActive;
  perMinActive.reserve((size_t)usable);
  for (int i = 0; i < usable; ++i) {
    if (mins[i] >= 80.0) perMinActive.push_back(mins[i]);
  }
  if (!perMinActive.empty()) {
    std::vector<double> sortedMin = perMinActive;
    p.medianPerMin = PercentileInPlace(sortedMin, 0.50);
  } else {
    p.medianPerMin = p.median5 > 0 ? p.median5 / 5.0 : -1;
  }

  return p;
}

void HistoryStore::UpsertDailyFromApi(const DailyUsageDay& day, const std::string& email) {
  if (!db_ || day.date.empty()) return;

  Exec("BEGIN IMMEDIATE;");
  long long accountId = EnsureAccount(email);
  if (accountId <= 0) {
    Exec("ROLLBACK;");
    return;
  }

  long long topModelId = 0;
  if (!day.topModel.empty()) topModelId = EnsureModel(day.topModel, 0);

  const bool hasTokenData = day.totalTokens > 0 || day.totalCents > 0 || !day.models.empty();
  long long dailyId =
      UpsertDailyUsage(accountId, day.date, -1, -1, -1, day.totalTokens, day.totalCents, topModelId,
                       false, hasTokenData);
  if (dailyId <= 0) {
    Exec("ROLLBACK;");
    return;
  }

  // Remplacer le detail modeles du jour
  {
    sqlite3_stmt* del = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM daily_model_usage WHERE daily_usage_id = ?", -1, &del,
                           nullptr) == SQLITE_OK) {
      sqlite3_bind_int64(del, 1, dailyId);
      sqlite3_step(del);
      sqlite3_finalize(del);
    }
  }

  for (const auto& m : day.models) {
    if (m.name.empty()) continue;
    long long modelId = EnsureModel(m.name, m.tier);
    if (modelId <= 0) continue;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_,
                           "INSERT INTO daily_model_usage (daily_usage_id, model_id, tokens, cost_cents) "
                           "VALUES (?, ?, ?, ?) "
                           "ON CONFLICT(daily_usage_id, model_id) DO UPDATE SET "
                           "tokens = excluded.tokens, cost_cents = excluded.cost_cents",
                           -1, &stmt, nullptr) != SQLITE_OK)
      continue;
    sqlite3_bind_int64(stmt, 1, dailyId);
    sqlite3_bind_int64(stmt, 2, modelId);
    sqlite3_bind_double(stmt, 3, m.tokens > 0 ? m.tokens : 0);
    sqlite3_bind_double(stmt, 4, m.costCents > 0 ? m.costCents : 0);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
  }

  Exec("COMMIT;");
}

void HistoryStore::UpsertDailyBatch(const std::vector<DailyUsageDay>& days, const std::string& email) {
  for (const auto& d : days) UpsertDailyFromApi(d, email);
}

std::vector<DailyRecord> HistoryStore::GetLastDays(int days, const std::string& email) const {
  std::vector<DailyRecord> out;
  if (!db_ || days <= 0) return out;

  long long accountId = 0;
  {
    sqlite3_stmt* stmt = nullptr;
    std::string key = email.empty() ? "unknown" : email;
    if (sqlite3_prepare_v2(db_, "SELECT id FROM accounts WHERE email = ? COLLATE NOCASE", -1, &stmt,
                           nullptr) == SQLITE_OK) {
      sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_STATIC);
      if (sqlite3_step(stmt) == SQLITE_ROW) accountId = sqlite3_column_int64(stmt, 0);
      sqlite3_finalize(stmt);
    }
  }
  if (accountId <= 0) return out;

  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT d.usage_date, d.usage_percent, d.auto_percent, d.api_percent, "
      "d.total_tokens, d.total_spend_cents, m.name, d.snapshot_count "
      "FROM daily_usage d "
      "LEFT JOIN models m ON m.id = d.top_model_id "
      "WHERE d.account_id = ? "
      "ORDER BY d.usage_date DESC LIMIT ?";

  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
  sqlite3_bind_int64(stmt, 1, accountId);
  sqlite3_bind_int(stmt, 2, days);

  while (sqlite3_step(stmt) == SQLITE_ROW) {
    DailyRecord r;
    const unsigned char* d = sqlite3_column_text(stmt, 0);
    if (d) r.date = reinterpret_cast<const char*>(d);
    if (sqlite3_column_type(stmt, 1) != SQLITE_NULL) r.usagePercent = sqlite3_column_double(stmt, 1);
    if (sqlite3_column_type(stmt, 2) != SQLITE_NULL) r.autoPercent = sqlite3_column_double(stmt, 2);
    if (sqlite3_column_type(stmt, 3) != SQLITE_NULL) r.apiPercent = sqlite3_column_double(stmt, 3);
    r.totalTokens = sqlite3_column_double(stmt, 4);
    r.totalSpend = sqlite3_column_double(stmt, 5) / 100.0;
    const unsigned char* mn = sqlite3_column_text(stmt, 6);
    if (mn) r.topModel = reinterpret_cast<const char*>(mn);
    r.snapshotCount = sqlite3_column_int(stmt, 7);
    out.push_back(r);
  }
  sqlite3_finalize(stmt);
  std::reverse(out.begin(), out.end());
  return out;
}

std::unordered_map<std::string, double> HistoryStore::ComputeDailyTokensFromTicks(long long accountId) const {
  std::unordered_map<std::string, double> out;
  if (!db_ || accountId <= 0) return out;

  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_,
                         "SELECT recorded_unix, total_tokens FROM usage_ticks "
                         "WHERE account_id = ? ORDER BY recorded_unix ASC",
                         -1, &stmt, nullptr) != SQLITE_OK)
    return out;
  sqlite3_bind_int64(stmt, 1, accountId);

  double prev = -1;
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    long long ts = sqlite3_column_int64(stmt, 0);
    double tok = sqlite3_column_double(stmt, 1);
    if (prev >= 0 && tok >= prev) {
      const double delta = tok - prev;
      if (delta > 0) {
        std::time_t t = (std::time_t)ts;
        std::tm tm{};
        localtime_s(&tm, &t);
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
        out[buf] += delta;
      }
    }
    prev = tok;
  }
  sqlite3_finalize(stmt);
  return out;
}

void HistoryStore::ReconcileDailyTokensFromTicks(const std::string& email) {
  if (!db_ || email.empty()) return;
  long long accountId = EnsureAccount(email);
  if (accountId <= 0) return;

  const auto byDate = ComputeDailyTokensFromTicks(accountId);
  for (const auto& p : byDate) {
    if (p.second < 1.0) continue;
    long long id = FindDailyUsageId(accountId, p.first);
    if (id == 0) {
      UpsertDailyUsage(accountId, p.first, -1, -1, -1, p.second, 0, 0, false, true);
      continue;
    }
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_,
                           "UPDATE daily_usage SET total_tokens = "
                           "CASE WHEN total_tokens < ? THEN ? ELSE total_tokens END "
                           "WHERE id = ?",
                           -1, &stmt, nullptr) == SQLITE_OK) {
      sqlite3_bind_double(stmt, 1, p.second);
      sqlite3_bind_double(stmt, 2, p.second);
      sqlite3_bind_int64(stmt, 3, id);
      sqlite3_step(stmt);
      sqlite3_finalize(stmt);
    }
  }
}

std::vector<DailyRecord> HistoryStore::GetCalendarDays(int days, const std::string& email) const {
  std::vector<DailyRecord> filled;
  if (days <= 0) return filled;

  long long accountId = 0;
  {
    sqlite3_stmt* stmt = nullptr;
    std::string key = email.empty() ? "unknown" : email;
    if (sqlite3_prepare_v2(db_, "SELECT id FROM accounts WHERE email = ? COLLATE NOCASE", -1, &stmt,
                           nullptr) == SQLITE_OK) {
      sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_STATIC);
      if (sqlite3_step(stmt) == SQLITE_ROW) accountId = sqlite3_column_int64(stmt, 0);
      sqlite3_finalize(stmt);
    }
  }

  const auto tickDaily = accountId > 0 ? ComputeDailyTokensFromTicks(accountId)
                                       : std::unordered_map<std::string, double>{};

  auto existing = GetLastDays(days + 5, email);
  std::unordered_map<std::string, DailyRecord> byDate;
  for (const auto& r : existing) byDate[r.date] = r;

  for (int i = days - 1; i >= 0; --i) {
    auto now = std::chrono::system_clock::now();
    auto t = std::chrono::system_clock::to_time_t(now - std::chrono::hours(24 * i));
    std::tm tm{};
    localtime_s(&tm, &t);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    std::string date = buf;
    auto it = byDate.find(date);
    if (it != byDate.end()) {
      DailyRecord r = it->second;
      auto tt = tickDaily.find(date);
      if (tt != tickDaily.end() && tt->second > r.totalTokens) r.totalTokens = tt->second;
      filled.push_back(r);
    } else {
      DailyRecord empty;
      empty.date = date;
      empty.usagePercent = 0;
      empty.totalTokens = 0;
      empty.totalSpend = 0;
      auto tt = tickDaily.find(date);
      if (tt != tickDaily.end()) empty.totalTokens = tt->second;
      filled.push_back(empty);
    }
  }
  return filled;
}

std::vector<DailyModelRow> HistoryStore::GetTopModels(const std::string& email, int days,
                                                     int limit) const {
  std::vector<DailyModelRow> out;
  if (!db_ || days <= 0 || limit <= 0) return out;

  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT m.name, m.tier, SUM(dmu.tokens), SUM(dmu.cost_cents) "
      "FROM daily_model_usage dmu "
      "JOIN models m ON m.id = dmu.model_id "
      "JOIN daily_usage d ON d.id = dmu.daily_usage_id "
      "JOIN accounts a ON a.id = d.account_id "
      "WHERE a.email = ? COLLATE NOCASE "
      "AND d.usage_date >= date('now', ?)"
      "GROUP BY m.id "
      "ORDER BY SUM(dmu.tokens) DESC "
      "LIMIT ?";

  char offset[32];
  std::snprintf(offset, sizeof(offset), "-%d days", days);

  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
  std::string key = email.empty() ? "unknown" : email;
  sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_STATIC);
  sqlite3_bind_text(stmt, 2, offset, -1, SQLITE_STATIC);
  sqlite3_bind_int(stmt, 3, limit);

  while (sqlite3_step(stmt) == SQLITE_ROW) {
    DailyModelRow row;
    const unsigned char* n = sqlite3_column_text(stmt, 0);
    if (n) row.modelName = reinterpret_cast<const char*>(n);
    row.tier = sqlite3_column_int(stmt, 1);
    row.tokens = sqlite3_column_double(stmt, 2);
    row.costCents = sqlite3_column_double(stmt, 3);
    out.push_back(row);
  }
  sqlite3_finalize(stmt);
  return out;
}

bool HistoryStore::NeedsHistorySync(const std::string& email, int minDays) const {
  if (!db_) return true;
  auto days = GetCalendarDays(minDays, email);
  int withTokens = 0;
  for (const auto& d : days)
    if (d.totalTokens > 0) ++withTokens;
  return withTokens < 2;
}

int HistoryStore::TotalDays(const std::string& email) const {
  if (!db_) return 0;
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT COUNT(*) FROM daily_usage d "
      "JOIN accounts a ON a.id = d.account_id "
      "WHERE a.email = ? COLLATE NOCASE";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return 0;
  std::string key = email.empty() ? "unknown" : email;
  sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_STATIC);
  int count = 0;
  if (sqlite3_step(stmt) == SQLITE_ROW) count = sqlite3_column_int(stmt, 0);
  sqlite3_finalize(stmt);
  return count;
}

namespace {

std::wstring ShortEmailLabel(const std::string& email) {
  if (email.empty()) return L"?";
  std::wstring w(email.begin(), email.end());
  const size_t at = w.find(L'@');
  if (at != std::wstring::npos && at > 0) {
    std::wstring user = w.substr(0, at);
    if (user.size() > 14) user = user.substr(0, 13) + L"…";
    return user;
  }
  if (w.size() > 14) return w.substr(0, 12) + L"…";
  return w;
}

} // namespace

std::vector<AccountOverview> HistoryStore::ListAccountOverviews(const std::string& activeEmail) const {
  std::vector<AccountOverview> out;
  if (!db_) return out;

  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT a.email, COALESCE(a.plan_name, ''), "
      "(SELECT COUNT(*) FROM daily_usage d WHERE d.account_id = a.id), "
      "(SELECT d.usage_percent FROM daily_usage d WHERE d.account_id = a.id "
      " ORDER BY d.usage_date DESC LIMIT 1), "
      "(SELECT d.total_tokens FROM daily_usage d WHERE d.account_id = a.id "
      " ORDER BY d.usage_date DESC LIMIT 1) "
      "FROM accounts a ORDER BY a.updated_at DESC";

  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    AccountOverview row;
    const unsigned char* em = sqlite3_column_text(stmt, 0);
    const unsigned char* plan = sqlite3_column_text(stmt, 1);
    if (em) row.email = reinterpret_cast<const char*>(em);
    if (plan) row.planName = reinterpret_cast<const char*>(plan);
    row.snapshotDays = sqlite3_column_int(stmt, 2);
    if (sqlite3_column_type(stmt, 3) != SQLITE_NULL)
      row.latestUsagePercent = sqlite3_column_double(stmt, 3);
    if (sqlite3_column_type(stmt, 4) != SQLITE_NULL)
      row.latestTokens = sqlite3_column_double(stmt, 4);
    if (!activeEmail.empty() && _stricmp(row.email.c_str(), activeEmail.c_str()) == 0)
      row.isActive = true;
    out.push_back(row);
  }
  sqlite3_finalize(stmt);
  return out;
}

namespace {

bool IsBillingCycleReset(double prevPct, double curPct) {
  if (prevPct < 8 || curPct < 0) return false;
  if (curPct <= 12 && prevPct >= 20) return true;
  if (curPct < prevPct - 16.0) return true;
  return false;
}

bool DayMeasured(const DailyRecord& d) {
  return d.snapshotCount > 0 || d.usagePercent >= 0.5;
}

int CountTokenDays(const std::vector<DailyRecord>& days) {
  int n = 0;
  for (const auto& d : days)
    if (d.totalTokens >= 800.0) ++n;
  return n;
}

// Le % Cursor est deja cumule dans le cycle : on propage jusqu'au prochain reset.
std::vector<double> CycleQuotaSeries(const std::vector<DailyRecord>& days) {
  std::vector<double> out(days.size(), -1);
  double carry = -1;
  for (size_t i = 0; i < days.size(); ++i) {
    if (DayMeasured(days[i]) && days[i].usagePercent >= 0) {
      const double p = days[i].usagePercent;
      if (carry >= 0 && IsBillingCycleReset(carry, p)) {
        // Coupe nette : le jour du reset repart a la nouvelle valeur
        carry = p;
      } else {
        carry = p;
      }
      out[i] = carry;
    } else if (carry >= 0) {
      out[i] = carry;
    }
  }
  // Tronquer le debut tant qu'aucune mesure n'existe
  size_t first = 0;
  while (first < out.size() && out[first] < 0) ++first;
  for (size_t i = 0; i < first; ++i) out[i] = -1;
  return out;
}

struct WeekSeries {
  std::vector<std::wstring> labels;
  std::vector<std::string> weekStarts;
  std::vector<double> values;
};

WeekSeries BuildWeeklyQuotaPeaks(const std::vector<DailyRecord>& days) {
  WeekSeries r;
  if (days.empty()) return r;
  const int nWeeks = (int)((days.size() + 6) / 7);
  r.values.assign((size_t)nWeeks, -1);
  r.labels.resize((size_t)nWeeks);
  r.weekStarts.resize((size_t)nWeeks);
  for (int w = 0; w < nWeeks; ++w) {
    const int start = w * 7;
    if (start >= (int)days.size()) break;
    r.weekStarts[(size_t)w] = days[(size_t)start].date;
    wchar_t lbl[12] = L"";
    if (days[(size_t)start].date.size() >= 10)
      swprintf_s(lbl, L"%c%c/%c%c", days[(size_t)start].date[8], days[(size_t)start].date[9],
                 days[(size_t)start].date[5], days[(size_t)start].date[6]);
    r.labels[(size_t)w] = lbl;
  }
  for (size_t i = 0; i < days.size(); ++i) {
    const int w = (int)i / 7;
    if (w >= nWeeks) break;
    if (!DayMeasured(days[i]) || days[i].usagePercent < 0) continue;
    const double p = days[i].usagePercent;
    if (r.values[(size_t)w] < 0 || p > r.values[(size_t)w]) r.values[(size_t)w] = p;
  }
  return r;
}

WeekSeries BuildWeeklyTokenTotals(const std::vector<DailyRecord>& days) {
  WeekSeries r;
  if (days.empty()) return r;
  const int nWeeks = (int)((days.size() + 6) / 7);
  r.values.assign((size_t)nWeeks, 0);
  r.labels.resize((size_t)nWeeks);
  r.weekStarts.resize((size_t)nWeeks);
  for (int w = 0; w < nWeeks; ++w) {
    const int start = w * 7;
    if (start >= (int)days.size()) break;
    r.weekStarts[(size_t)w] = days[(size_t)start].date;
    wchar_t lbl[12] = L"";
    if (days[(size_t)start].date.size() >= 10)
      swprintf_s(lbl, L"%c%c/%c%c", days[(size_t)start].date[8], days[(size_t)start].date[9],
                 days[(size_t)start].date[5], days[(size_t)start].date[6]);
    r.labels[(size_t)w] = lbl;
  }
  for (size_t i = 0; i < days.size(); ++i) {
    const int w = (int)i / 7;
    if (w >= nWeeks) break;
    if (days[i].totalTokens > 0) r.values[(size_t)w] += days[i].totalTokens;
  }
  for (double& v : r.values)
    if (v <= 0) v = -1;
  return r;
}

std::vector<double> DailyTokenSeries(const std::vector<DailyRecord>& days) {
  std::vector<double> out;
  out.reserve(days.size());
  for (const auto& d : days) {
    if (d.totalTokens > 0) out.push_back(d.totalTokens);
    else if (DayMeasured(d)) out.push_back(0);
    else out.push_back(-1);
  }
  return out;
}

std::vector<double> CycleTokenCumulSeries(const std::vector<DailyRecord>& days) {
  std::vector<double> out;
  out.reserve(days.size());
  double cumul = 0;
  double lastPct = -1;
  bool started = false;
  for (const auto& d : days) {
    if (lastPct >= 0 && DayMeasured(d) && IsBillingCycleReset(lastPct, d.usagePercent)) {
      cumul = 0;
      started = false;
    }
    if (d.totalTokens > 0) {
      cumul += d.totalTokens;
      started = true;
    }
    if (started && cumul > 0) out.push_back(cumul);
    else out.push_back(-1);
    if (DayMeasured(d) && d.usagePercent >= 0) lastPct = d.usagePercent;
  }
  return out;
}

bool AccountHasRecentHistory(const HistoryStore& store, const std::string& email, int calendarDays) {
  auto days = store.GetCalendarDays(calendarDays, email);
  for (const auto& d : days) {
    if (d.totalTokens > 0) return true;
    if (d.usagePercent > 0.5) return true;
  }
  return false;
}

std::vector<AccountOverview> PickAccountsForChart(const std::vector<AccountOverview>& all, int maxAccounts,
                                                  const HistoryStore& store, int calendarDays) {
  std::vector<AccountOverview> sorted = all;
  std::stable_sort(sorted.begin(), sorted.end(),
                   [](const AccountOverview& a, const AccountOverview& b) {
                     if (a.isActive != b.isActive) return a.isActive;
                     if (a.snapshotDays != b.snapshotDays) return a.snapshotDays > b.snapshotDays;
                     return a.latestUsagePercent > b.latestUsagePercent;
                   });

  std::vector<AccountOverview> picked;
  auto tryAdd = [&](const AccountOverview& acc) {
    if ((int)picked.size() >= maxAccounts) return;
    for (const auto& p : picked)
      if (_stricmp(p.email.c_str(), acc.email.c_str()) == 0) return;
    if (!AccountHasRecentHistory(store, acc.email, calendarDays)) return;
    picked.push_back(acc);
  };

  for (const auto& a : sorted)
    if (a.isActive) tryAdd(a);
  for (const auto& a : sorted) tryAdd(a);

  if (picked.empty() && !sorted.empty()) {
    for (int i = 0; i < maxAccounts && i < (int)sorted.size(); ++i) picked.push_back(sorted[i]);
  }
  return picked;
}

} // namespace

DailyChartSeries HistoryStore::BuildDailyChartSeries(const std::vector<DailyRecord>& days) const {
  DailyChartSeries out;
  if (days.empty()) return out;
  out.asPercent = CountTokenDays(days) < std::max(6, (int)days.size() / 5);
  out.values = out.asPercent ? CycleQuotaSeries(days) : DailyTokenSeries(days);
  out.dayLabels.reserve(days.size());
  out.stamps.reserve(days.size());
  for (const auto& d : days) {
    wchar_t lbl[8] = {};
    wchar_t stamp[32] = {};
    if (d.date.size() >= 10) {
      lbl[0] = (wchar_t)d.date[8];
      lbl[1] = (wchar_t)d.date[9];
      swprintf_s(stamp, L"%c%c/%c%c/%c%c%c%c", d.date[8], d.date[9], d.date[5], d.date[6], d.date[0],
                 d.date[1], d.date[2], d.date[3]);
    }
    out.dayLabels.emplace_back(lbl);
    out.stamps.emplace_back(stamp);
  }
  return out;
}

MultiAccountTokenSeries HistoryStore::GetMultiAccountTokenSeries(int calendarDays,
                                                                 const std::string& activeEmail,
                                                                 int maxAccounts) const {
  MultiAccountTokenSeries out;
  if (!db_ || calendarDays <= 0 || maxAccounts <= 0) return out;

  const auto all = ListAccountOverviews(activeEmail);
  if (all.empty()) return out;

  const auto accounts = PickAccountsForChart(all, maxAccounts, *this, calendarDays);
  if (accounts.empty()) return out;

  const std::string refEmail =
      !activeEmail.empty() ? activeEmail : accounts.front().email;
  std::vector<DailyRecord> refDays = GetCalendarDays(calendarDays, refEmail);
  for (const auto& d : refDays) {
    out.dates.push_back(d.date);
    std::wstring lbl;
    if (d.date.size() >= 10)
      lbl = std::wstring(d.date.begin() + 8, d.date.begin() + 10);
    else
      lbl = L"-";
    out.dayLabels.push_back(lbl);
  }

  std::vector<std::vector<DailyRecord>> perAccount;
  perAccount.reserve(accounts.size());
  bool tokensOkForAll = true;
  for (const auto& acc : accounts) {
    auto days = GetCalendarDays(calendarDays, acc.email);
    if (CountTokenDays(days) < std::max(6, calendarDays / 5)) tokensOkForAll = false;
    perAccount.push_back(std::move(days));
  }
  out.chartAsPercent = !tokensOkForAll;
  out.cumulative = false;
  out.weeklyBuckets = false;

  for (size_t i = 0; i < accounts.size(); ++i) {
    out.accountEmails.push_back(accounts[i].email);
    out.legendLabels.push_back(ShortEmailLabel(accounts[i].email));
    const auto& days = perAccount[i];
    if (out.chartAsPercent)
      out.tokenValuesByAccount.push_back(CycleQuotaSeries(days));
    else
      out.tokenValuesByAccount.push_back(DailyTokenSeries(days));
  }
  return out;
}

bool HistoryStore::ExportCsv(const std::wstring& path, const std::string& email, int days) const {
  auto records = GetLastDays(days, email);
  if (records.empty()) return false;

  std::ofstream out(WideToUtf8(path), std::ios::binary);
  if (!out) return false;

  out << "date,usage_percent,auto_percent,api_percent,total_tokens,total_spend_usd,top_model,snapshots\n";
  for (const auto& r : records) {
    out << r.date << ',' << r.usagePercent << ',' << r.autoPercent << ',' << r.apiPercent << ','
        << r.totalTokens << ',' << r.totalSpend << ',' << r.topModel << ',' << r.snapshotCount << '\n';
  }
  return true;
}
