#include "QqWsBot.h"

#include <json/json.h>
#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace {
constexpr wchar_t kTokenHost[] = L"bots.qq.com";
constexpr wchar_t kTokenPath[] = L"/app/getAppAccessToken";
constexpr int kIntentGroupMessages = (1 << 25);
constexpr int kIntentGuildAtMessage = (1 << 30);
constexpr int kIntentDirectMessages = (1 << 12);
constexpr int kAllIntents = kIntentGroupMessages | kIntentGuildAtMessage | kIntentDirectMessages;
} // namespace

QqWsBot::QqWsBot(std::string appId, std::string appSecret, std::string botId, bool useSandbox, std::string deepseekApiKey)
    : appId_(std::move(appId)),
      appSecret_(std::move(appSecret)),
      apiHost_(useSandbox ? "sandbox.api.sgroup.qq.com" : "api.sgroup.qq.com"),
      deepseekApiKey_(std::move(deepseekApiKey)),
      lruManager_(1000, 20),
      commandHandler_(std::move(botId)) {}

void QqWsBot::Run() {
    if (appId_.empty() || appSecret_.empty()) {
        std::cerr << "QQ_APP_ID or QQ_APP_SECRET is empty, gateway mode not started." << std::endl;
        return;
    }

    std::cout << "QQ websocket gateway bot running..." << std::endl;

    for (;;) {
        std::string err;
        if (!EnsureAccessToken(err)) {
            std::cerr << "token error: " << err << std::endl;
            std::this_thread::sleep_for(std::chrono::seconds(3));
            continue;
        }

        std::string gatewayUrl;
        if (!GetGatewayUrl(gatewayUrl, err)) {
            std::cerr << "get gateway url failed: " << err << std::endl;
            std::this_thread::sleep_for(std::chrono::seconds(3));
            continue;
        }

        if (!RunOneGatewaySession(gatewayUrl, err)) {
            std::cerr << "gateway session ended: " << err << std::endl;
        }
        std::this_thread::sleep_for(std::chrono::seconds(2));
    }
}

bool QqWsBot::EnsureAccessToken(std::string& errMsg) {
    const auto now = std::chrono::system_clock::now();
    const auto nowSec = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    {
        std::lock_guard<std::mutex> lock(tokenMutex_);
        if (!accessToken_.empty() && nowSec + 60 < tokenExpireAtSec_) {
            return true;
        }
    }
    return RequestAccessToken(errMsg);
}

bool QqWsBot::RequestAccessToken(std::string& errMsg) {
    Json::Value req;
    req["appId"] = appId_;
    req["clientSecret"] = appSecret_;
    Json::FastWriter writer;

    int status = 0;
    std::string rsp;
    std::vector<std::wstring> headers = {L"Content-Type: application/json"};
    if (!HttpRequestJson(L"POST", kTokenHost, INTERNET_DEFAULT_HTTPS_PORT, kTokenPath, true,
            writer.write(req), headers, status, rsp, errMsg)) {
        return false;
    }
    if (status < 200 || status >= 300) {
        errMsg = "http=" + std::to_string(status) + ", body=" + rsp;
        return false;
    }

    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(rsp, root)) {
        errMsg = "parse token json failed";
        return false;
    }

    // Compatibility:
    // 1) {"code":0,"message":"ok","access_token":"...","expires_in":"..."}
    // 2) {"access_token":"...","expires_in":"..."}
    // If "code" exists and is non-zero -> fail.
    if (root.isMember("code")) {
        int code = -1;
        if (root["code"].isInt()) {
            code = root["code"].asInt();
        }
        else if (root["code"].isString()) {
            code = std::atoi(root["code"].asCString());
        }
        if (code != 0) {
            const std::string msg = root.get("message", root.get("msg", "")).asString();
            errMsg = "token api code=" + std::to_string(code) + ", message=" + msg + ", body=" + rsp;
            return false;
        }
    }

    const std::string token = root.get("access_token", root.get("accessToken", "")).asString();
    long long expiresIn = 0;
    if (root["expires_in"].isString()) {
        expiresIn = _strtoi64(root["expires_in"].asCString(), nullptr, 10);
    }
    else if (root["expiresIn"].isString()) {
        expiresIn = _strtoi64(root["expiresIn"].asCString(), nullptr, 10);
    }
    else {
        expiresIn = static_cast<long long>(root.get("expires_in", root.get("expiresIn", 0)).asInt());
    }
    if (token.empty() || expiresIn <= 0) {
        errMsg = "invalid token response, body=" + rsp;
        return false;
    }

    const auto now = std::chrono::system_clock::now();
    const auto nowSec = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();

    std::lock_guard<std::mutex> lock(tokenMutex_);
    accessToken_ = token;
    tokenExpireAtSec_ = nowSec + expiresIn;
    return true;
}

