#pragma once

#include <chrono>
#include <functional>
#include <linux/input.h>
#include <set>
#include <utility>
#include <vector>

/*
 * Controller chord detector used for runtime mode switching.
 *
 * The daemon owns the physical evdev node through EVIOCGRAB, so hotkeys are
 * detected from the same event stream that is being forwarded. SELECT is the
 * modifier; holding it together with one action key for hotkey_hold_ms triggers
 * a switch:
 *
 *   SELECT + A  -> xbox
 *   SELECT + B  -> ds4
 */
enum class SwitchAction {
    None,
    Xbox,
    Ds4,
};

class HotkeyDetector {
  public:
    using Callback = std::function<void(SwitchAction)>;

    HotkeyDetector(bool enabled, int holdMs);

    void setCallback(Callback callback) { callback_ = std::move(callback); }
    bool feed(unsigned short type, unsigned short code, int value);
    bool checkTimeout();
    int timeoutMs(int fallbackMs) const;
    bool triggered() const { return triggered_; }
    std::vector<unsigned short> suppressedCodes() const;
    void reset();

  private:
    bool isTracked(unsigned short code) const;
    bool isAction(unsigned short code) const;
    SwitchAction actionFor(unsigned short code) const;
    void trigger();

    bool enabled_;
    int holdMs_;
    Callback callback_;

    std::set<unsigned short> down_;
    std::set<unsigned short> suppressed_;
    unsigned short candidate_ = 0;
    std::chrono::steady_clock::time_point candidateSince_{};
    bool triggered_ = false;
};
