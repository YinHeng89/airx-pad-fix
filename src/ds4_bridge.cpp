#include "ds4_bridge.h"

#include "hotkey.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <dirent.h>
#include <linux/uhid.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <utility>

namespace {

constexpr const char* kUhidPath = "/dev/uhid";
constexpr const char* kUinputPath = "/dev/uinput";
constexpr const char* kInputDirectory = "/dev/input";
constexpr unsigned short kVendor = 0x054c;
constexpr unsigned short kProduct = 0x09cc; /* DualShock 4 v2 */

void bridgeLog(const char* level, const char* message) {
    std::fprintf(stderr, "airxpadfixd[%s][ds4]: %s\n", level, message);
    std::fflush(stderr);
}

void bridgeLogError(const char* operation) {
    std::fprintf(stderr, "airxpadfixd[ERROR][ds4]: %s failed: %s\n", operation,
                 std::strerror(errno));
    std::fflush(stderr);
}

/* Timestamped log for the rumble path so game-triggered vibration can be
 * correlated with on-screen events during diagnosis. */
void rumbleLog(const char* level, const char* format, ...) {
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(
                            now.time_since_epoch())
                            .count() %
                        1000;
    struct tm localTime {};
    ::localtime_r(&seconds, &localTime);
    std::fprintf(stderr, "airxpadfixd[%s][rumble] %02d:%02d:%02d.%03lld ",
                 level, localTime.tm_hour, localTime.tm_min, localTime.tm_sec,
                 static_cast<long long>(millis));
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
    std::fprintf(stderr, "\n");
    std::fflush(stderr);
}

long long nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

/* DualShock 4 USB HID report descriptor (identical to the verified PoC). */
const unsigned char kDs4ReportDescriptor[] = {
    0x05, 0x01, 0x09, 0x05, 0xa1, 0x01, 0x85, 0x01,
    0x09, 0x30, 0x09, 0x31, 0x09, 0x32, 0x09, 0x35,
    0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x04, 0x81, 0x02,
    0x09, 0x39, 0x15, 0x00, 0x25, 0x07, 0x35, 0x00,
    0x46, 0x3b, 0x01, 0x65, 0x14, 0x75, 0x04, 0x95, 0x01, 0x81, 0x42,
    0x65, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x0e,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x0e, 0x81, 0x02,
    0x06, 0x00, 0xff, 0x09, 0x20, 0x75, 0x06, 0x95, 0x01, 0x81, 0x02,
    0x05, 0x01, 0x09, 0x33, 0x09, 0x34,
    0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x02, 0x81, 0x02,
    0x06, 0x00, 0xff, 0x09, 0x21, 0x95, 0x36, 0x75, 0x08, 0x81, 0x02,
    0x85, 0x05, 0x09, 0x22, 0x95, 0x1f, 0x91, 0x02, 0xc0,
};

bool setEventBit(int fd, unsigned long request, int value, const char* operation) {
    if (::ioctl(fd, request, value) == 0) return true;
    bridgeLogError(operation);
    return false;
}

bool emitEvent(int fd, unsigned short type, unsigned short code, int value) {
    struct input_event event {};
    event.type = type;
    event.code = code;
    event.value = value;
    return ::write(fd, &event, sizeof(event)) == static_cast<ssize_t>(sizeof(event));
}

bool isControllerKey(unsigned short code) {
    switch (code) {
        case BTN_SOUTH:
        case BTN_EAST:
        case BTN_NORTH:
        case BTN_WEST:
        case BTN_TL:
        case BTN_TR:
        case BTN_SELECT:
        case BTN_START:
        case BTN_MODE:
        case BTN_THUMBL:
        case BTN_THUMBR:
            return true;
        default:
            return false;
    }
}

/* DS4 USB report button layout, shared by forwarding and synthetic releases. */
bool ds4ButtonMask(unsigned short code, int* byteIndex, unsigned char* mask) {
    switch (code) {
        case BTN_SOUTH:  *byteIndex = 5; *mask = 0x20; return true; /* Cross  */
        case BTN_EAST:   *byteIndex = 5; *mask = 0x40; return true; /* Circle */
        /* Keycaps were swapped to Xbox layout (Y top, X left) but the
         * firmware still reports the original layout's key codes. */
        case BTN_WEST:   *byteIndex = 5; *mask = 0x80; return true; /* Triangle (top) */
        case BTN_NORTH:  *byteIndex = 5; *mask = 0x10; return true; /* Square (left) */
        case BTN_TL:     *byteIndex = 6; *mask = 0x01; return true; /* L1 */
        case BTN_TR:     *byteIndex = 6; *mask = 0x02; return true; /* R1 */
        case BTN_SELECT: *byteIndex = 6; *mask = 0x10; return true; /* Share */
        case BTN_START:  *byteIndex = 6; *mask = 0x20; return true; /* Options */
        case BTN_THUMBL: *byteIndex = 6; *mask = 0x40; return true; /* L3 */
        case BTN_THUMBR: *byteIndex = 6; *mask = 0x80; return true; /* R3 */
        case BTN_MODE:   *byteIndex = 7; *mask = 0x01; return true; /* PS */
        default: return false;
    }
}

}  // namespace

