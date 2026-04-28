#pragma once

#include "CommandHandler.h"

#include <boost/asio/ip/tcp.hpp>

#include <string>

// LlmHttpClient handles:
// 1) HTTP call to LLM API.
// 2) One websocket session loop.
class LlmHttpClient {
public:
    // host/port/target/apiKey are LLM endpoint settings.
    // botId is used by command parser to strip @mention prefix.
    LlmHttpClient(std::string host,
        std::string port,
        std::string target,
        std::string apiKey,
        std::string botId);

    // Synchronous LLM call. Returns answer text or an error text.
    std::string Ask(const std::string& prompt) const;

    // Handle one accepted websocket connection.
    void HandleSession(boost::asio::ip::tcp::socket socket);

private:
    CommandHandler commandHandler_;
    std::string host_;
    std::string port_;
    std::string target_;
    std::string apiKey_;
};