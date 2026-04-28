#include "LRUManager.h"

#include <utility>

LRUManager::LRUManager(std::size_t maxUsers, std::size_t maxMessagesPerUser)
    : maxUsers_(maxUsers), maxMessagesPerUser_(maxMessagesPerUser) {}

std::vector<LRUManager::ChatMessage> LRUManager::GetContext(const std::string& userKey) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = users_.find(userKey);
    if (it == users_.end()) {
        return {};
    }
    return std::vector<ChatMessage>(it->second.messages.begin(), it->second.messages.end());
}

void LRUManager::AddUserMessage(const std::string& userKey, const std::string& content) {
    if (userKey.empty() || content.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    InsertMessageLocked(userKey, ChatMessage{"user", content});
}

void LRUManager::AddAssistantMessage(const std::string& userKey, const std::string& content) {
    if (userKey.empty() || content.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    InsertMessageLocked(userKey, ChatMessage{"assistant", content});
}

void LRUManager::TouchLocked(const std::string& userKey) {
    auto it = users_.find(userKey);
    if (it == users_.end()) {
        return;
    }
    lruOrder_.erase(it->second.lruIt);
    lruOrder_.push_front(userKey);
    it->second.lruIt = lruOrder_.begin();
}

void LRUManager::InsertMessageLocked(const std::string& userKey, const ChatMessage& message) {
    auto it = users_.find(userKey);
    if (it == users_.end()) {
        lruOrder_.push_front(userKey);
        UserContext ctx;
        ctx.lruIt = lruOrder_.begin();
        it = users_.emplace(userKey, std::move(ctx)).first;
    } else {
        TouchLocked(userKey);
    }

    auto& msgs = it->second.messages;
    msgs.push_back(message);
    while (msgs.size() > maxMessagesPerUser_) {
        msgs.pop_front();
    }

    while (users_.size() > maxUsers_) {
        const std::string& evictKey = lruOrder_.back();
        users_.erase(evictKey);
        lruOrder_.pop_back();
    }
}

