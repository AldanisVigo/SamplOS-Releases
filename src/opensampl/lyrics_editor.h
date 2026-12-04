// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <string_view>
#include <utility>

namespace opensampl_lyrics {
class Editor {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr size_t maxLength = 8192;
    explicit Editor(size_t capacity = maxLength) : limit(capacity) {}
    inline static constexpr std::array<std::string_view,9> keys {{
        ".,?!'-1", "abc2", "def3", "ghi4", "jkl5", "mno6", "pqrs7", "tuv8", "wxyz9"
    }};

    std::string text;
    size_t cursor = 0;
    bool uppercase = false;

    void reset(std::string value = {}) {
        text = std::move(value);
        cursor = text.size();
        uppercase = false;
        selectionAnchor = std::string::npos;
        clipboard.clear();
        commit();
    }

    static constexpr bool isKeyPad(int pad) {
        return pad >= 0 && pad < 12 && pad % 4 < 3;
    }

    void tapPad(int pad, Clock::time_point now, bool multiline = true) {
        // MPC pads are numbered bottom to top. The phone keypad fills the
        // lower-left 3 x 3, with editing keys along its top and right edges.
        if (isKeyPad(pad)) {
            tap((2 - pad / 4) * 3 + pad % 4, now);
            return;
        }
        switch (pad) {
            case 3: insert(' '); break;
            case 7: insert(multiline ? '\n' : '_'); break;
            case 11: erase(); break;
            case 12: move(-1); break;
            case 13: move(1); break;
            case 14: toggleCase(); break;
            case 15: insert('0'); break;
        }
    }

    void tap(int key, Clock::time_point now) {
        const auto letters = keys[size_t(key)];
        const bool cycling = pendingKey == key && now < deadline;
        if (cycling) {
            choice = (choice + 1) % letters.size();
            text[cursor - 1] = letter(letters[choice]);
        } else {
            if (!insert(letter(letters.front()))) return;
            pendingKey = key;
            choice = 0;
        }
        deadline = now + std::chrono::milliseconds(700);
    }

    bool insert(char character) {
        commit();
        const auto [first, last] = selection();
        if (text.size() - (last - first) >= limit) return false;
        eraseSelection();
        text.insert(cursor++, 1, character);
        return true;
    }

    void erase() {
        commit();
        if (eraseSelection()) return;
        const size_t end = cursor;
        move(-1);
        text.erase(cursor, end - cursor);
    }

    std::pair<size_t, size_t> selection() const {
        const size_t anchor = selectionAnchor == std::string::npos ? cursor : selectionAnchor;
        return {std::min(anchor, cursor), std::max(anchor, cursor)};
    }

    void copy() {
        commit();
        const auto [first, last] = selection();
        if (first < last) clipboard = text.substr(first, last - first);
    }

    void paste() {
        commit();
        if (clipboard.empty() || text.size() > limit || clipboard.size() > limit - text.size()) return;
        text.insert(cursor, clipboard);
        cursor += clipboard.size();
        selectionAnchor = std::string::npos;
    }

    void move(int delta, bool select = false) {
        if (delta == 0) return;
        commit();
        if (!select) selectionAnchor = std::string::npos;
        else if (selectionAnchor == std::string::npos) selectionAnchor = cursor;
        while (delta < 0 && cursor > 0) {
            do { --cursor; } while (cursor > 0 && continuation(text[cursor]));
            ++delta;
        }
        while (delta > 0 && cursor < text.size()) {
            do { ++cursor; } while (cursor < text.size() && continuation(text[cursor]));
            --delta;
        }
    }

    void toggleCase() { commit(); uppercase = !uppercase; }
    void commit() { pendingKey = -1; }

private:
    bool eraseSelection() {
        const auto [first, last] = selection();
        selectionAnchor = std::string::npos;
        if (first == last) return false;
        text.erase(first, last - first);
        cursor = first;
        return true;
    }

    size_t selectionAnchor = std::string::npos;
    std::string clipboard;
    static bool continuation(char byte) { return (static_cast<unsigned char>(byte) & 0xc0) == 0x80; }
    const size_t limit;
    char letter(char value) const {
        return uppercase && value >= 'a' && value <= 'z' ? char(value - 'a' + 'A') : value;
    }
    int pendingKey = -1;
    size_t choice = 0;
    Clock::time_point deadline {};
};
}
