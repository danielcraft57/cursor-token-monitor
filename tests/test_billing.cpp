#include "billing.hpp"
#include <cstdio>
#include <string>
#include <unordered_map>

static int gFails = 0;

#define EXPECT_TRUE(cond) do { if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++gFails; } } while(0)
#define EXPECT_NEAR(a, b, eps) do { if (!((a) >= (b) - (eps) && (a) <= (b) + (eps))) { std::printf("FAIL %s:%d: %f !~ %f\n", __FILE__, __LINE__, (double)(a), (double)(b)); ++gFails; } } while(0)
#define EXPECT_EQ_STR(a, b) do { if (std::string(a) != std::string(b)) { std::printf("FAIL %s:%d: '%s' != '%s'\n", __FILE__, __LINE__, std::string(a).c_str(), std::string(b).c_str()); ++gFails; } } while(0)

int run_billing_tests() {
  gFails = 0;

  const char* period = R"({
    "billingCycleStart": "1787148933000",
    "billingCycleEnd": "1789827333000",
    "planUsage": {
      "totalSpend": 5570,
      "includedSpend": 2000,
      "limit": 2000,
      "autoPercentUsed": 18.4,
      "apiPercentUsed": 2.4,
      "totalPercentUsed": 16.1
    }
  })";

  auto snap = ParsePeriodUsageJson(period, 80);
  EXPECT_NEAR(snap.autoPercentUsed, 18.4, 0.01);
  EXPECT_NEAR(snap.apiPercentUsed, 2.4, 0.01);
  // Pro : moyenne Cursor/Autres
  EXPECT_NEAR(snap.usagePercent, 10.4, 0.01);

  // Free : meme donnees, echelle x2 (plafond moyen 50% → 100%)
  auto snapFree = ParsePeriodUsageJson(period, 90);
  EXPECT_NEAR(snapFree.usagePercent, 20.8, 0.01);

  // Free typique : seul Cursor avance → globale = auto (via moyenne * 2)
  const char* periodFree = R"({
    "billingCycleStart": "1787148933000",
    "billingCycleEnd": "1789827333000",
    "planUsage": {
      "autoPercentUsed": 80.0,
      "apiPercentUsed": 0.0,
      "totalPercentUsed": 40.0
    }
  })";
  auto freeOnlyCursor = ParsePeriodUsageJson(periodFree, 90);
  EXPECT_NEAR(freeOnlyCursor.usagePercent, 80.0, 0.01);
  EXPECT_TRUE(!freeOnlyCursor.alertTriggered); // seuil Free = 90
  auto freeExhausted = ParsePeriodUsageJson(R"({
    "planUsage": { "autoPercentUsed": 100.0, "apiPercentUsed": 0.0 }
  })", 90);
  EXPECT_NEAR(freeExhausted.usagePercent, 100.0, 0.01);
  EXPECT_TRUE(freeExhausted.alertTriggered);

  auto plusOver = ParsePeriodUsageJson(R"({
    "planUsage": {
      "autoPercentUsed": 100.0,
      "apiPercentUsed": 0.0,
      "totalPercentUsed": 104.2
    }
  })", 80, "plus");
  EXPECT_NEAR(plusOver.usagePercent, 104.2, 0.01);
  EXPECT_NEAR(plusOver.includedQuotaPercent, 100.0, 0.01);
  EXPECT_NEAR(plusOver.additionalPercent, 4.2, 0.01);

  const char* periodPlus = R"({
    "planUsage": {
      "autoPercentUsed": 7.3,
      "apiPercentUsed": 0.0,
      "totalPercentUsed": 7.0
    }
  })";
  auto snapPlus = ParsePeriodUsageJson(periodPlus, 80, "plus");
  EXPECT_TRUE(snapPlus.singleUsagePool);
  EXPECT_NEAR(snapPlus.usagePercent, 7.0, 0.01);
  EXPECT_NEAR(snapPlus.autoPercentUsed, 7.3, 0.01);

  const char* aggPlus = R"({
    "aggregations":[
      {"modelIntent":"default","inputTokens":"1000","outputTokens":"100","totalCents":70,"tier":2},
      {"modelIntent":"gpt-5-mini","inputTokens":"500","outputTokens":"50","totalCents":30,"tier":1}
    ]
  })";
  MergeAggregatedModels(snapPlus, aggPlus);
  EXPECT_NEAR(snapPlus.usagePercent, 7.0, 0.01);
  EXPECT_NEAR(snapPlus.autoPercentUsed, 4.9, 0.15);
  EXPECT_NEAR(snapPlus.apiPercentUsed, 2.1, 0.15);

  const char* agg = R"({
    "aggregations":[
      {"modelIntent":"default","inputTokens":"12635131","outputTokens":"565329","cacheWriteTokens":"36205","cacheReadTokens":"119088195","totalCents":4900.3,"tier":2},
      {"modelIntent":"cursor-grok-4.6-high-fast","inputTokens":"569263","outputTokens":"44458","cacheReadTokens":"9676800","totalCents":623.4,"tier":2},
      {"modelIntent":"gpt-5-mini","inputTokens":"1437083","outputTokens":"40993","cacheReadTokens":"8711040","totalCents":65.1,"tier":1},
      {"modelIntent":"gemini-2.5-flash","inputTokens":"532543","outputTokens":"19036","cacheReadTokens":"3171492","totalCents":30.2,"tier":1}
    ],
    "totalInputTokens":"15217638",
    "totalOutputTokens":"670853",
    "totalCacheWriteTokens":"36205",
    "totalCacheReadTokens":"140690351"
  })";

  MergeAggregatedModels(snap, agg);
  EXPECT_TRUE(snap.models.size() >= 4);
  EXPECT_EQ_STR(snap.topModel, "auto");
  EXPECT_TRUE(snap.topModelTokens > 100000000);
  EXPECT_TRUE(snap.cursorModels.size() >= 2);
  EXPECT_TRUE(snap.otherModels.size() >= 2);
  EXPECT_EQ_STR(snap.cursorModels.front().name, "auto");
  EXPECT_EQ_STR(snap.otherModels.front().name, "gpt-5-mini");

  auto alert = ParsePeriodUsageJson(period, 10);
  EXPECT_TRUE(alert.alertTriggered);

  const char* billingItems = R"({
    "data":[{
      "eventTime":"2026-12-19T10:00:00.000Z",
      "totalTokens":"12000",
      "displayExtras":{"model":"composer-2.5"},
      "usage":{"prompt-text-tokens":"100","completion-text-tokens":"50"}
    }]
  })";
  std::unordered_map<std::string, DailyUsageDay> byDay;
  MergeBillingItemsPage(billingItems, byDay);
  EXPECT_TRUE(byDay.count("2026-12-19") > 0);
  EXPECT_TRUE(byDay["2026-12-19"].totalTokens >= 12000);

  std::printf("billing tests: %s\n", gFails ? "FAILED" : "ok");
  return gFails;
}
