// Резервный вариант для старого MinGW / Code::Blocks: WinINet вместо WinHTTP.
// Сборка: g++ -std=gnu++98 -Wall -O2 main2.cpp -o openai_wininet.exe -lwininet
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif

#include <windows.h>
#include <wininet.h>
#include <iostream>
#include <fstream>
#include <string>
#include <vector>

static std::string ReadFile(const std::string& filename) {
    std::ifstream file(filename.c_str(), std::ios::binary | std::ios::ate);
    if (!file) { std::cerr << "Error opening " << filename << std::endl; return ""; }
    std::streamsize size = file.tellg();
    if (size <= 0) return "";
    file.seekg(0, std::ios::beg);
    std::string buffer((size_t)size, '\0');
    if (!file.read(&buffer[0], size)) { std::cerr << "Error reading " << filename << std::endl; return ""; }
    return buffer;
}

static bool WriteFile(const std::string& filename, const std::string& content) {
    std::ofstream file(filename.c_str(), std::ios::binary);
    if (!file) { std::cerr << "Error opening " << filename << " for writing" << std::endl; return false; }
    file.write(content.data(), (std::streamsize)content.size());
    return file.good();
}

static bool IsValidUtf8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = (unsigned char)s[i]; size_t count = 0;
        if ((c & 0x80) == 0) { ++i; continue; }
        if ((c & 0xE0) == 0xC0) count = 1;
        else if ((c & 0xF0) == 0xE0) count = 2;
        else if ((c & 0xF8) == 0xF0) count = 3;
        else return false;
        if (i + count >= s.size()) return false;
        for (size_t j = 1; j <= count; ++j) if (((unsigned char)s[i + j] & 0xC0) != 0x80) return false;
        i += count + 1;
    }
    return true;
}

static std::string ToUtf8(const std::string& bytes) {
    if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF) return bytes.substr(3);
    if (bytes.size() >= 2 && (unsigned char)bytes[0] == 0xFF && (unsigned char)bytes[1] == 0xFE) {
        size_t count = (bytes.size() - 2) / 2;
        if (!count) return "";
        std::vector<wchar_t> wide(count);
        for (size_t i = 0; i < count; ++i) wide[i] = (wchar_t)((unsigned char)bytes[2 + i * 2] | ((unsigned char)bytes[3 + i * 2] << 8));
        int len = WideCharToMultiByte(CP_UTF8, 0, &wide[0], (int)count, 0, 0, 0, 0);
        if (len <= 0) return "";
        std::string out((size_t)len, '\0');
        WideCharToMultiByte(CP_UTF8, 0, &wide[0], (int)count, &out[0], len, 0, 0);
        return out;
    }
    if (IsValidUtf8(bytes)) return bytes;
    if (bytes.empty()) return bytes;
    int wlen = MultiByteToWideChar(CP_ACP, 0, bytes.data(), (int)bytes.size(), 0, 0);
    if (wlen <= 0) return bytes;
    std::vector<wchar_t> wide((size_t)wlen);
    MultiByteToWideChar(CP_ACP, 0, bytes.data(), (int)bytes.size(), &wide[0], wlen);
    int len = WideCharToMultiByte(CP_UTF8, 0, &wide[0], wlen, 0, 0, 0, 0);
    if (len <= 0) return bytes;
    std::string out((size_t)len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, &wide[0], wlen, &out[0], len, 0, 0);
    return out;
}

static std::string JsonEscape(const std::string& input) {
    const char hex[] = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < input.size(); ++i) {
        unsigned char c = (unsigned char)input[i];
        switch (c) {
            case '"': out += "\\\""; break; case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break; case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break; case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) { out += "\\u00"; out += hex[(c >> 4) & 15]; out += hex[c & 15]; }
                else out += (char)c;
        }
    }
    return out;
}

static size_t SkipWhitespace(const std::string& s, size_t pos) {
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\n' || s[pos] == '\r' || s[pos] == '\t')) ++pos;
    return pos;
}