bool QqWsBot::GetGatewayUrl(std::string& gatewayUrl, std::string& errMsg) {
    std::string token;
    {
        std::lock_guard<std::mutex> lock(tokenMutex_);
        token = accessToken_;
    }

    int status = 0;
    std::string rsp;
    std::vector<std::wstring> headers = {
        L"Authorization: QQBot " + Utf8ToWide(token),
        L"X-Union-Appid: " + Utf8ToWide(appId_),
        L"User-Agent: qgroup-aichat-cpp/1.0"
    };
    const std::wstring host = Utf8ToWide(apiHost_);
    if (!HttpRequestJson(L"GET", host, INTERNET_DEFAULT_HTTPS_PORT, L"/gateway/bot", true,
            "", headers, status, rsp, errMsg)) {
        return false;
    }
    if (status < 200 || status >= 300) {
        errMsg = "http=" + std::to_string(status) + ", body=" + rsp;
        return false;
    }

    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(rsp, root)) {
        errMsg = "parse gateway json failed";
        return false;
    }
    gatewayUrl = root.get("url", "").asString();
    if (gatewayUrl.empty()) {
        errMsg = "gateway url is empty";
        return false;
    }
    return true;
}

bool QqWsBot::RunOneGatewaySession(const std::string& gatewayUrl, std::string& errMsg) {
    WsRoute route;
    if (!ParseWsUrl(gatewayUrl, route, errMsg)) {
        return false;
    }

    HINTERNET hSession = WinHttpOpen(L"qgroup-aichat/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        errMsg = "WinHttpOpen failed";
        return false;
    }

    HINTERNET hConnect = WinHttpConnect(hSession, route.host.c_str(), route.port, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        errMsg = "WinHttpConnect failed";
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect,
        L"GET",
        route.path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        route.secure ? WINHTTP_FLAG_SECURE : 0);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errMsg = "WinHttpOpenRequest failed";
        return false;
    }

    std::string token;
    {
        std::lock_guard<std::mutex> lock(tokenMutex_);
        token = accessToken_;
    }
    WinHttpAddRequestHeaders(hRequest, (L"Authorization: QQBot " + Utf8ToWide(token)).c_str(), -1L, WINHTTP_ADDREQ_FLAG_ADD);
    WinHttpAddRequestHeaders(hRequest, (L"X-Union-Appid: " + Utf8ToWide(appId_)).c_str(), -1L, WINHTTP_ADDREQ_FLAG_ADD);

    if (!WinHttpSetOption(hRequest, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errMsg = "set websocket upgrade failed";
        return false;
    }

    if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errMsg = "WinHttpSendRequest failed";
        return false;
    }
    if (!WinHttpReceiveResponse(hRequest, nullptr)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errMsg = "WinHttpReceiveResponse failed";
        return false;
    }

    HINTERNET hWebSocket = WinHttpWebSocketCompleteUpgrade(hRequest, 0);
    WinHttpCloseHandle(hRequest);
    if (!hWebSocket) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errMsg = "websocket upgrade failed";
        return false;
    }

    std::mutex sendMutex;
    std::atomic<bool> running{true};
    std::thread heartbeatThread;
    int heartbeatIntervalMs = 0;

    auto sendText = [&](const std::string& text) -> bool {
        std::lock_guard<std::mutex> lock(sendMutex);
        const DWORD len = static_cast<DWORD>(text.size());
        return WinHttpWebSocketSend(hWebSocket, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
                   reinterpret_cast<PVOID>(const_cast<char*>(text.data())), len) == NO_ERROR;
    };

    auto sendIdentify = [&]() -> bool {
        return sendText(BuildIdentifyPayload(token));
    };

    auto startHeartbeat = [&]() {
        if (heartbeatIntervalMs <= 0 || heartbeatThread.joinable()) {
            return;
        }
        heartbeatThread = std::thread([&]() {
            while (running.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(heartbeatIntervalMs));
                Json::Value hb;
                hb["op"] = 1;
                hb["d"] = seq_.load();
                Json::FastWriter writer;
                if (!sendText(writer.write(hb))) {
                    running.store(false);
                    break;
                }
            }
        });
    };

    bool needReconnect = false;
    while (running.load()) {
        std::string msg;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE type = WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE;
        while (running.load()) {
            DWORD bytesRead = 0;
            char buffer[8192];
            const DWORD err = WinHttpWebSocketReceive(hWebSocket, buffer, sizeof(buffer), &bytesRead, &type);
            if (err != NO_ERROR) {
                running.store(false);
                errMsg = "websocket receive failed";
                break;
            }
            if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
                running.store(false);
                break;
            }
            if (type == WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE ||
                type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) {
                continue;
            }
            msg.append(buffer, buffer + bytesRead);
            if (type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
                break;
            }
        }
        if (!running.load()) {
            break;
        }

        Json::Value payload;
        Json::Reader reader;
        if (!reader.parse(msg, payload) || !payload.isObject()) {
            continue;
        }

        if (payload["s"].isInt()) {
            seq_.store(payload["s"].asInt());
        }
        const int op = payload.get("op", -1).asInt();
        if (op == 10) {
            heartbeatIntervalMs = payload["d"].get("heartbeat_interval", 0).asInt();
            startHeartbeat();
            if (!sendIdentify()) {
                errMsg = "send identify failed";
                running.store(false);
                break;
            }
            continue;
        }
        if (op == 11) {
            continue;
        }
        if (op == 7 || op == 9) {
            needReconnect = true;
            running.store(false);
            break;
        }
        if (op != 0) {
            continue;
        }

        std::string content;
        Json::Value eventData;
        if (!ExtractMessageContentFromDispatch(payload, content, eventData)) {
            continue;
        }

        std::string prompt;
        if (!commandHandler_.TryExtractFeature1Prompt(content, prompt)) {
            continue;
        }

        std::string thinkingErr;
        if (!SendByEvent(eventData, "鎬濊€冧腑...", 1, thinkingErr)) {
            std::cerr << "send thinking failed: " << thinkingErr << std::endl;
            continue;
        }

        const Json::Value eventDataCopy = eventData;
        const std::string userKey = ExtractUserKeyFromEvent(eventData);
        std::thread([this, eventDataCopy, prompt, userKey]() {
            std::string llmErr;
            std::string finalReply;
            if (prompt.empty()) {
                finalReply = "璇峰湪 /鍔熻兘1 鍚庤緭鍏ラ棶棰橈紝渚嬪锛?鍔熻兘1 浣犲ソ";
            }
            else {
                finalReply = AskDeepSeek(userKey, prompt, llmErr);
                if (!llmErr.empty()) {
                    finalReply = "澶фā鍨嬭皟鐢ㄥけ璐ワ細" + llmErr;
                }
            }

            std::string sendErr;
            if (!SendByEvent(eventDataCopy, finalReply, 2, sendErr)) {
                std::cerr << "send async reply failed: " << sendErr << std::endl;
            }
        }).detach();
    }

    running.store(false);
    if (heartbeatThread.joinable()) {
        heartbeatThread.join();
    }
    WinHttpWebSocketClose(hWebSocket, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
    WinHttpCloseHandle(hWebSocket);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    if (needReconnect) {
        errMsg = "server requested reconnect";
    }
    return false;
}

