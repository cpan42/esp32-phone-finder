#pragma once
#include <stdint.h>
#include <string.h>

namespace finder {
constexpr int capacity = 8;
constexpr uint32_t windowMs = 30000;
constexpr uint32_t quietMs = 3000;
struct Phone {
    char name[49];
    char key[81];
    uint32_t code;
};
struct Directory {
    Phone phones[capacity];
    int byCode(uint32_t code) const {
        for (int i = 0; i < capacity; ++i)
            if (code && phones[i].code == code && phones[i].name[0]) return i;
        return -1;
    }
    int freeSlot() const {
        for (int i = 0; i < capacity; ++i)
            if (!phones[i].name[0]) return i;
        return -1;
    }
};
inline bool validKey(const char *key) {
    if (!*key || strlen(key) > 80) return false;
    for (; *key; ++key) {
        char c = *key;
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'z') &&
            !(c >= 'A' && c <= 'Z') && c != '_' && c != '-') return false;
    }
    return true;
}
enum class Action { Ignore, Bind, Conflict, Ring };
struct Decision {
    Action action;
    int index;
};

class Receiver {
    int target = -1;
    uint32_t start = 0;
    uint32_t last[capacity] = {};
    bool seen[capacity] = {};
public:
    int learning() const { return target; }
    void cancel() { target = -1; }
    bool begin(const Directory &dir, int id, uint32_t now) {
        if (target >= 0 || id < 0 || id >= capacity ||
            !dir.phones[id].name[0] || dir.phones[id].code) return false;
        target = id;
        start = now;
        return true;
    }
    uint32_t remaining(uint32_t now) const {
        const uint32_t elapsed = now - start;
        return target >= 0 && elapsed < windowMs ? windowMs - elapsed : 0;
    }
    bool expire(uint32_t now) {
        if (target < 0 || remaining(now)) return false;
        cancel();
        return true;
    }
    Decision receive(const Directory &dir, uint32_t code, unsigned bits,
                     unsigned protocol, uint32_t now) {
        expire(now);
        if (!code || code > 0xffffff || bits != 24 || protocol != 1)
            return {Action::Ignore, -1};
        int id = dir.byCode(code);
        if (target >= 0 && id < 0) {
            id = target;
            cancel();
            seen[id] = true;
            last[id] = now;
            return {Action::Bind, id};
        }
        if (id < 0) return {Action::Ignore, -1};
        // Slide the quiet interval on every frame, including a held button.
        const bool suppressed = seen[id] && now - last[id] < quietMs;
        seen[id] = true;
        last[id] = now;
        if (target >= 0) return {Action::Conflict, id};
        return {suppressed ? Action::Ignore : Action::Ring, id};
    }
};
}  // namespace finder