static bool ReadJsonStringValue(const std::string& s, size_t& pos, std::string& value) {
    pos = SkipWhitespace(s, pos);
    if (pos >= s.size() || s[pos++] != ':') return false;
    pos = SkipWhitespace(s, pos);
    if (pos >= s.size() || s[pos++] != '"') return false;
    size_t start = pos;
    while (pos < s.size()) {
        if (s[pos] == '"') {
            size_t slashes = 0, j = pos;
            while (j > start && s[--j] == '\\') ++slashes;
            if (!(slashes % 2)) { value = s.substr(start, pos - start); ++pos; return true; }
        }
        ++pos;
    }
    return false;
}

static int HexToInt(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return 10 + ch - 'a';
    if (ch >= 'A' && ch <= 'F') return 10 + ch - 'A';
    return -1;
}

static void AppendUtf8(std::string& out, unsigned int cp) {
    if (cp <= 0x7F) out.push_back((char)cp);
    else if (cp <= 0x7FF) { out.push_back((char)(0xC0 | (cp >> 6))); out.push_back((char)(0x80 | (cp & 63))); }
    else if (cp <= 0xFFFF) { out.push_back((char)(0xE0 | (cp >> 12))); out.push_back((char)(0x80 | ((cp >> 6) & 63))); out.push_back((char)(0x80 | (cp & 63))); }
    else { out.push_back((char)(0xF0 | (cp >> 18))); out.push_back((char)(0x80 | ((cp >> 12) & 63))); out.push_back((char)(0x80 | ((cp >> 6) & 63))); out.push_back((char)(0x80 | (cp & 63))); }
}

static std::string JsonUnescape(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\') { out += s[i]; continue; }
        if (++i >= s.size()) break;
        char e = s[i];
        if (e == 'n') out += '\n'; else if (e == 'r') out += '\r'; else if (e == 't') out += '\t';
        else if (e == 'b') out += '\b'; else if (e == 'f') out += '\f';
        else if (e == 'u' && i + 4 < s.size()) {
            unsigned int code = 0; bool ok = true;
            for (int j = 1; j <= 4; ++j) { int x = HexToInt(s[i + j]); if (x < 0) ok = false; else code = (code << 4) | x; }
            if (ok) {
                i += 4;
                if (code >= 0xD800 && code <= 0xDBFF && i + 6 < s.size() && s[i + 1] == '\\' && s[i + 2] == 'u') {
                    unsigned int low = 0; bool lowOk = true;
                    for (int j = 3; j <= 6; ++j) { int x = HexToInt(s[i + j]); if (x < 0) lowOk = false; else low = (low << 4) | x; }
                    if (lowOk && low >= 0xDC00 && low <= 0xDFFF) { AppendUtf8(out, 0x10000 + ((code - 0xD800) << 10) + low - 0xDC00); i += 6; }
                    else AppendUtf8(out, 0xFFFD);
                } else if (code >= 0xD800 && code <= 0xDFFF) AppendUtf8(out, 0xFFFD);
                else AppendUtf8(out, code);
            } else out += 'u';
        } else out += e;
    }
    return out;
}

static std::string ExtractOutputText(const std::string& json) {
    size_t pos = 0;
    while ((pos = json.find("\"type\"", pos)) != std::string::npos) {
        size_t afterType = pos + 6; std::string type;
        if (!ReadJsonStringValue(json, afterType, type)) { ++pos; continue; }
        if (type == "output_text") {
            size_t textPos = json.find("\"text\"", afterType); std::string text;
            if (textPos != std::string::npos && ReadJsonStringValue(json, textPos += 6, text)) return text;
        }
        pos = afterType;
    }
    return "";
}

static std::wstring GetEnvVarW(const wchar_t* name) {
    DWORD len = GetEnvironmentVariableW(name, 0, 0);
    if (!len) return L"";
    std::vector<wchar_t> value((size_t)len);
    return GetEnvironmentVariableW(name, &value[0], len) ? std::wstring(&value[0]) : L"";
}

