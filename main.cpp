#include <windows.h>
#include <winhttp.h>
#include <iostream>
#include <fstream>
#include <string>
#include <vector>

// Функция для чтения файла в строку
std::string ReadFile(const std::string& filename) {
    std::ifstream file(filename, std::ios::binary | std::ios::ate);
    if (!file) {
        std::cerr << "Error opening " << filename << std::endl;
        return "";
    }
    std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    std::string buffer(size, '\0');
    if (!file.read(&buffer[0], size)) {
        std::cerr << "Error reading " << filename << std::endl;
        return "";
    }
    return buffer;
}

// Функция для записи строки в файл
void WriteFile(const std::string& filename, const std::string& content) {
    std::ofstream file(filename, std::ios::binary);
    if (!file) {
        std::cerr << "Error opening " << filename << " for writing" << std::endl;
        return;
    }
    file << content;
}

// Функция для очистки контрольных символов
std::string SanitizeInput(const std::string& input) {
    std::string out;
    out.reserve(input.size() * 2);
    for (unsigned char c : input) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[7];
                    buf[0] = '\\'; buf[1] = 'u'; buf[2] = '0'; buf[3] = '0';
                    const char hex[] = "0123456789abcdef";
                    buf[4] = hex[(c >> 4) & 0xF];
                    buf[5] = hex[c & 0xF];
                    buf[6] = '\0';
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

// Простой парсер для извлечения "content" из JSON-ответа
std::string ExtractContent(const std::string& json) {
    size_t start = json.find("\"content\":\"");
    if (start == std::string::npos) return "";
    start += 11;
    size_t end = json.find("\"", start);
    while (end != std::string::npos && json[end - 1] == '\\') {
        end = json.find("\"", end + 1);
    }
    if (end == std::string::npos) return "";
    return json.substr(start, end - start);
}

// Парсер для извлечения "output_text" из ответа OpenAI Responses API
std::string ExtractOutputText(const std::string& json) {
    auto skipws = [](const std::string& s, size_t i) -> size_t {
        while (i < s.size()) {
            char ch = s[i];
            if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') ++i; else break;
        }
        return i;
    };
    auto readStringAfterColon = [&](const std::string& s, size_t& i, std::string& out) -> bool {
        i = skipws(s, i);
        if (i >= s.size() || s[i] != ':') return false;
        ++i;
        i = skipws(s, i);
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        size_t start = i;
        size_t end = i;
        while (true) {
            end = s.find('"', end);
            if (end == std::string::npos) return false;
            size_t backslashes = 0;
            size_t j = end;
            while (j > start && s[j - 1] == '\\') { ++backslashes; --j; }
            if ((backslashes % 2) == 0) break;
            ++end;
        }
        out = s.substr(start, end - start);
        i = end + 1;
        return true;
    };
    auto findPropStringValue = [&](const std::string& name, size_t from, std::string& val, size_t& after) -> bool {
        std::string patt = "\"" + name + "\"";
        size_t p = json.find(patt, from);
        if (p == std::string::npos) return false;
        size_t i = p + patt.size();
        if (!readStringAfterColon(json, i, val)) return false;
        after = i;
        return true;
    };

    size_t pos = 0;
    while (true) {
        std::string tval; size_t after = 0;
        if (!findPropStringValue("type", pos, tval, after)) break;
        if (tval == "output_text") {
            std::string text; size_t afterText = 0;
            if (findPropStringValue("text", after, text, afterText)) return text;
        }
        pos = after;
    }
    return "";
}

static bool IsValidUtf8(const std::string& s) {
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0x80) == 0) { ++i; continue; }
        if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= n) return false;
            unsigned char c1 = (unsigned char)s[i + 1];
            if ((c1 & 0xC0) != 0x80) return false;
            i += 2; continue;
        }
        if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= n) return false;
            unsigned char c1 = (unsigned char)s[i + 1];
            unsigned char c2 = (unsigned char)s[i + 2];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) return false;
            i += 3; continue;
        }
        if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= n) return false;
            unsigned char c1 = (unsigned char)s[i + 1];
            unsigned char c2 = (unsigned char)s[i + 2];
            unsigned char c3 = (unsigned char)s[i + 3];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) return false;
            i += 4; continue;
        }
        return false;
    }
    return true;
}

