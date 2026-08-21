#pragma once
#include <string>
#include <vector>

struct TokenResult {
  std::string token;
  std::string source; // sqlite | storage | none
  std::vector<std::wstring> pathsTried;
  std::string error;
};

std::string ExtractJwtToken(const std::string& value);
std::wstring GetCursorSqlitePath();
std::wstring GetCursorStoragePath();
TokenResult GetLocalCursorToken();
TokenResult GetLocalCursorTokenFromPaths(const std::wstring& sqlitePath, const std::wstring& storagePath);