static void CloseHandles(HINTERNET request, HINTERNET connect, HINTERNET session) {
    if (request) InternetCloseHandle(request);
    if (connect) InternetCloseHandle(connect);
    if (session) InternetCloseHandle(session);
}

int main() {
    std::wstring VALUE0 = L"sk-proj-8D-";
    std::wstring VALUE1 = L"rCokqHJgnqA6rBsvzKd2uB8NhfRTSkUnoJ86gfXa9zwwG7lu3";
    std::wstring VALUE2 = L"-qe9NH9rfE4CKHBxEc8kx-T3BlbkFJpXwoTdrfDEyEYf0aWNt7_";
    std::wstring VALUE3 = L"BaGHmAsqqnvkCHlibBmxG_W4_bSh9SoN07P9VDA5JPc7oUbl6bnUA";
    std::wstring VALUE = VALUE0 + VALUE1 + VALUE2 + VALUE3;
    if (VALUE.empty()) {
        std::cerr << "OPENAI_API_KEY is not set" << std::endl;
        return 1;
    }
    std::wstring apiKey = VALUE;
    if (apiKey.empty()) { std::cerr << "OPENAI_API_KEY is not set." << std::endl; return 1; }
    std::string prompt = ReadFile("input.txt");
    if (prompt.empty()) { std::cerr << "input.txt is empty" << std::endl; return 1; }
    std::string jsonBody = "{\"model\":\"gpt-6-astra\",\"input\":\"" + JsonEscape(ToUtf8(prompt)) + "\"}";

    HINTERNET session = InternetOpenW(L"OpenAI C++ WinINet client/1.0", INTERNET_OPEN_TYPE_PRECONFIG, 0, 0, 0);
    if (!session) { std::cerr << "InternetOpen failed: " << GetLastError() << std::endl; return 1; }
    HINTERNET connect = InternetConnectW(session, L"api.openai.com", INTERNET_DEFAULT_HTTPS_PORT, 0, 0, INTERNET_SERVICE_HTTP, 0, 0);
    HINTERNET request = connect ? HttpOpenRequestW(connect, L"POST", L"/v1/responses", 0, 0, 0, INTERNET_FLAG_SECURE | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE, 0) : 0;
    if (!request) { std::cerr << "Cannot create WinINet request: " << GetLastError() << std::endl; CloseHandles(0, connect, session); return 1; }

    std::wstring headers = L"Content-Type: application/json; charset=utf-8\r\nAuthorization: Bearer " + apiKey + L"\r\n";
    // Для Unicode-версии HttpSendRequest нельзя передавать -1 как длину заголовков.
    if (!HttpSendRequestW(request, headers.c_str(), (DWORD)headers.size(), (LPVOID)jsonBody.data(), (DWORD)jsonBody.size())) {
        std::cerr << "HttpSendRequest failed: " << GetLastError() << std::endl; CloseHandles(request, connect, session); return 1;
    }

    DWORD status = 0, statusSize = sizeof(status);
    HttpQueryInfoW(request, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &statusSize, 0);
    std::string response;
    char buffer[4096]; DWORD downloaded = 0;
    while (InternetReadFile(request, buffer, sizeof(buffer), &downloaded) && downloaded) response.append(buffer, downloaded);
    CloseHandles(request, connect, session);
    if (status < 200 || status >= 300) { std::cerr << "HTTP " << status << ": " << response << std::endl; WriteFile("output.txt", response); return 1; }
    std::string content = ExtractOutputText(response);
    if (content.empty()) { std::cerr << "No output_text in response: " << response << std::endl; return 1; }
    if (!WriteFile("output.txt", JsonUnescape(content))) return 1;
    std::cout << "Response saved to output.txt" << std::endl;
    return 0;
}
