#include "hotkey.h"

#include <algorithm>
#include <utility>

namespace {

constexpr unsigned short kModifier = BTN_SELECT;

}  // namespace

HotkeyDetector::HotkeyDetector(bool enabled, int holdMs)
    : enabled_(enabled), holdMs_(holdMs) {}

bool HotkeyDetector::isTracked(unsigned short code) const {
    return code == kModifier || isAction(code);
}

bool HotkeyDetector::isAction(unsigned short code) const {
    return code == BTN_SOUTH || code == BTN_EAST;
}

SwitchAction HotkeyDetector::actionFor(unsigned short code) const {
    /* User-selected order: A -> xbox, B -> ds4. */
    return code == BTN_SOUTH ? SwitchAction::Xbox : SwitchAction::Ds4;
}

std::vector<unsigned short> HotkeyDetector::suppressedCodes() const {
    return std::vector<unsigned short>(suppressed_.begin(), suppressed_.end());
}

void HotkeyDetector::reset() {
    down_.clear();
    suppressed_.clear();
    candidate_ = 0;
    triggered_ = false;
}

void HotkeyDetector::trigger() {
    if (candidate_ == 0 || !down_.count(kModifier) || !down_.count(candidate_)) return;
    const SwitchAction action = actionFor(candidate_);
    /* Every chord key currently held is consumed until released. The caller
     * uses this list to emit synthetic key-up events to the outgoing bridge,
     * so games never see a stuck button after the device is replaced. */
    suppressed_ = down_;
    candidate_ = 0;
    triggered_ = true;
    if (callback_) callback_(action);
}

bool HotkeyDetector::feed(unsigned short type, unsigned short code, int value) {
    if (!enabled_ || type != EV_KEY || !isTracked(code)) return false;
    const bool pressed = value != 0;

    if (triggered_) {
        if (pressed) down_.insert(code);
        else {
            down_.erase(code);
            suppressed_.erase(code);
        }
        if (suppressed_.empty()) {
            /* Wait for the modifier to be released too before arming again. */
            if (!down_.count(kModifier)) triggered_ = false;
        }
        return true;
    }

    if (pressed) {
        if (!down_.insert(code).second) return false; /* key repeat */
        if (code == kModifier) {
            if (candidate_ == 0) {
                for (unsigned short action : {BTN_SOUTH, BTN_EAST}) {
                    if (down_.count(action) != 0) {
                        candidate_ = action;
                        candidateSince_ = std::chrono::steady_clock::now();
                        break;
                    }
                }
            }
        } else if (down_.count(kModifier) != 0 && candidate_ == 0) {
            candidate_ = code;
            candidateSince_ = std::chrono::steady_clock::now();
        }
        return false;
    }

    if (down_.erase(code) == 0) return false;
    if (code == candidate_) candidate_ = 0;
    return false;
}

bool HotkeyDetector::checkTimeout() {
    if (!enabled_ || triggered_ || candidate_ == 0) return false;
    if (!down_.count(kModifier) || !down_.count(candidate_)) {
        candidate_ = 0;
        return false;
    }
    const auto elapsed = std::chrono::steady_clock::now() - candidateSince_;
    if (elapsed >= std::chrono::milliseconds(holdMs_)) {
        trigger();
        return triggered_;
    }
    return false;
}

int HotkeyDetector::timeoutMs(int fallbackMs) const {
    if (!enabled_ || triggered_ || candidate_ == 0) return fallbackMs;
    const auto elapsed = std::chrono::steady_clock::now() - candidateSince_;
    const int remaining = holdMs_ - static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    return std::clamp(remaining, 0, fallbackMs);
}