bool QqWsBot::ParseWsUrl(const std::string& url, WsRoute& route, std::string& errMsg) const {
    std::string normalized = url;
    // WinHttpCrackUrl doesn't reliably parse ws/wss schemes on some systems.
    // Map ws->http and wss->https for parsing only.
    if (normalized.rfind("wss://", 0) == 0) {
        normalized.replace(0, 6, "https://");
    }
    else if (normalized.rfind("ws://", 0) == 0) {
        normalized.replace(0, 5, "http://");
    }

    const std::wstring wurl = Utf8ToWide(normalized);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = static_cast<DWORD>(-1);
    uc.dwHostNameLength = static_cast<DWORD>(-1);
    uc.dwUrlPathLength = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
        errMsg = "WinHttpCrackUrl failed, url=" + url;
        return false;
    }

    route.host.assign(uc.lpszHostName, uc.dwHostNameLength);
    route.port = uc.nPort;
    route.path.assign(uc.lpszUrlPath ? uc.lpszUrlPath : L"/", uc.dwUrlPathLength);
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength > 0) {
        route.path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (route.path.empty()) {
        route.path = L"/";
    }

    std::wstring lower = Utf8ToWide(url);
    std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
    route.secure = (lower.rfind(L"wss://", 0) == 0) || (uc.nScheme == INTERNET_SCHEME_HTTPS);
    if (route.port == 0) {
        route.port = route.secure ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
    }
    return true;
}

