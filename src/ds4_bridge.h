#pragma once

#include <array>
#include <linux/input.h>
#include <linux/uhid.h>
#include <string>
#include <vector>

class HotkeyDetector;

/*
 * Ds4Bridge presents the AIR X physical gamepad to Android as a virtual
 * DualShock 4 (054c:09cc, USB bus) through /dev/uhid. The kernel hid-sony
 * driver binds it and produces a real evdev + hidraw device, which PS Remote
 * Play accepts as a standard controller.
 *
 * Interface mirrors XboxProxy so ControllerSwitcher can drive either mode
 * through the same code path. Additional uhidFd() lets the main poll loop
 * service UHID_GET_REPORT (calibration) and UHID_START/OUTPUT events.
 */
class Ds4Bridge {
  public:
    Ds4Bridge() = default;
    ~Ds4Bridge();

    Ds4Bridge(const Ds4Bridge&) = delete;
    Ds4Bridge& operator=(const Ds4Bridge&) = delete;

    bool openPhysical(const std::string& devnode);
    bool createVirtualDevices(const std::string& controllerName, bool preserveBackKey);
    bool processEvents();
    void stop();
    void setHotkeyDetector(HotkeyDetector* detector) { hotkey_ = detector; }
    void releaseKeys(const std::vector<unsigned short>& codes);

    int physicalFd() const { return physicalFd_; }
    int uhidFd() const { return uhidFd_; }
    /* created() = UHID device exists (may still be probing). */
    bool created() const { return uhidFd_ >= 0; }

  private:
    struct AbsRange {
        int minimum = 0;
        int maximum = 0;
        bool valid = false;
    };

    bool drainUhid();
    bool handleUhidEvent(const struct ::uhid_event& event);
    void answerGetReport(const struct ::uhid_event& request);
    void answerSetReport(const struct ::uhid_event& request);
    /* Relay hid-sony rumble output reports to the AIR X body vibrator via the
     * kernel FF API (EVIOCSFF + EV_FF play), bypassing Android's VibratorManager.
     * reportHint is the report id from UHID_OUTPUT[0] or SET_REPORT.rnum. */
    void handleRumble(unsigned char reportHint, const unsigned char* data, std::size_t size);
    void stopRumble();
    bool forwardEvent(unsigned short type, unsigned short code, int value);
    void submitReport();
    void resetReport();
    bool readAbsRanges();
    unsigned char scaleToByte(int value, const AbsRange& range) const;

    static unsigned char hatFromStick(int hatX, int hatY);

    int physicalFd_ = -1;
    int uhidFd_ = -1;
    int extraKeysFd_ = -1;
    int vibratorFd_ = -1;
    int rumbleEffectId_ = -1;
    /* Last uploaded rumble magnitudes — avoid re-uploading an identical effect
     * on every game frame. */
    unsigned char lastWeak_ = 0;
    unsigned char lastStrong_ = 0;
    bool rumbleActive_ = false;
    long long lastRumbleLogMs_ = -1;
    bool grabbed_ = false;
    bool uhidStarted_ = false;
    bool extraKeysCreated_ = false;
    bool extraKeysPendingSync_ = false;

    std::array<unsigned char, 64> report_{};
    unsigned char frameCounter_ = 0;

    int hatX_ = 0;
    int hatY_ = 0;

    AbsRange lxRange_;
    AbsRange lyRange_;
    AbsRange rxRange_;
    AbsRange ryRange_;
    AbsRange l2Range_;
    AbsRange r2Range_;

    HotkeyDetector* hotkey_ = nullptr;
};
