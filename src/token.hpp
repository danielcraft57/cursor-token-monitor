#pragma once
#include <string>
#include <vector>

struct TokenResult {
  std::string token;
  std::string email;  // cursorAuth/cachedEmail
  std::string membershipType; // cursorAuth/stripeMembershipType (free, pro, ...)
  std::string source; // sqlite | storage | none
  std::vector<std::wstring> pathsTried;
  std::string error;
};

std::string ExtractJwtToken(const std::string& value);
// Déchiffre cursor-safe-storage:v1: si besoin. aesKey vide = clé DPAPI de Cursor.
std::string DecodeStoredAuthToken(const std::string& stored, const std::string& aesKey = {});
std::wstring GetCursorSqlitePath();
std::wstring GetCursorStoragePath();
TokenResult GetLocalCursorToken();
TokenResult GetLocalCursorTokenFromPaths(const std::wstring& sqlitePath, const std::wstring& storagePath);