bool QqWsBot::SendByEvent(const Json::Value& data, const std::string& content, int msgSeq, std::string& errMsg) {
    const std::string msgId = data.get("id", "").asString();
    const std::string groupOpenId = data.get("group_openid", "").asString();
    if (!groupOpenId.empty()) {
        return SendGroupMessage(groupOpenId, msgId, msgSeq, content, errMsg);
    }

    const std::string channelId = data.get("channel_id", "").asString();
    if (!channelId.empty()) {
        return SendChannelMessage(channelId, msgId, msgSeq, content, errMsg);
    }

    const std::string userId = data["author"].get("id", "").asString();
    if (!userId.empty()) {
        return SendC2CMessage(userId, msgId, msgSeq, content, errMsg);
    }

    errMsg = "no target field (group_openid/channel_id/author.id)";
    return false;
}

bool QqWsBot::SendChannelMessage(const std::string& channelId, const std::string& msgId, int msgSeq, const std::string& content, std::string& errMsg) {
    if (!EnsureAccessToken(errMsg)) {
        return false;
    }

    Json::Value body;
    body["content"] = content;
    body["msg_type"] = 0;
    if (!msgId.empty()) {
        body["msg_id"] = msgId;
        if (msgSeq > 0) {
            body["msg_seq"] = msgSeq;
        }
    }
    Json::FastWriter writer;

    int status = 0;
    std::string rsp;
    std::string token;
    {
        std::lock_guard<std::mutex> lock(tokenMutex_);
        token = accessToken_;
    }
    std::vector<std::wstring> headers = {
        L"Authorization: QQBot " + Utf8ToWide(token),
        L"X-Union-Appid: " + Utf8ToWide(appId_),
        L"Content-Type: application/json"
    };
    if (!HttpRequestJson(L"POST", Utf8ToWide(apiHost_), INTERNET_DEFAULT_HTTPS_PORT,
            Utf8ToWide("/channels/" + channelId + "/messages"), true,
            writer.write(body), headers, status, rsp, errMsg)) {
        return false;
    }
    if (status < 200 || status >= 300) {
        errMsg = "channel send failed, http=" + std::to_string(status) + ", body=" + rsp;
        return false;
    }
    return true;
}

bool QqWsBot::SendGroupMessage(const std::string& groupOpenId, const std::string& msgId, int msgSeq, const std::string& content, std::string& errMsg) {
    if (!EnsureAccessToken(errMsg)) {
        return false;
    }

    Json::Value body;
    body["content"] = content;
    body["msg_type"] = 0;
    if (!msgId.empty()) {
        body["msg_id"] = msgId;
        if (msgSeq > 0) {
            body["msg_seq"] = msgSeq;
        }
    }
    Json::FastWriter writer;

    int status = 0;
    std::string rsp;
    std::string token;
    {
        std::lock_guard<std::mutex> lock(tokenMutex_);
        token = accessToken_;
    }
    std::vector<std::wstring> headers = {
        L"Authorization: QQBot " + Utf8ToWide(token),
        L"X-Union-Appid: " + Utf8ToWide(appId_),
        L"Content-Type: application/json"
    };
    if (!HttpRequestJson(L"POST", Utf8ToWide(apiHost_), INTERNET_DEFAULT_HTTPS_PORT,
            Utf8ToWide("/v2/groups/" + groupOpenId + "/messages"), true,
            writer.write(body), headers, status, rsp, errMsg)) {
        return false;
    }
    if (status < 200 || status >= 300) {
        errMsg = "group send failed, http=" + std::to_string(status) + ", body=" + rsp;
        return false;
    }
    return true;
}

