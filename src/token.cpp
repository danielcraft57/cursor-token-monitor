#include "token.hpp"
#include <sqlite3.h>
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <fstream>
#include <sstream>
#include <vector>

namespace {

std::string WideToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  int size = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string out(size, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), out.data(), size, nullptr, nullptr);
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

std::string UnquoteJsonString(std::string v) {
  while (!v.empty() && (v.front() == ' ' || v.front() == '\t' || v.front() == '"' || v.front() == '\''))
    v.erase(v.begin());
  while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '"' || v.back() == '\'' ||
                        v.back() == '\n' || v.back() == '\r'))
    v.pop_back();
  return v;
}

std::string ReadJsonStringKey(const std::string& raw, const std::string& key);

std::string ReadSqliteItem(sqlite3* db, const char* key) {
  std::string value;
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db, "SELECT value FROM ItemTable WHERE key = ?", -1, &stmt, nullptr) != SQLITE_OK)
    return {};
  sqlite3_bind_text(stmt, 1, key, -1, SQLITE_STATIC);
  if (sqlite3_step(stmt) == SQLITE_ROW) {
    const unsigned char* text = sqlite3_column_text(stmt, 0);
    if (text) value = reinterpret_cast<const char*>(text);
  }
  sqlite3_finalize(stmt);
  return UnquoteJsonString(value);
}

std::string SqliteReadOnlyUri(const std::wstring& path) {
  std::string utf8 = WideToUtf8(path);
  for (char& c : utf8) {
    if (c == '\\') c = '/';
  }
  // file:///C:/... partage le meme chemin que Cursor, donc le WAL non checkpointé
  // (session en cours). file:C:/... ne voit que l'ancien instantané.
  return "file:///" + utf8 + "?mode=ro";
}

bool ReadAuthFromSqlite(const std::wstring& sqlitePath, std::string& token, std::string& email,
                        std::string& membership) {
  token.clear();
  email.clear();
  membership.clear();
  if (!FileExists(sqlitePath)) return false;
  sqlite3* db = nullptr;
  std::string uri = SqliteReadOnlyUri(sqlitePath);
  if (sqlite3_open_v2(uri.c_str(), &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nullptr) != SQLITE_OK) {
    if (db) sqlite3_close(db);
    return false;
  }

  token = ExtractJwtToken(ReadSqliteItem(db, "cursorAuth/accessToken"));
  if (token.size() <= 20) {
    token.clear();
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT value FROM ItemTable WHERE key LIKE '%accessToken%' LIMIT 1", -1, &stmt,
                           nullptr) == SQLITE_OK) {
      if (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* text = sqlite3_column_text(stmt, 0);
        if (text) token = ExtractJwtToken(reinterpret_cast<const char*>(text));
      }
      sqlite3_finalize(stmt);
    }
  }

  email = ReadSqliteItem(db, "cursorAuth/cachedEmail");
  if (email.empty()) {
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT value FROM ItemTable WHERE key LIKE '%cachedEmail%' LIMIT 1", -1, &stmt,
                           nullptr) == SQLITE_OK) {
      if (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* text = sqlite3_column_text(stmt, 0);
        if (text) email = UnquoteJsonString(reinterpret_cast<const char*>(text));
      }
      sqlite3_finalize(stmt);
    }
  }

  membership = ReadSqliteItem(db, "cursorAuth/stripeMembershipType");
  sqlite3_close(db);
  return !token.empty() || !email.empty();
}

std::string ReadJsonStringKey(const std::string& raw, const std::string& key) {
  auto pos = raw.find(key);
  if (pos == std::string::npos) return {};
  pos = raw.find(':', pos);
  if (pos == std::string::npos) return {};
  pos = raw.find('"', pos);
  if (pos == std::string::npos) return {};
  auto end = raw.find('"', pos + 1);
  if (end == std::string::npos) return {};
  return raw.substr(pos + 1, end - pos - 1);
}