std::string ToUtf8(const std::string& bytes) {
    if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF) {
        return bytes.substr(3);
    }
    if (bytes.size() >= 2 && (unsigned char)bytes[0] == 0xFF && (unsigned char)bytes[1] == 0xFE) {
        size_t wcharCount = (bytes.size() - 2) / 2;
        if (wcharCount == 0) return std::string();
        const wchar_t* wptr = reinterpret_cast<const wchar_t*>(bytes.data() + 2);
        int outLen = WideCharToMultiByte(CP_UTF8, 0, wptr, (int)wcharCount, NULL, 0, NULL, NULL);
        std::string out(outLen, 0);
        WideCharToMultiByte(CP_UTF8, 0, wptr, (int)wcharCount, &out[0], outLen, NULL, NULL);
        return out;
    }
    if (IsValidUtf8(bytes)) {
        return bytes;
    }
    int wlen = MultiByteToWideChar(CP_ACP, 0, bytes.data(), (int)bytes.size(), NULL, 0);
    if (wlen > 0) {
        std::wstring w(wlen, 0);
        MultiByteToWideChar(CP_ACP, 0, bytes.data(), (int)bytes.size(), &w[0], wlen);
        int outLen = WideCharToMultiByte(CP_UTF8, 0, w.data(), wlen, NULL, 0, NULL, NULL);
        std::string out(outLen, 0);
        WideCharToMultiByte(CP_UTF8, 0, w.data(), wlen, &out[0], outLen, NULL, NULL);
        return out;
    }
    return bytes;
}