bool QqWsBot::SendC2CMessage(const std::string& userOpenId, const std::string& msgId, int msgSeq, const std::string& content, std::string& errMsg) {
    if (!EnsureAccessToken(errMsg)) {
        return false;
    }

    Json::Value body;
    body["content"] = content;
    body["msg_type"] = 0;
    if (!msgId.empty()) {
        body["msg_id"] = msgId;
        if (msgSeq > 0) {
            body["msg_seq"] = msgSeq;
        }
    }
    Json::FastWriter writer;

    int status = 0;
    std::string rsp;
    std::string token;
    {
        std::lock_guard<std::mutex> lock(tokenMutex_);
        token = accessToken_;
    }
    std::vector<std::wstring> headers = {
        L"Authorization: QQBot " + Utf8ToWide(token),
        L"X-Union-Appid: " + Utf8ToWide(appId_),
        L"Content-Type: application/json"
    };
    if (!HttpRequestJson(L"POST", Utf8ToWide(apiHost_), INTERNET_DEFAULT_HTTPS_PORT,
            Utf8ToWide("/v2/users/" + userOpenId + "/messages"), true,
            writer.write(body), headers, status, rsp, errMsg)) {
        return false;
    }
    if (status < 200 || status >= 300) {
        errMsg = "c2c send failed, http=" + std::to_string(status) + ", body=" + rsp;
        return false;
    }
    return true;
}

bool QqWsBot::HttpRequestJson(const std::wstring& method,
    const std::wstring& host,
    INTERNET_PORT port,
    const std::wstring& path,
    bool secure,
    const std::string& bodyUtf8,
    const std::vector<std::wstring>& extraHeaders,
    int& statusCode,
    std::string& responseUtf8,
    std::string& errMsg) const {
    statusCode = 0;
    responseUtf8.clear();

    HINTERNET hSession = WinHttpOpen(L"qgroup-aichat/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        errMsg = "WinHttpOpen failed";
        return false;
    }

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        errMsg = "WinHttpConnect failed";
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect,
        method.c_str(),
        path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        secure ? WINHTTP_FLAG_SECURE : 0);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errMsg = "WinHttpOpenRequest failed";
        return false;
    }

    for (const auto& h : extraHeaders) {
        WinHttpAddRequestHeaders(hRequest, h.c_str(), static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD);
    }

    const BOOL sendOk = WinHttpSendRequest(hRequest,
        WINHTTP_NO_ADDITIONAL_HEADERS,
        0,
        bodyUtf8.empty() ? WINHTTP_NO_REQUEST_DATA : reinterpret_cast<LPVOID>(const_cast<char*>(bodyUtf8.data())),
        static_cast<DWORD>(bodyUtf8.size()),
        static_cast<DWORD>(bodyUtf8.size()),
        0);
    if (!sendOk) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errMsg = "WinHttpSendRequest failed";
        return false;
    }

    if (!WinHttpReceiveResponse(hRequest, nullptr)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errMsg = "WinHttpReceiveResponse failed";
        return false;
    }

    DWORD code = 0;
    DWORD len = sizeof(code);
    WinHttpQueryHeaders(hRequest,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &code,
        &len,
        WINHTTP_NO_HEADER_INDEX);
    statusCode = static_cast<int>(code);

    std::string body;
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &avail)) {
            break;
        }
        if (avail == 0) {
            break;
        }
        std::vector<char> buf(avail);
        DWORD read = 0;
        if (!WinHttpReadData(hRequest, buf.data(), avail, &read)) {
            break;
        }
        body.append(buf.data(), read);
    }
    responseUtf8 = body;

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return true;
}