std::vector<unsigned char> Base64Decode(const std::string& in) {
  std::vector<unsigned char> out;
  int val = 0;
  int valb = -8;
  for (unsigned char c : in) {
    if (c == '=' || c == '\r' || c == '\n' || c == ' ') break;
    int d = -1;
    if (c >= 'A' && c <= 'Z') d = c - 'A';
    else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
    else if (c >= '0' && c <= '9') d = c - '0' + 52;
    else if (c == '+') d = 62;
    else if (c == '/') d = 63;
    else continue;
    val = (val << 6) + d;
    valb += 6;
    if (valb >= 0) {
      out.push_back((unsigned char)((val >> valb) & 0xFF));
      valb -= 8;
    }
  }
  return out;
}

std::wstring CursorLocalStatePath() {
  wchar_t appdata[MAX_PATH] = {};
  DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return {};
  return JoinPath(JoinPath(appdata, L"Cursor"), L"Local State");
}

std::string LoadOsCryptKey() {
  std::wstring path = CursorLocalStatePath();
  if (path.empty() || !FileExists(path)) return {};
  std::string raw = ReadFileUtf8(path);
  std::string b64 = ReadJsonStringKey(raw, "\"encrypted_key\"");
  if (b64.empty()) return {};
  auto enc = Base64Decode(b64);
  const char kDpapi[] = "DPAPI";
  if (enc.size() <= sizeof(kDpapi) - 1) return {};
  if (std::string(enc.begin(), enc.begin() + 5) != kDpapi) return {};

  DATA_BLOB in{};
  DATA_BLOB out{};
  in.cbData = (DWORD)(enc.size() - 5);
  in.pbData = enc.data() + 5;
  if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, 0, &out)) return {};
  std::string key(reinterpret_cast<char*>(out.pbData), out.cbData);
  LocalFree(out.pbData);
  return key;
}

bool AesGcmDecrypt(const std::string& key,
                   const unsigned char* nonce, ULONG nonceLen,
                   const unsigned char* cipher, ULONG cipherLen,
                   const unsigned char* tag, ULONG tagLen,
                   std::string& plain) {
  plain.clear();
  if (key.empty() || !nonce || !cipher || !tag || cipherLen == 0) return false;

  BCRYPT_ALG_HANDLE alg = nullptr;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) return false;

  NTSTATUS st = BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM,
                                  (ULONG)sizeof(BCRYPT_CHAIN_MODE_GCM), 0);
  if (st != 0) {
    BCryptCloseAlgorithmProvider(alg, 0);
    return false;
  }

  DWORD objLen = 0;
  DWORD cb = 0;
  st = BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objLen, sizeof(objLen), &cb, 0);
  if (st != 0 || objLen == 0) {
    BCryptCloseAlgorithmProvider(alg, 0);
    return false;
  }
  std::vector<UCHAR> keyObj(objLen);
  BCRYPT_KEY_HANDLE hkey = nullptr;
  st = BCryptGenerateSymmetricKey(alg, &hkey, keyObj.data(), objLen,
                                  (PUCHAR)key.data(), (ULONG)key.size(), 0);
  if (st != 0) {
    BCryptCloseAlgorithmProvider(alg, 0);
    return false;
  }

  std::vector<UCHAR> nonceCopy(nonce, nonce + nonceLen);
  std::vector<UCHAR> tagCopy(tag, tag + tagLen);
  BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
  BCRYPT_INIT_AUTH_MODE_INFO(info);
  info.pbNonce = nonceCopy.data();
  info.cbNonce = nonceLen;
  info.pbTag = tagCopy.data();
  info.cbTag = tagLen;

  plain.resize(cipherLen);
  ULONG written = 0;
  st = BCryptDecrypt(hkey, (PUCHAR)cipher, cipherLen, &info, nullptr, 0,
                     (PUCHAR)plain.data(), (ULONG)plain.size(), &written, 0);
  BCryptDestroyKey(hkey);
  BCryptCloseAlgorithmProvider(alg, 0);
  if (st != 0) {
    plain.clear();
    return false;
  }
  plain.resize(written);
  return true;
}

