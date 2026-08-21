#include "token.hpp"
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

  std::printf("token tests: %s\n", gFails ? "FAILED" : "ok");
  return gFails;
}