Ds4Bridge::~Ds4Bridge() { stop(); }

bool Ds4Bridge::readAbsRanges() {
    struct input_absinfo info {};
    const std::pair<unsigned short, AbsRange*> axes[] = {
        {ABS_X, &lxRange_}, {ABS_Y, &lyRange_}, {ABS_Z, &rxRange_},
        {ABS_RZ, &ryRange_}, {ABS_BRAKE, &l2Range_}, {ABS_GAS, &r2Range_},
    };
    for (const auto& entry : axes) {
        std::memset(&info, 0, sizeof(info));
        if (::ioctl(physicalFd_, EVIOCGABS(entry.first), &info) != 0) {
            bridgeLog("WARN", "physical axis query failed; using signed 16-bit default");
            entry.second->minimum = -32768;
            entry.second->maximum = 32767;
            entry.second->valid = true;
            continue;
        }
        entry.second->minimum = info.minimum;
        entry.second->maximum = info.maximum;
        entry.second->valid = (info.maximum > info.minimum);
    }
    return true;
}

unsigned char Ds4Bridge::scaleToByte(int value, const AbsRange& range) const {
    if (!range.valid || range.maximum <= range.minimum) return 128;
    long output;
    if (range.minimum < 0) {
        const int half = std::max(range.maximum, -range.minimum);
        output = 128L + static_cast<long>(value) * 127L / (half > 0 ? half : 1);
    } else {
        output = static_cast<long>(value - range.minimum) * 255L /
                 (range.maximum - range.minimum);
    }
    output = std::clamp(output, 0L, 255L);
    return static_cast<unsigned char>(output);
}

unsigned char Ds4Bridge::hatFromStick(int x, int y) {
    if (x == 0 && y == 0) return 0x08;
    if (x == 0) return y < 0 ? 0x00 : 0x04;
    if (y == 0) return x > 0 ? 0x02 : 0x06;
    if (x > 0) return y < 0 ? 0x01 : 0x03;
    return y < 0 ? 0x07 : 0x05;
}

