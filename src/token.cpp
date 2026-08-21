#include "token.hpp"
#include <sqlite3.h>
#include <windows.h>
#include <fstream>
#include <sstream>

namespace {

std::string WideToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  int size = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string out(size, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), out.data(), size, nullptr, nullptr);
  return out;
}

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return {};
  int size = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring out(size, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), size);
  return out;
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
  if (a.empty()) return b;
  if (a.back() == L'\\' || a.back() == L'/') return a + b;
  return a + L"\\" + b;
}

bool FileExists(const std::wstring& path) {
  DWORD attr = GetFileAttributesW(path.c_str());
  return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

std::string ReadFileUtf8(const std::wstring& path) {
  std::ifstream in(WideToUtf8(path), std::ios::binary);
  if (!in) return {};
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::string ReadTokenFromSqlite(const std::wstring& sqlitePath) {
  if (!FileExists(sqlitePath)) return {};
  sqlite3* db = nullptr;
  std::string pathUtf8 = WideToUtf8(sqlitePath);
  // URI read-only
  std::string uri = "file:" + pathUtf8 + "?mode=ro";
  if (sqlite3_open_v2(uri.c_str(), &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nullptr) != SQLITE_OK) {
    if (db) sqlite3_close(db);
    return {};
  }

  std::string token;
  sqlite3_stmt* stmt = nullptr;
  const char* sqlExact = "SELECT value FROM ItemTable WHERE key = ?";
  if (sqlite3_prepare_v2(db, sqlExact, -1, &stmt, nullptr) == SQLITE_OK) {
    sqlite3_bind_text(stmt, 1, "cursorAuth/accessToken", -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
      const unsigned char* text = sqlite3_column_text(stmt, 0);
      if (text) token = reinterpret_cast<const char*>(text);
    }
    sqlite3_finalize(stmt);
  }

  if (token.size() <= 20) {
    token.clear();
    const char* sqlFuzzy = "SELECT value FROM ItemTable WHERE key LIKE '%accessToken%' LIMIT 1";
    if (sqlite3_prepare_v2(db, sqlFuzzy, -1, &stmt, nullptr) == SQLITE_OK) {
      if (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* text = sqlite3_column_text(stmt, 0);
        if (text) token = reinterpret_cast<const char*>(text);
      }
      sqlite3_finalize(stmt);
    }
  }

  sqlite3_close(db);
  return ExtractJwtToken(token);
}

std::string ReadTokenFromStorage(const std::wstring& storagePath) {
  if (!FileExists(storagePath)) return {};
  std::string raw = ReadFileUtf8(storagePath);
  if (raw.empty()) return {};

  // Minimal parse without full JSON dependency for this key
  const std::string key = "\"cursorAuth/accessToken\"";
  auto pos = raw.find(key);
  if (pos == std::string::npos) return {};
  pos = raw.find(':', pos);
  if (pos == std::string::npos) return {};
  pos = raw.find('"', pos);
  if (pos == std::string::npos) return {};
  auto end = raw.find('"', pos + 1);
  if (end == std::string::npos) return {};
  return ExtractJwtToken(raw.substr(pos + 1, end - pos - 1));
}

} // namespace

std::string ExtractJwtToken(const std::string& value) {
  std::string raw = value;
  // trim
  while (!raw.empty() && (raw.front() == ' ' || raw.front() == '\t' || raw.front() == '\n' || raw.front() == '\r'))
    raw.erase(raw.begin());
  while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\t' || raw.back() == '\n' || raw.back() == '\r'))
    raw.pop_back();
  if (raw.empty()) return {};

  auto sep = raw.find("%3A%3A");
  if (sep != std::string::npos) return raw.substr(sep + 6);
  sep = raw.find("::");
  if (sep != std::string::npos) return raw.substr(sep + 2);
  return raw;
}

std::wstring GetCursorSqlitePath() {
  wchar_t appdata[MAX_PATH] = {};
  DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return {};
  return JoinPath(JoinPath(JoinPath(JoinPath(appdata, L"Cursor"), L"User"), L"globalStorage"), L"state.vscdb");
}

std::wstring GetCursorStoragePath() {
  wchar_t appdata[MAX_PATH] = {};
  DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return {};
  return JoinPath(JoinPath(JoinPath(JoinPath(appdata, L"Cursor"), L"User"), L"globalStorage"), L"storage.json");
}

TokenResult GetLocalCursorTokenFromPaths(const std::wstring& sqlitePath, const std::wstring& storagePath) {
  TokenResult r;
  r.pathsTried.push_back(sqlitePath);
  r.pathsTried.push_back(storagePath);

  std::string tok = ReadTokenFromSqlite(sqlitePath);
  if (!tok.empty()) {
    r.token = tok;
    r.source = "sqlite";
    return r;
  }

  tok = ReadTokenFromStorage(storagePath);
  if (!tok.empty()) {
    r.token = tok;
    r.source = "storage";
    return r;
  }

  r.source = "none";
  r.error = "Aucun token Cursor trouve. Ouvre Cursor connecte puis reessaie.";
  return r;
}

TokenResult GetLocalCursorToken() {
  return GetLocalCursorTokenFromPaths(GetCursorSqlitePath(), GetCursorStoragePath());
}
