#include "token.hpp"
#include <sqlite3.h>
#include <cstdio>
#include <fstream>
#include <string>
#include <windows.h>

static int gFails = 0;

#define EXPECT_TRUE(cond) do { if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++gFails; } } while(0)
#define EXPECT_EQ_STR(a, b) do { if (std::string(a) != std::string(b)) { std::printf("FAIL %s:%d: '%s' != '%s'\n", __FILE__, __LINE__, std::string(a).c_str(), std::string(b).c_str()); ++gFails; } } while(0)

static std::wstring TempDir() {
  wchar_t buf[MAX_PATH];
  GetTempPathW(MAX_PATH, buf);
  std::wstring dir = std::wstring(buf) + L"ctm_test_" + std::to_wstring(GetTickCount64());
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir;
}

int run_token_tests() {
  gFails = 0;
  EXPECT_EQ_STR(ExtractJwtToken("user_01ABC::eyJhbGciOiTEST.token"), "eyJhbGciOiTEST.token");
  EXPECT_EQ_STR(ExtractJwtToken("user_01ABC%3A%3AeyJhbGciOiTEST.token"), "eyJhbGciOiTEST.token");
  EXPECT_EQ_STR(ExtractJwtToken("eyJhbGciOiTEST.token"), "eyJhbGciOiTEST.token");
  EXPECT_EQ_STR(DecodeStoredAuthToken("eyJplain.token.value"), "eyJplain.token.value");

  // AES-256-GCM, cle 0x11*32, nonce 0x22*12, clair "eyJtest-token"
  const std::string key(32, '\x11');
  const std::string sealed =
      "cursor-safe-storage:v1:djEwIiIiIiIiIiIiIiIico5NPaW863KRULVZJjzGF+rxArYNRkk5FFeruDQ=";
  EXPECT_EQ_STR(DecodeStoredAuthToken(sealed, key), "eyJtest-token");
  EXPECT_TRUE(DecodeStoredAuthToken("cursor-safe-storage:v1:AAAA", key).empty());

  auto dir = TempDir();
  std::wstring storage = dir + L"\\storage.json";
  {
    int size = WideCharToMultiByte(CP_UTF8, 0, storage.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string path(size - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, storage.c_str(), -1, path.data(), size, nullptr, nullptr);
    std::ofstream out(path);
    out << "{\"cursorAuth/accessToken\":\"user_01X::eyJstorage.token.value.ok\"}";
  }

  std::wstring missingDb = dir + L"\\missing.vscdb";
  auto r = GetLocalCursorTokenFromPaths(missingDb, storage);
  EXPECT_EQ_STR(r.source, "storage");
  EXPECT_EQ_STR(r.token, "eyJstorage.token.value.ok");

  auto none = GetLocalCursorTokenFromPaths(dir + L"\\a.vscdb", dir + L"\\b.json");
  EXPECT_EQ_STR(none.source, "none");
  EXPECT_TRUE(none.token.empty());

  std::wstring sealedStorage = dir + L"\\sealed.json";
  {
    int size = WideCharToMultiByte(CP_UTF8, 0, sealedStorage.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string path(size - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, sealedStorage.c_str(), -1, path.data(), size, nullptr, nullptr);
    std::ofstream out(path);
    out << "{\"cursorAuth/accessToken\":\"cursor-safe-storage:v1:AAAA\"}";
  }
  auto sealedRead = GetLocalCursorTokenFromPaths(dir + L"\\nope.vscdb", sealedStorage);
  EXPECT_TRUE(sealedRead.token.empty());
  EXPECT_EQ_STR(sealedRead.source, "none");

  // Session Cursor encore dans le WAL : le compte lu doit être le plus récent,
  // pas l'ancien instantané du fichier principal.
  {
    std::wstring liveDb = dir + L"\\live.vscdb";
    int size = WideCharToMultiByte(CP_UTF8, 0, liveDb.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string livePath(size > 0 ? size - 1 : 0, '\0');
    if (size > 0)
      WideCharToMultiByte(CP_UTF8, 0, liveDb.c_str(), -1, livePath.data(), size, nullptr, nullptr);
    sqlite3* writer = nullptr;
    EXPECT_TRUE(sqlite3_open(livePath.c_str(), &writer) == SQLITE_OK);
    auto exec = [&](const char* sql) {
      char* err = nullptr;
      int rc = sqlite3_exec(writer, sql, nullptr, nullptr, &err);
      if (rc != SQLITE_OK) {
        std::printf("SQL FAIL: %s\n", err ? err : sql);
        ++gFails;
      }
      if (err) sqlite3_free(err);
    };
    exec("PRAGMA journal_mode=WAL;");
    exec("CREATE TABLE ItemTable (key TEXT PRIMARY KEY, value TEXT);");
    exec("INSERT INTO ItemTable VALUES ('cursorAuth/cachedEmail','old@free-vip.test');");
    exec("INSERT INTO ItemTable VALUES ('cursorAuth/accessToken','user_01OLD::eyJold.token.value');");
    exec("INSERT INTO ItemTable VALUES ('cursorAuth/stripeMembershipType','free');");
    exec("PRAGMA wal_checkpoint(TRUNCATE);");
    exec("PRAGMA wal_autocheckpoint=0;");
    exec("UPDATE ItemTable SET value='live@cursor.test' WHERE key='cursorAuth/cachedEmail';");
    exec("UPDATE ItemTable SET value='user_01LIVE::eyJlive.token.value' WHERE key='cursorAuth/accessToken';");
    exec("UPDATE ItemTable SET value='pro' WHERE key='cursorAuth/stripeMembershipType';");

    auto live = GetLocalCursorTokenFromPaths(liveDb, dir + L"\\absent.json");
    EXPECT_EQ_STR(live.source, "sqlite");
    EXPECT_EQ_STR(live.email, "live@cursor.test");
    EXPECT_EQ_STR(live.token, "eyJlive.token.value");
    EXPECT_EQ_STR(live.membershipType, "pro");
    sqlite3_close(writer);
  }

  std::printf("token tests: %s\n", gFails ? "FAILED" : "ok");
  return gFails;
}
