#include "LLmHttpClient.h"
#include "QqWsBot.h"

#include <boost/asio.hpp>

#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

namespace asio = boost::asio;
using tcp = asio::ip::tcp;

std::string GetEnvOrDefault(const char* key, const char* fallback) {
    char* value = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&value, &len, key) == 0 && value != nullptr) {
        std::string result(value);
        free(value);
        return result;
    }
    return fallback;
}

int main() {
    try {
        const std::string qqAppId = GetEnvOrDefault("QQ_APP_ID", "");
        const std::string qqAppSecret = GetEnvOrDefault("QQ_APP_SECRET", "");
        const std::string botId = GetEnvOrDefault("QQ_BOT_ID", "");
        const std::string qqUseSandbox = GetEnvOrDefault("QQ_USE_SANDBOX", "1");
        const std::string deepseekApiKey = GetEnvOrDefault("DEEPSEEK_API_KEY", "");
        const bool useSandbox = (qqUseSandbox != "0");

        // Preferred path: official QQ websocket gateway mode.
        if (!qqAppId.empty() && !qqAppSecret.empty()) {
            QqWsBot bot(qqAppId, qqAppSecret, botId, useSandbox, deepseekApiKey);
            bot.Run();
            return 0;
        }

        // Fallback path: local websocket server mode for local debugging.
        const auto address = asio::ip::make_address("0.0.0.0");
        constexpr unsigned short port = 8080;

        const std::string llmHost = GetEnvOrDefault("LLM_HOST", "127.0.0.1");
        const std::string llmPort = GetEnvOrDefault("LLM_PORT", "8000");
        const std::string llmTarget = GetEnvOrDefault("LLM_TARGET", "/v1/chat/completions");
        const std::string llmApiKey = GetEnvOrDefault("LLM_API_KEY", "");

        auto llmClient = std::make_shared<LlmHttpClient>(llmHost, llmPort, llmTarget, llmApiKey, botId);

        asio::io_context ioc{1};
        tcp::acceptor acceptor(ioc, {address, port});

        std::cout << "WebSocket server running..." << std::endl;

        for (;;) {
            tcp::socket socket(ioc);
            acceptor.accept(socket);
            std::thread([llmClient](tcp::socket s) {
                llmClient->HandleSession(std::move(s));
            }, std::move(socket)).detach();
        }
    }
    catch (const std::exception& ex) {
        std::cerr << "Fatal error: " << ex.what() << std::endl;
        return 1;
    }
}