std::string QqWsBot::AskDeepSeek(const std::string& userKey, const std::string& prompt, std::string& errMsg) {
    errMsg.clear();
    if (deepseekApiKey_.empty()) {
        errMsg = "DEEPSEEK_API_KEY is empty";
        return "";
    }

    lruManager_.AddUserMessage(userKey, prompt);
    const auto context = lruManager_.GetContext(userKey);

    Json::Value payload;
    payload["model"] = "deepseek-chat";
    payload["stream"] = false;

    Json::Value systemMessage;
    systemMessage["role"] = "system";
    systemMessage["content"] =
        u8"你是QQ机器人助手。历史对话仅用于理解用户表达习惯与偏好，不是当前问题的最终依据。"
        u8"请优先回答当前这一次用户问题；当历史内容与当前问题冲突时，以当前问题为准。"
        u8"不要无依据地复述历史结论。";
    payload["messages"].append(systemMessage);

    for (const auto& msg : context) {
        Json::Value message;
        message["role"] = msg.role;
        message["content"] = msg.content;
        payload["messages"].append(message);
    }

    Json::FastWriter writer;
    int status = 0;
    std::string rsp;
    std::vector<std::wstring> headers = {
        L"Authorization: Bearer " + Utf8ToWide(deepseekApiKey_),
        L"Content-Type: application/json"
    };
    if (!HttpRequestJson(L"POST", L"api.deepseek.com", INTERNET_DEFAULT_HTTPS_PORT,
            L"/chat/completions", true, writer.write(payload), headers, status, rsp, errMsg)) {
        return "";
    }
    if (status < 200 || status >= 300) {
        errMsg = "http=" + std::to_string(status) + ", body=" + rsp;
        return "";
    }

    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(rsp, root)) {
        errMsg = "parse deepseek response failed";
        return "";
    }

    const Json::Value& choices = root["choices"];
    if (!choices.isArray() || choices.size() == 0) {
        errMsg = "deepseek response has no choices";
        return "";
    }
    const Json::Value& content = choices[0u]["message"]["content"];
    if (!content.isString()) {
        errMsg = "deepseek response has no message.content";
        return "";
    }
    const std::string answer = content.asString();
    lruManager_.AddAssistantMessage(userKey, answer);
    return answer;
}

std::string QqWsBot::ExtractUserKeyFromEvent(const Json::Value& data) {
    if (!data.isObject()) {
        return "";
    }
    std::string key = data["author"].get("id", "").asString();
    if (!key.empty()) {
        return "author:" + key;
    }
    key = data["author"].get("member_openid", "").asString();
    if (!key.empty()) {
        return "member_openid:" + key;
    }
    key = data.get("user_openid", "").asString();
    if (!key.empty()) {
        return "user_openid:" + key;
    }
    key = data.get("group_openid", "").asString();
    if (!key.empty()) {
        return "group_openid:" + key;
    }
    return "";
}

std::wstring QqWsBot::Utf8ToWide(const std::string& text) {
    if (text.empty()) {
        return L"";
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
    if (!out.empty() && out.back() == L'\0') {
        out.pop_back();
    }
    return out;
}

std::string QqWsBot::WideToUtf8(const std::wstring& text) {
    if (text.empty()) {
        return "";
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), size, nullptr, nullptr);
    if (!out.empty() && out.back() == '\0') {
        out.pop_back();
    }
    return out;
}

std::string QqWsBot::BuildIdentifyPayload(const std::string& accessToken) {
    Json::Value root;
    root["op"] = 2;

    Json::Value d;
    d["token"] = "QQBot " + accessToken;
    d["intents"] = kAllIntents;

    Json::Value shard(Json::arrayValue);
    shard.append(0);
    shard.append(1);
    d["shard"] = shard;

    Json::Value properties;
    properties["$os"] = "windows";
    properties["$browser"] = "qgroup_aichat";
    properties["$device"] = "qgroup_aichat";
    d["properties"] = properties;

    root["d"] = d;
    Json::FastWriter writer;
    return writer.write(root);
}

bool QqWsBot::ExtractMessageContentFromDispatch(const Json::Value& payload, std::string& content, Json::Value& data) {
    if (!payload.isObject()) {
        return false;
    }
    const std::string t = payload.get("t", "").asString();
    if (t != "GROUP_AT_MESSAGE_CREATE" &&
        t != "AT_MESSAGE_CREATE" &&
        t != "DIRECT_MESSAGE_CREATE" &&
        t != "C2C_MESSAGE_CREATE") {
        return false;
    }

    const Json::Value& d = payload["d"];
    if (!d.isObject()) {
        return false;
    }
    const Json::Value& contentNode = d["content"];
    if (!contentNode.isString()) {
        return false;
    }

    content = contentNode.asString();
    data = d;
    return true;
}
