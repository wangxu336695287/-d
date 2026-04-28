#include "LLmHttpClient.h"

#include <boost/asio.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/version.hpp>
#include <boost/beast/websocket.hpp>
#include <json/json.h>

#include <iostream>
#include <string>
#include <utility>

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using tcp = asio::ip::tcp;

namespace {
// If input is a json event payload, extract d.content as command text.
bool TryExtractContentFromEvent(const std::string& raw, std::string& content) {
    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(raw, root)) {
        return false;
    }
    if (!root.isObject()) {
        return false;
    }
    const Json::Value& data = root["d"];
    if (!data.isObject()) {
        return false;
    }
    const Json::Value& contentNode = data["content"];
    if (!contentNode.isString()) {
        return false;
    }
    content = contentNode.asString();
    return true;
}
} // namespace

LlmHttpClient::LlmHttpClient(std::string host,
    std::string port,
    std::string target,
    std::string apiKey,
    std::string botId)
    : commandHandler_(std::move(botId)),
      host_(std::move(host)),
      port_(std::move(port)),
      target_(std::move(target)),
      apiKey_(std::move(apiKey)) {}

std::string LlmHttpClient::Ask(const std::string& prompt) const {
    try {
        asio::io_context ioc;
        tcp::resolver resolver(ioc);
        beast::tcp_stream stream(ioc);

        const auto results = resolver.resolve(host_, port_);
        stream.connect(results);

        Json::Value payload;
        payload["model"] = "deepseek-v4-flash";
        //payload["model"] = "deepseek-v4-pro";
        payload["stream"] = false;
        Json::Value message;
        message["role"] = "user";
        message["content"] = prompt;
        payload["messages"].append(message);
        
        Json::FastWriter writer;
        const std::string body = writer.write(payload);

        http::request<http::string_body> req{http::verb::post, target_, 11};
        req.set(http::field::host, host_);
        req.set(http::field::user_agent, BOOST_BEAST_VERSION_STRING);
        req.set(http::field::content_type, "application/json");
        if (!apiKey_.empty()) {
            req.set(http::field::authorization, "Bearer " + apiKey_);
        }
        req.body() = body;
        req.prepare_payload();
        http::write(stream, req);

        beast::flat_buffer buffer;
        http::response<http::string_body> res;
        http::read(stream, buffer, res);

        beast::error_code ec;
        stream.socket().shutdown(tcp::socket::shutdown_both, ec);

        if (res.result_int() >= 400) {
            return "LLM API HTTP error " + std::to_string(res.result_int()) + ": " + res.body();
        }

        Json::Value root;
        Json::Reader reader;
        if (reader.parse(res.body(), root)) {
            const Json::Value& choices = root["choices"];
            if (choices.isArray() && choices.size() > 0) {
                const Json::Value& content = choices[0u]["message"]["content"];
                if (content.isString()) {
                    return content.asString();
                }
            }
        }

        return res.body();
    }
    catch (const std::exception& ex) {
        return std::string("LLM request failed: ") + ex.what();
    }
}

void LlmHttpClient::HandleSession(tcp::socket socket) {
    try {
        websocket::stream<tcp::socket> ws(std::move(socket));
        ws.accept();

        std::cout << "WebSocket connected" << std::endl;

        for (;;) {
            beast::flat_buffer buffer;
            ws.read(buffer);

            const std::string rawText = beast::buffers_to_string(buffer.data());
            std::cout << "Received: " << rawText << std::endl;

            std::string inputText = rawText;
            TryExtractContentFromEvent(rawText, inputText);

            std::string response;
            if (commandHandler_.TryHandle(inputText, response)) {
                ws.text(ws.got_text());
                ws.write(asio::buffer(response));
                continue;
            }

            response = inputText;
            if (inputText.rfind("/ask ", 0) == 0) {
                response = Ask(inputText.substr(5));
            }

            ws.text(ws.got_text());
            ws.write(asio::buffer(response));
        }
    }
    catch (const beast::system_error& se) {
        if (se.code() != websocket::error::closed) {
            std::cerr << "WebSocket error: " << se.code().message() << std::endl;
        }
    }
    catch (const std::exception& ex) {
        std::cerr << "Session exception: " << ex.what() << std::endl;
    }
}