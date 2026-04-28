#pragma once

#include "CommandHandler.h"
#include "LRUManager.h"

#include <json/json.h>
#include <windows.h>
#include <winhttp.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

class QqWsBot {
public:
    QqWsBot(std::string appId, std::string appSecret, std::string botId, bool useSandbox, std::string deepseekApiKey);

    // Run forever with reconnect loop.
    void Run();

private:
    struct WsRoute {
        std::wstring host;
        std::wstring path;
        INTERNET_PORT port = 443;
        bool secure = true;
    };

    bool EnsureAccessToken(std::string& errMsg);
    bool RequestAccessToken(std::string& errMsg);
    bool GetGatewayUrl(std::string& gatewayUrl, std::string& errMsg);

    bool RunOneGatewaySession(const std::string& gatewayUrl, std::string& errMsg);
    bool ParseWsUrl(const std::string& url, WsRoute& route, std::string& errMsg) const;

    bool SendByEvent(const Json::Value& data, const std::string& content, int msgSeq, std::string& errMsg);
    bool SendChannelMessage(const std::string& channelId, const std::string& msgId, int msgSeq, const std::string& content, std::string& errMsg);
    bool SendGroupMessage(const std::string& groupOpenId, const std::string& msgId, int msgSeq, const std::string& content, std::string& errMsg);
    bool SendC2CMessage(const std::string& userOpenId, const std::string& msgId, int msgSeq, const std::string& content, std::string& errMsg);
    std::string AskDeepSeek(const std::string& userKey, const std::string& prompt, std::string& errMsg);

    bool HttpRequestJson(const std::wstring& method,
        const std::wstring& host,
        INTERNET_PORT port,
        const std::wstring& path,
        bool secure,
        const std::string& bodyUtf8,
        const std::vector<std::wstring>& extraHeaders,
        int& statusCode,
        std::string& responseUtf8,
        std::string& errMsg) const;

    static std::wstring Utf8ToWide(const std::string& text);
    static std::string WideToUtf8(const std::wstring& text);
    static std::string ExtractUserKeyFromEvent(const Json::Value& data);

    static std::string BuildIdentifyPayload(const std::string& accessToken);
    static bool ExtractMessageContentFromDispatch(const Json::Value& payload, std::string& content, Json::Value& data);

    std::string appId_;
    std::string appSecret_;
    std::string apiHost_;
    std::string deepseekApiKey_;
    LRUManager lruManager_;

    CommandHandler commandHandler_;

    mutable std::mutex tokenMutex_;
    std::string accessToken_;
    long long tokenExpireAtSec_ = 0;

    std::atomic<int> seq_{0};
};
