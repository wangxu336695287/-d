#pragma once

#include <cstddef>
#include <deque>
#include <list>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

class LRUManager {
public:
    struct ChatMessage {
        std::string role;
        std::string content;
    };

    LRUManager(std::size_t maxUsers, std::size_t maxMessagesPerUser);

    std::vector<ChatMessage> GetContext(const std::string& userKey) const;
    void AddUserMessage(const std::string& userKey, const std::string& content);
    void AddAssistantMessage(const std::string& userKey, const std::string& content);

private:
    struct UserContext {
        std::deque<ChatMessage> messages;
        std::list<std::string>::iterator lruIt;
    };

    void TouchLocked(const std::string& userKey);
    void InsertMessageLocked(const std::string& userKey, const ChatMessage& message);

    std::size_t maxUsers_;
    std::size_t maxMessagesPerUser_;

    mutable std::mutex mutex_;
    std::unordered_map<std::string, UserContext> users_;
    std::list<std::string> lruOrder_;
};