std::string JsonUnescape(const std::string& s) {
    auto hexToInt = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
        if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
        return -1;
    };
    auto appendUtf8 = [](std::string& out, unsigned int cp) {
        if (cp <= 0x7F) {
            out.push_back((char)cp);
        } else if (cp <= 0x7FF) {
            out.push_back((char)(0xC0 | ((cp >> 6) & 0x1F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back((char)(0xE0 | ((cp >> 12) & 0x0F)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else {
            out.push_back((char)(0xF0 | ((cp >> 18) & 0x07)));
            out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        }
    };
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i++];
        if (c == '\\' && i < s.size()) {
            char esc = s[i++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (i + 4 <= s.size()) {
                        unsigned int code = 0; bool ok = true;
                        for (int k = 0; k < 4; ++k) {
                            int v = hexToInt(s[i + k]);
                            if (v < 0) { ok = false; break; }
                            code = (code << 4) | (unsigned int)v;
                        }
                        i += 4;
                        if (ok) {
                            if (code >= 0xD800 && code <= 0xDBFF) {
                                if (i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                                    i += 2;
                                    unsigned int low = 0; bool ok2 = true;
                                    for (int k = 0; k < 4; ++k) {
                                        int v = hexToInt(s[i + k]);
                                        if (v < 0) { ok2 = false; break; }
                                        low = (low << 4) | (unsigned int)v;
                                    }
                                    i += 4;
                                    if (ok2 && low >= 0xDC00 && low <= 0xDFFF) {
                                        unsigned int cp = 0x10000 + (((code - 0xD800) << 10) | (low - 0xDC00));
                                        appendUtf8(out, cp);
                                        break;
                                    } else {
                                        appendUtf8(out, 0xFFFD);
                                        break;
                                    }
                                } else {
                                    appendUtf8(out, 0xFFFD);
                                    break;
                                }
                            } else {
                                appendUtf8(out, code);
                                break;
                            }
                        }
                    }
                    out.push_back('u');
                    break;
                }
                default: out.push_back(esc); break;
            }
        } else {
            out.push_back((char)c);
        }
    }
    return out;
}

// Чтение переменной окружения в wide-строку
std::wstring GetEnvVarW(const wchar_t* name) {
    DWORD size = GetEnvironmentVariableW(name, NULL, 0);
    if (size == 0) return L"";
    std::vector<wchar_t> buf(size);
    if (GetEnvironmentVariableW(name, buf.data(), size) == 0) return L"";
    return std::wstring(buf.data());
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

    // Чтение и очистка запроса из input.txt
    std::string prompt = ReadFile("input.txt");
    if (prompt.empty()) return 1;
    prompt = ToUtf8(prompt);
    prompt = SanitizeInput(prompt);

    // Формирование JSON тела запроса для OpenAI Responses API
    std::string jsonBody = "{\"model\":\"gpt-5\",\"input\":\"" + prompt + "\"}";

    // Выводим тело запроса для визуальной проверки
    std::cout << "Request JSON: " << jsonBody << std::endl;

    HINTERNET hSession = WinHttpOpen(L"WinHTTP Example/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        std::cerr << "WinHttpOpen failed: " << GetLastError() << std::endl;
        return 1;
    }

    HINTERNET hConnect = WinHttpConnect(hSession, L"api.openai.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        std::cerr << "WinHttpConnect failed: " << GetLastError() << std::endl;
        WinHttpCloseHandle(hSession);
        return 1;
    }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"POST", L"/v1/responses", NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        std::cerr << "WinHttpOpenRequest failed: " << GetLastError() << std::endl;
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 1;
    }

    std::wstring headers = L"Content-Type: application/json; charset=utf-8\r\nAuthorization: Bearer " + VALUE + L"\r\n";
    if (!WinHttpAddRequestHeaders(hRequest, headers.c_str(), (ULONG)-1L, WINHTTP_ADDREQ_FLAG_ADD)) {
        std::cerr << "WinHttpAddRequestHeaders failed: " << GetLastError() << std::endl;
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 1;
    }

    if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, (LPVOID)jsonBody.c_str(), (DWORD)jsonBody.length(), (DWORD)jsonBody.length(), 0)) {
        std::cerr << "WinHttpSendRequest failed: " << GetLastError() << std::endl;
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 1;
    }

    if (!WinHttpReceiveResponse(hRequest, NULL)) {
        std::cerr << "WinHttpReceiveResponse failed: " << GetLastError() << std::endl;
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return 1;
    }

    // Читаем код статуса HTTP
    DWORD statusCode = 0;
    DWORD codeSize = sizeof(statusCode);
    if (!WinHttpQueryHeaders(hRequest,
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX,
                             &statusCode,
                             &codeSize,
                             WINHTTP_NO_HEADER_INDEX)) {
        std::cerr << "WinHttpQueryHeaders (status code) failed: " << GetLastError() << std::endl;
    }

    std::string response;
    DWORD dwSize = 0;
    DWORD dwDownloaded = 0;
    do {
        if (!WinHttpQueryDataAvailable(hRequest, &dwSize)) {
            std::cerr << "WinHttpQueryDataAvailable failed: " << GetLastError() << std::endl;
            break;
        }
        if (!dwSize) break;

        std::vector<char> buffer(dwSize + 1, 0);
        if (!WinHttpReadData(hRequest, (LPVOID)buffer.data(), dwSize, &dwDownloaded)) {
            std::cerr << "WinHttpReadData failed: " << GetLastError() << std::endl;
            break;
        }
        response.append(buffer.data(), dwDownloaded);
    } while (dwSize > 0);

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    if (statusCode != 200) {
        std::cerr << "HTTP status: " << statusCode << "; body: " << response << std::endl;
        WriteFile("output.txt", response);
        return 1;
    }

    std::string content = ExtractOutputText(response);
    if (content.empty()) {
        content = ExtractContent(response);
    }
    if (content.empty()) {
        std::cerr << "Failed to extract content from response: " << response << std::endl;
        return 1;
    }
    content = JsonUnescape(content);
    WriteFile("output.txt", content);

    std::cout << "Response saved to output.txt" << std::endl;
    return 0;
}

