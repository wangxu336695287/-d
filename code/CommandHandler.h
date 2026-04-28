#pragma once

#include <string>

// CommandHandler handles slash command matching.
// Current command:
// - /功能1  ->  1
class CommandHandler {
public:
    explicit CommandHandler(std::string botId = "");

    // Returns true when input is "/功能1 [prompt]" command.
    // prompt can be empty when only command name is provided.
    bool TryExtractFeature1Prompt(const std::string& input, std::string& prompt) const;

    // Returns true when a command is matched and response is filled.
    bool TryHandle(const std::string& input, std::string& response) const;

private:
    std::string NormalizeInput(const std::string& input) const;
    std::string botId_;
};