bool Ds4Bridge::openPhysical(const std::string& devnode) {
    stop();
    physicalFd_ = ::open(devnode.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (physicalFd_ < 0) {
        bridgeLogError("open physical controller");
        return false;
    }
    if (::ioctl(physicalFd_, EVIOCGRAB, 1) != 0) {
        bridgeLogError("EVIOCGRAB");
        stop();
        return false;
    }
    grabbed_ = true;
    readAbsRanges();
    return true;
}

bool Ds4Bridge::createVirtualDevices(const std::string& /*controllerName*/,
                                     bool preserveBackKey) {
    if (physicalFd_ < 0 || uhidFd_ >= 0) return false;

    uhidFd_ = ::open(kUhidPath, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (uhidFd_ < 0) {
        bridgeLogError("open /dev/uhid");
        return false;
    }

    struct uhid_event event {};
    event.type = UHID_CREATE2;
    std::snprintf(reinterpret_cast<char*>(event.u.create2.name),
                  sizeof(event.u.create2.name), "%s", "Wireless Controller");
    std::snprintf(reinterpret_cast<char*>(event.u.create2.phys),
                  sizeof(event.u.create2.phys), "%s", "uhid/airxds4/input0");
    std::snprintf(reinterpret_cast<char*>(event.u.create2.uniq),
                  sizeof(event.u.create2.uniq), "%s", "00:1A:7D:DA:71:13");
    event.u.create2.bus = BUS_USB;
    event.u.create2.vendor = kVendor;
    event.u.create2.product = kProduct;
    event.u.create2.version = 0x0100;
    event.u.create2.country = 0;
    event.u.create2.rd_size = static_cast<unsigned short>(sizeof(kDs4ReportDescriptor));
    std::memcpy(event.u.create2.rd_data, kDs4ReportDescriptor,
                sizeof(kDs4ReportDescriptor));

    if (::write(uhidFd_, &event, sizeof(event)) != static_cast<ssize_t>(sizeof(event))) {
        bridgeLogError("UHID_CREATE2");
        stop();
        return false;
    }
    bridgeLog("INFO", "Created virtual DS4 054c:09cc (USB) via UHID");
    resetReport();

    if (preserveBackKey) {
        extraKeysFd_ = ::open(kUinputPath, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        if (extraKeysFd_ < 0 ||
            !setEventBit(extraKeysFd_, UI_SET_EVBIT, EV_KEY, "UI_SET_EVBIT(EV_KEY)") ||
            !setEventBit(extraKeysFd_, UI_SET_KEYBIT, KEY_BACK, "UI_SET_KEYBIT(KEY_BACK)")) {
            bridgeLogError("create extra-key companion");
            stop();
            return false;
        }
        struct uinput_setup setup {};
        std::snprintf(setup.name, sizeof(setup.name), "%s", "AIR X Extra Keys");
        setup.id.bustype = BUS_USB;
        setup.id.vendor = 0x4001;
        setup.id.product = 0x0429;
        setup.id.version = 0x0100;
        if (::ioctl(extraKeysFd_, UI_DEV_SETUP, &setup) != 0 ||
            ::ioctl(extraKeysFd_, UI_DEV_CREATE) != 0) {
            bridgeLogError("UI_DEV_CREATE extra keys");
            stop();
            return false;
        }
        extraKeysCreated_ = true;
    }
    return true;
}

void Ds4Bridge::resetReport() {
    report_.fill(0);
    report_[0] = 0x01; /* DS4 USB input report id */
    report_[1] = 0x80; /* LX center */
    report_[2] = 0x80; /* LY center */
    report_[3] = 0x80; /* RX center */
    report_[4] = 0x80; /* RY center */
    report_[5] = 0x08; /* dpad neutral */
}

void Ds4Bridge::answerGetReport(const struct uhid_event& request) {
    struct uhid_event reply {};
    unsigned char buffer[64];
    const unsigned char reportNumber = request.u.get_report.rnum;
    std::memset(buffer, 0, sizeof(buffer));
    buffer[0] = reportNumber; /* hid-sony validates buf[0] == report number */

    auto set16 = [&buffer](int offset, int value) {
        buffer[offset] = static_cast<unsigned char>(value & 0xff);
        buffer[offset + 1] = static_cast<unsigned char>((value >> 8) & 0xff);
    };
    set16(1, 0);
    set16(3, 0);
    set16(5, 0);
    set16(7, 1024);
    set16(9, -1024);
    set16(11, 1024);
    set16(13, -1024);
    set16(15, 1024);
    set16(17, -1024);
    set16(19, 1024);
    set16(21, 1024);
    set16(23, 8192);
    set16(25, -8192);
    set16(27, 8192);
    set16(29, -8192);
    set16(31, 8192);
    set16(33, -8192);

    reply.type = UHID_GET_REPORT_REPLY;
    reply.u.get_report_reply.id = request.u.get_report.id;
    reply.u.get_report_reply.err = 0;
    reply.u.get_report_reply.size = (reportNumber == 0x02) ? 37 : 64;
    std::memcpy(reply.u.get_report_reply.data, buffer,
                reply.u.get_report_reply.size);
    (void)::write(uhidFd_, &reply, sizeof(reply));
}

namespace {

/* Locate the AIR X body vibrator by its sysfs name — never hardcode eventN:
 * numbering shifts across reboots and hotplug. */
int openBodyVibrator() {
    DIR* directory = ::opendir(kInputDirectory);
    if (!directory) {
        bridgeLogError("open input directory");
        return -1;
    }
    struct dirent* entry = nullptr;
    int found = -1;
    while ((entry = ::readdir(directory)) != nullptr) {
        if (std::strncmp(entry->d_name, "event", 5) != 0) continue;
        char namePath[256];
        std::snprintf(namePath, sizeof(namePath), "/sys/class/input/%s/device/name",
                      entry->d_name);
        FILE* nameFile = std::fopen(namePath, "r");
        if (!nameFile) continue;
        char name[128]{};
        const bool match =
            std::fgets(name, sizeof(name), nameFile) != nullptr &&
            std::strncmp(name, "pwm-vibrator", 12) == 0;
        std::fclose(nameFile);
        if (!match) continue;
        char devicePath[256];
        std::snprintf(devicePath, sizeof(devicePath), "%s/%s", kInputDirectory,
                      entry->d_name);
        found = ::open(devicePath, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (found >= 0) {
            rumbleLog("INFO", "body vibrator opened at %s", devicePath);
            break;
        }
        bridgeLogError("open body vibrator event node");
    }
    ::closedir(directory);
    if (found < 0) bridgeLogError("body vibrator (pwm-vibrator) not found");
    return found;
}

/* Parse a DS4 rumble output report into two 0..255 motor bytes.
 *
 * Verified on-device (hid-sony, Android kernel): an FF_RUMBLE effect produces
 *   UHID_OUTPUT size=32: 05 07 00 00 ff ff 00 00 40 00 ...
 * i.e. data[0]=0x05 report id, data[1]=0x07 flags (bit0 = motor valid),
 * data[4]=right motor, data[5]=left motor (new "common" layout). Some older
 * hid-sony builds put motors at data[2]/data[3]; flag0 bit0 decides. For
 * UHID_SET_REPORT the report id lives in reportHint (rnum), not data[0]. */
bool parseRumble(unsigned char reportHint, const unsigned char* data,
                 std::size_t size, unsigned char* weak, unsigned char* strong) {
    if (!data || size < 3) return false;
    std::size_t base = 0;
    if (data[0] == 0x05) {
        base = 1; /* report id embedded in data */
    } else if (reportHint != 0x05 && data[0] != 0x01 && data[0] != 0x04 &&
               data[0] != 0x07 && data[0] != 0x00) {
        return false; /* not a DualShock 4 output report */
    }
    if (base >= size) return false;
    const unsigned char flag0 = data[base];
    if ((flag0 & 0x01) != 0) {
        if (base + 4 >= size) return false;
        *weak = data[base + 3];
        *strong = data[base + 4];
    } else {
        if (base + 2 >= size) return false;
        *weak = data[base + 1];
        *strong = data[base + 2];
    }
    return true;
}

}  // namespace

void Ds4Bridge::stopRumble() {
    if (vibratorFd_ < 0) return;
    if (rumbleEffectId_ >= 0) {
        input_event stop{};
        stop.type = EV_FF;
        stop.code = static_cast<unsigned short>(rumbleEffectId_);
        stop.value = 0;
        if (::write(vibratorFd_, &stop, sizeof(stop)) != sizeof(stop)) {
            bridgeLogError("stop body rumble");
        }
        ::ioctl(vibratorFd_, EVIOCRMFF, rumbleEffectId_);
        rumbleEffectId_ = -1;
    }
    if (rumbleActive_) {
        rumbleLog("INFO", "rumble stopped");
        rumbleActive_ = false;
    }
    lastWeak_ = 0;
    lastStrong_ = 0;
}

void Ds4Bridge::handleRumble(unsigned char reportHint,
                             const unsigned char* data, std::size_t size) {
    unsigned char weak = 0;
    unsigned char strong = 0;
    if (!parseRumble(reportHint, data, size, &weak, &strong)) return;

    /* A zero report means "stop vibrating" — cancel promptly instead of
     * replaying a zero-amplitude effect every frame. */
    if (weak == 0 && strong == 0) {
        if (rumbleActive_) stopRumble();
        return;
    }

    if (vibratorFd_ < 0) {
        vibratorFd_ = openBodyVibrator();
        if (vibratorFd_ < 0) return;
    }

    /* Re-upload only when magnitude actually changes: the game sends one
     * report per frame (~16ms), so uploading every frame is wasteful. */
    if (rumbleEffectId_ < 0 || weak != lastWeak_ || strong != lastStrong_) {
        ff_effect effect{};
        effect.type = FF_RUMBLE;
        effect.id = rumbleEffectId_; /* -1 => allocate a new effect */
        effect.u.rumble.weak_magnitude =
            static_cast<unsigned short>(weak * 257u);
        effect.u.rumble.strong_magnitude =
            static_cast<unsigned short>(strong * 257u);
        effect.replay.length = 250; /* ms; refreshed by play each frame */
        if (::ioctl(vibratorFd_, EVIOCSFF, &effect) < 0) {
            bridgeLogError("EVIOCSFF body rumble");
            return;
        }
        rumbleEffectId_ = effect.id;
        lastWeak_ = weak;
        lastStrong_ = strong;
    }

    input_event play{};
    play.type = EV_FF;
    play.code = static_cast<unsigned short>(rumbleEffectId_);
    play.value = 1;
    if (::write(vibratorFd_, &play, sizeof(play)) != sizeof(play)) {
        bridgeLogError("play body rumble");
        return;
    }

    if (!rumbleActive_) {
        rumbleLog("INFO", "rumble ON hint=0x%02x weak=%u strong=%u -> body FF",
                  reportHint, weak, strong);
        rumbleActive_ = true;
        lastRumbleLogMs_ = nowMs();
    } else if (nowMs() - lastRumbleLogMs_ >= 1000) {
        rumbleLog("INFO", "rumble active hint=0x%02x weak=%u strong=%u",
                  reportHint, weak, strong);
        lastRumbleLogMs_ = nowMs();
    }
}

void Ds4Bridge::answerSetReport(const struct uhid_event& request) {
    /* hid-sony may deliver rumble as a SET_REPORT (report id in rnum) instead
     * of UHID_OUTPUT; relay both so the body vibrator catches every path. */
    handleRumble(request.u.set_report.rnum, request.u.set_report.data,
                 request.u.set_report.size);
    struct uhid_event reply {};
    reply.type = UHID_SET_REPORT_REPLY;
    reply.u.set_report_reply.id = request.u.set_report.id;
    reply.u.set_report_reply.err = 0;
    (void)::write(uhidFd_, &reply, sizeof(reply));
}

bool Ds4Bridge::handleUhidEvent(const struct uhid_event& event) {
    switch (event.type) {
        case UHID_START:
            uhidStarted_ = true;
            bridgeLog("INFO", "UHID_START received; hid-sony bound the device");
            break;
        case UHID_STOP:
            uhidStarted_ = false;
            break;
        case UHID_OPEN:
        case UHID_CLOSE:
            break;
        case UHID_GET_REPORT:
            answerGetReport(event);
            break;
        case UHID_SET_REPORT:
            answerSetReport(event);
            break;
        case UHID_OUTPUT:
            handleRumble(event.u.output.data[0], event.u.output.data,
                         event.u.output.size);
            break;
        default:
            break;
    }
    return true;
}

bool Ds4Bridge::drainUhid() {
    if (uhidFd_ < 0) return true;
    while (true) {
        struct uhid_event event {};
        const ssize_t size = ::read(uhidFd_, &event, sizeof(event));
        if (size > 0) {
            if (size == static_cast<ssize_t>(sizeof(event))) handleUhidEvent(event);
            continue;
        }
        if (size == 0) return false;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return true;
        if (errno == EINTR) continue;
        bridgeLogError("read /dev/uhid");
        return false;
    }
}

bool Ds4Bridge::forwardEvent(unsigned short type, unsigned short code, int value) {
    if (type == EV_KEY) {
        if (code == KEY_BACK && extraKeysCreated_) {
            if (!emitEvent(extraKeysFd_, EV_KEY, KEY_BACK, value)) return false;
            extraKeysPendingSync_ = true;
            return true;
        }
        if (!isControllerKey(code)) return true;

        int byteIndex = 0;
        unsigned char mask = 0;
        if (!ds4ButtonMask(code, &byteIndex, &mask)) return true;
        /* Masks on byte 5 (0x10..0x80) never touch the low-nibble dpad. */
        unsigned char* byte = &report_[static_cast<size_t>(byteIndex)];
        *byte = static_cast<unsigned char>(value ? ((*byte) | mask) : ((*byte) & ~mask));
        return true;
    }

    if (type == EV_ABS) {
        switch (code) {
            case ABS_X: report_[1] = scaleToByte(value, lxRange_); break;
            case ABS_Y: report_[2] = scaleToByte(value, lyRange_); break;
            case ABS_Z: report_[3] = scaleToByte(value, rxRange_); break;
            case ABS_RZ: report_[4] = scaleToByte(value, ryRange_); break;
            case ABS_BRAKE: {
                const unsigned char scaled = scaleToByte(value, l2Range_);
                report_[8] = scaled; /* DS4 USB byte8 = L2 analog (ABS_Z) */
                if (scaled > 8) report_[6] |= 0x04; else report_[6] &= ~0x04;
                break;
            }
            case ABS_GAS: {
                const unsigned char scaled = scaleToByte(value, r2Range_);
                report_[9] = scaled; /* DS4 USB byte9 = R2 analog (ABS_RZ) */
                if (scaled > 8) report_[6] |= 0x08; else report_[6] &= ~0x08;
                break;
            }
            case ABS_HAT0X: hatX_ = value; report_[5] = (report_[5] & 0xf0) | hatFromStick(hatX_, hatY_); break;
            case ABS_HAT0Y: hatY_ = value; report_[5] = (report_[5] & 0xf0) | hatFromStick(hatX_, hatY_); break;
            default: return true;
        }
        return true;
    }

    if (type == EV_SYN && code == SYN_REPORT) {
        if (extraKeysPendingSync_) {
            if (!emitEvent(extraKeysFd_, EV_SYN, SYN_REPORT, 0)) return false;
            extraKeysPendingSync_ = false;
        }
    }
    return true;
}

void Ds4Bridge::submitReport() {
    if (!uhidStarted_ || uhidFd_ < 0) return;
    struct uhid_event event {};
    event.type = UHID_INPUT2;
    event.u.input2.size = report_.size();
    std::memcpy(event.u.input2.data, report_.data(), report_.size());
    (void)::write(uhidFd_, &event, sizeof(event));
    frameCounter_ = static_cast<unsigned char>((frameCounter_ + 1) & 0x3f);
    /* DS4 sequence counter lives in the high 6 bits of byte7; byte8 is L2.
     * Keep bit0 (PS) and bit1 intact. Never write the counter into byte8. */
    report_[7] = static_cast<unsigned char>((report_[7] & 0x03) | ((frameCounter_ & 0x3f) << 2));
}

void Ds4Bridge::releaseKeys(const std::vector<unsigned short>& codes) {
    bool changed = false;
    for (unsigned short code : codes) {
        int byteIndex = 0;
        unsigned char mask = 0;
        if (!ds4ButtonMask(code, &byteIndex, &mask)) continue;
        unsigned char* byte = &report_[static_cast<size_t>(byteIndex)];
        if ((*byte & mask) == 0) continue;
        *byte = static_cast<unsigned char>(*byte & ~mask);
        changed = true;
    }
    if (changed && uhidStarted_) submitReport();
}

bool Ds4Bridge::processEvents() {
    if (!drainUhid()) return false;
    if (physicalFd_ >= 0) {
        struct input_event events[64];
        while (true) {
            const ssize_t size = ::read(physicalFd_, events, sizeof(events));
            if (size > 0) {
                if (size % static_cast<ssize_t>(sizeof(struct input_event)) != 0) {
                    bridgeLog("ERROR", "physical controller partial event");
                    return false;
                }
                const size_t count = static_cast<size_t>(size) / sizeof(struct input_event);
                for (size_t i = 0; i < count; ++i) {
                    const bool consumed = hotkey_ &&
                        hotkey_->feed(events[i].type, events[i].code, events[i].value);
                    if (!consumed &&
                        !forwardEvent(events[i].type, events[i].code, events[i].value)) {
                        return false;
                    }
                }
                continue;
            }
            if (size == 0) {
                bridgeLog("WARN", "physical controller input stream closed");
                return false;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            if (errno == EINTR) continue;
            bridgeLogError("read physical controller");
            return false;
        }
    }
    if (uhidStarted_) submitReport();
    return true;
}

void Ds4Bridge::stop() {
    stopRumble();
    if (vibratorFd_ >= 0) ::close(vibratorFd_);
    if (extraKeysFd_ >= 0) {
        if (extraKeysCreated_) ::ioctl(extraKeysFd_, UI_DEV_DESTROY);
        ::close(extraKeysFd_);
    }
    if (uhidFd_ >= 0) {
        if (uhidStarted_) {
            struct uhid_event event {};
            event.type = UHID_DESTROY;
            (void)::write(uhidFd_, &event, sizeof(event));
        }
        ::close(uhidFd_);
    }
    if (physicalFd_ >= 0) {
        if (grabbed_) ::ioctl(physicalFd_, EVIOCGRAB, 0);
        ::close(physicalFd_);
    }
    physicalFd_ = -1;
    uhidFd_ = -1;
    extraKeysFd_ = -1;
    vibratorFd_ = -1;
    rumbleEffectId_ = -1;
    grabbed_ = false;
    uhidStarted_ = false;
    extraKeysCreated_ = false;
    extraKeysPendingSync_ = false;
}