bool ReadAuthFromStorage(const std::wstring& storagePath, std::string& token, std::string& email,
                         std::string& membership) {
  token.clear();
  email.clear();
  membership.clear();
  if (!FileExists(storagePath)) return false;
  std::string raw = ReadFileUtf8(storagePath);
  if (raw.empty()) return false;
  token = ExtractJwtToken(ReadJsonStringKey(raw, "\"cursorAuth/accessToken\""));
  email = ReadJsonStringKey(raw, "\"cursorAuth/cachedEmail\"");
  membership = ReadJsonStringKey(raw, "\"cursorAuth/stripeMembershipType\"");
  return !token.empty() || !email.empty();
}

} // namespace

std::string DecodeStoredAuthToken(const std::string& stored, const std::string& aesKey) {
  std::string raw = ExtractJwtToken(stored);
  const std::string prefix = "cursor-safe-storage:v1:";
  if (raw.rfind(prefix, 0) != 0) return raw;

  std::string key = aesKey.empty() ? LoadOsCryptKey() : aesKey;
  if (key.size() != 32) return {};
  auto blob = Base64Decode(raw.substr(prefix.size()));
  if (blob.size() < 3 + 12 + 16) return {};
  if (!(blob[0] == 'v' && blob[1] == '1' && blob[2] == '0')) return {};

  const unsigned char* nonce = blob.data() + 3;
  const unsigned char* cipher = blob.data() + 15;
  ULONG cipherLen = (ULONG)(blob.size() - 15 - 16);
  const unsigned char* tag = blob.data() + blob.size() - 16;
  std::string plain;
  if (!AesGcmDecrypt(key, nonce, 12, cipher, cipherLen, tag, 16, plain)) return {};
  return ExtractJwtToken(plain);
}

std::string ExtractJwtToken(const std::string& value) {
  std::string raw = value;
  while (!raw.empty() && (raw.front() == ' ' || raw.front() == '\t' || raw.front() == '\n' || raw.front() == '\r' ||
                          raw.front() == '"'))
    raw.erase(raw.begin());
  while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\t' || raw.back() == '\n' || raw.back() == '\r' ||
                          raw.back() == '"'))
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

  std::string tok, email, membership;
  bool sealed = false;
  if (ReadAuthFromSqlite(sqlitePath, tok, email, membership) && !tok.empty()) {
    if (tok.find("cursor-safe-storage:") != std::string::npos) sealed = true;
    tok = DecodeStoredAuthToken(tok);
    if (!tok.empty()) {
      r.token = tok;
      r.email = email;
      r.membershipType = membership;
      r.source = "sqlite";
      return r;
    }
  }

  // Keep email/membership from sqlite even if token came from storage
  std::string emailSqlite = email;
  std::string membSqlite = membership;
  if (ReadAuthFromStorage(storagePath, tok, email, membership) && !tok.empty()) {
    if (tok.find("cursor-safe-storage:") != std::string::npos) sealed = true;
    tok = DecodeStoredAuthToken(tok);
    if (!tok.empty()) {
      r.token = tok;
      r.email = email.empty() ? emailSqlite : email;
      r.membershipType = membership.empty() ? membSqlite : membership;
      r.source = "storage";
      return r;
    }
  }

  if (!emailSqlite.empty()) r.email = emailSqlite;
  else if (!email.empty()) r.email = email;
  if (!membSqlite.empty()) r.membershipType = membSqlite;
  else if (!membership.empty()) r.membershipType = membership;

  r.source = "none";
  r.error = sealed
                ? "Token Cursor chiffre illisible. Ouvre Cursor connecte puis reessaie."
                : "Aucun token Cursor trouve. Ouvre Cursor connecte puis reessaie.";
  return r;
}

TokenResult GetLocalCursorToken() {
  return GetLocalCursorTokenFromPaths(GetCursorSqlitePath(), GetCursorStoragePath());
}
