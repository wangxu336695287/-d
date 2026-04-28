#include "CommandHandler.h"

#include <cctype>
#include <string>
#include <utility>
#include <vector>

namespace {
std::string Trim(const std::string& text) {
    std::size_t left = 0;
    while (left < text.size() && std::isspace(static_cast<unsigned char>(text[left])) != 0) {
        ++left;
    }

    std::size_t right = text.size();
    while (right > left && std::isspace(static_cast<unsigned char>(text[right - 1])) != 0) {
        --right;
    }

    return text.substr(left, right - left);
}

std::string CompactSpaces(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            continue;
        }
        out.push_back(ch);
    }
    return out;
}
} // namespace

CommandHandler::CommandHandler(std::string botId)
    : botId_(std::move(botId)) {}

std::string CommandHandler::NormalizeInput(const std::string& input) const {
    std::string text = Trim(input);
    if (botId_.empty()) {
        return text;
    }

    const std::vector<std::string> prefixes = {
        "<@!" + botId_ + ">",
        "<@" + botId_ + ">",
        "[CQ:at,qq=" + botId_ + "]"
    };

    for (const auto& prefix : prefixes) {
        if (text.rfind(prefix, 0) == 0) {
            return Trim(text.substr(prefix.size()));
        }
    }

    return text;
}

bool CommandHandler::TryHandle(const std::string& input, std::string& response) const {
    std::string prompt;
    if (TryExtractFeature1Prompt(input, prompt) && prompt.empty()) {
        response = "1";
        return true;
    }

    return false;
}

bool CommandHandler::TryExtractFeature1Prompt(const std::string& input, std::string& prompt) const {
    prompt.clear();
    const std::string normalized = NormalizeInput(input);
    if (normalized.empty()) {
        return false;
    }

    static const std::string kWithSlash = u8"/\u529F\u80FD1";
    static const std::string kWithoutSlash = u8"\u529F\u80FD1";

    const std::string compact = CompactSpaces(normalized);
    if (compact == kWithSlash || compact == kWithoutSlash) {
        return true;
    }

    const std::vector<std::string> prefixes = {kWithSlash, kWithoutSlash};
    for (const auto& prefix : prefixes) {
        if (normalized.rfind(prefix, 0) != 0) {
            continue;
        }

        if (normalized.size() == prefix.size()) {
            return true;
        }

        const unsigned char sep = static_cast<unsigned char>(normalized[prefix.size()]);
        if (std::isspace(sep) == 0) {
            continue;
        }

        prompt = Trim(normalized.substr(prefix.size()));
        return true;
    }

    return false;
}
