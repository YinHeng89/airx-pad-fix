#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cctype>
#include <cstddef>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <exception>
#include <fcntl.h>
#include <fstream>
#include <linux/input.h>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/xattr.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

#include "ds4_bridge.h"
#include "hotkey.h"
#include "notify.h"
#include "xbox_proxy.h"

namespace {

constexpr const char* kInputClass = "/sys/class/input";
constexpr const char* kDevInput = "/dev/input";
constexpr unsigned int kInputMajor = 13;

std::atomic_bool gRunning{true};

void logLine(const char* level, const char* format, ...) {
    std::fprintf(stderr, "airxpadfixd[%s]: ", level);
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
    std::fputc('\n', stderr);
    std::fflush(stderr);
}

std::string trim(std::string value) {
    auto isSpace = [](unsigned char c) { return std::isspace(c) != 0; };
    value.erase(value.begin(), std::find_if_not(value.begin(), value.end(), isSpace));
    value.erase(std::find_if_not(value.rbegin(), value.rend(), isSpace).base(), value.end());
    return value;
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

bool containsIgnoreCase(const std::string& value, const std::string& needle) {
    return lower(value).find(lower(needle)) != std::string::npos;
}

bool readText(const std::string& path, std::string* output) {
    std::ifstream stream(path);
    if (!stream) return false;
    std::ostringstream data;
    data << stream.rdbuf();
    *output = trim(data.str());
    return true;
}

bool writeTextAtomic(const std::string& path, const std::string& value) {
    const std::string temporary = path + ".tmp";
    {
        std::ofstream stream(temporary, std::ios::trunc);
        if (!stream) return false;
        stream << value;
        stream.flush();
        if (!stream) return false;
    }
    return ::rename(temporary.c_str(), path.c_str()) == 0;
}

/* Persist a hotkey-selected mode into config.conf so a daemon restart keeps it. */
bool updateConfigMode(const std::string& path, const std::string& mode) {
    std::ifstream input(path);
    std::vector<std::string> lines;
    std::string line;
    bool replaced = false;
    while (std::getline(input, line)) {
        const std::string stripped = trim(line);
        if (!replaced && !stripped.empty() && stripped[0] != '#' &&
            stripped.rfind("mode", 0) == 0 && stripped.find('=') != std::string::npos) {
            const std::string key = trim(stripped.substr(0, stripped.find('=')));
            if (key == "mode") {
                line = "mode=" + mode;
                replaced = true;
            }
        }
        lines.push_back(line);
    }
    if (!replaced) lines.push_back("mode=" + mode);

    const std::string temporary = path + ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output) return false;
        for (const std::string& entry : lines) output << entry << '\n';
        output.flush();
        if (!output) return false;
    }
    return ::rename(temporary.c_str(), path.c_str()) == 0;
}

struct Config {
    std::string realName = "AIR X Controller";
    std::string virtualName = "Xbox Wireless Controller";
    /* The Xbox proxy can now share the firmware virtual controller's name,
     * so the firmware node is identified by its USB identity as well. */
    unsigned short virtualVendor = 0x2020;
    unsigned short virtualProduct = 0x0112;
    /* Relative to the config file's own directory (resolved in loadConfig),
     * so the whole install tree can be relocated without editing paths. */
    std::string stateDir = "state";
    int pollMs = 500;
    int settleMs = 250;
    bool cycleReal = true;
    bool xboxProxy = false;
    std::string proxyName = "Xbox Wireless Controller";
    bool preserveBackKey = true;
    /* bridge mode: "xbox" (default), "ds4", or "classic" (node cycling only) */
    std::string mode = "xbox";
    bool hotkeyEnabled = true;
    int hotkeyHoldMs = 1200;
    bool notifyOnSwitch = true;
    /* Ignore physical-input loss for this long right after a bridge is created.
     * Hiding the real node (unlink) and hid-sony binding can produce a transient
     * POLLHUP; tearing down on it caused an endless hide->loss->stop->rebuild loop. */
    int bridgeGraceMs = 1500;
};

unsigned short parseHexId(const std::string& value) {
    std::string text = lower(trim(value));
    if (text.rfind("0x", 0) == 0) text.erase(0, 2);
    if (text.empty()) return 0;
    try {
        size_t consumed = 0;
        const unsigned long parsed = std::stoul(text, &consumed, 16);
        if (consumed != text.size() || parsed > 0xffff) return 0;
        return static_cast<unsigned short>(parsed);
    } catch (const std::exception&) {
        return 0;
    }
}

bool parseBool(const std::string& value, bool fallback) {
    const std::string normalized = lower(trim(value));
    if (normalized == "true" || normalized == "yes" || normalized == "1") return true;
    if (normalized == "false" || normalized == "no" || normalized == "0") return false;
    return fallback;
}

Config loadConfig(const std::string& path) {
    Config config;
    bool modeExplicit = false;
    std::ifstream stream(path);
    std::string line;
    while (std::getline(stream, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        const auto separator = line.find('=');
        if (separator == std::string::npos) continue;
        const std::string key = trim(line.substr(0, separator));
        const std::string value = trim(line.substr(separator + 1));
        try {
            if (key == "real_name") config.realName = value;
            else if (key == "virtual_name") config.virtualName = value;
            else if (key == "virtual_vendor") config.virtualVendor = parseHexId(value);
            else if (key == "virtual_product") config.virtualProduct = parseHexId(value);
            else if (key == "state_dir") config.stateDir = value;
            else if (key == "poll_ms") config.pollMs = std::clamp(std::stoi(value), 100, 10000);
            else if (key == "settle_ms") config.settleMs = std::clamp(std::stoi(value), 50, 5000);
            else if (key == "cycle_real") config.cycleReal = parseBool(value, config.cycleReal);
            else if (key == "xbox_proxy") config.xboxProxy = parseBool(value, config.xboxProxy);
            else if (key == "proxy_name") config.proxyName = value;
            else if (key == "preserve_back_key") {
                config.preserveBackKey = parseBool(value, config.preserveBackKey);
            } else if (key == "mode") {
                config.mode = lower(value);
                modeExplicit = true;
            } else if (key == "hotkey_enabled") {
                config.hotkeyEnabled = parseBool(value, config.hotkeyEnabled);
            } else if (key == "hotkey_hold_ms") {
                config.hotkeyHoldMs = std::clamp(std::stoi(value), 500, 5000);
            } else if (key == "notify_on_switch") {
                config.notifyOnSwitch = parseBool(value, config.notifyOnSwitch);
            } else if (key == "bridge_grace_ms") {
                config.bridgeGraceMs = std::clamp(std::stoi(value), 0, 10000);
            }
        } catch (const std::exception&) {
            logLine("WARN", "Ignoring invalid config entry: %s", line.c_str());
        }
    }
    /* Backward compatibility: config without "mode" keeps the old xbox_proxy behaviour. */
    if (!modeExplicit) config.mode = config.xboxProxy ? "xbox" : "classic";
    if (config.mode != "xbox" && config.mode != "ds4" && config.mode != "classic") {
        logLine("WARN", "Unknown mode '%s'; falling back to 'xbox'", config.mode.c_str());
        config.mode = "xbox";
    }
    /* Resolve a relative state_dir against the config file's directory, so the
     * install tree stays relocatable. Absolute paths are kept as-is. */
    if (!config.stateDir.empty() && config.stateDir.front() != '/') {
        const size_t slash = path.find_last_of('/');
        const std::string base = (slash == std::string::npos) ? std::string(".") : path.substr(0, slash);
        config.stateDir = base + "/" + config.stateDir;
    }
    return config;
}

struct Device {
    std::string sysname;
    std::string name;
    std::string devnode;
    unsigned int majorNumber = 0;
    unsigned int minorNumber = 0;
    unsigned short vendorId = 0;
    unsigned short productId = 0;
};

bool startsWithEvent(const char* value) {
    if (std::strncmp(value, "event", 5) != 0 || value[5] == '\0') return false;
    for (const char* cursor = value + 5; *cursor; ++cursor) {
        if (!std::isdigit(static_cast<unsigned char>(*cursor))) return false;
    }
    return true;
}

std::vector<Device> enumerateDevices() {
    std::vector<Device> devices;
    DIR* directory = ::opendir(kInputClass);
    if (!directory) return devices;

    while (dirent* entry = ::readdir(directory)) {
        if (!startsWithEvent(entry->d_name)) continue;
        Device device;
        device.sysname = entry->d_name;
        device.devnode = std::string(kDevInput) + "/" + device.sysname;
        const std::string root = std::string(kInputClass) + "/" + device.sysname + "/device";
        if (!readText(root + "/name", &device.name)) continue;
        std::string vendor;
        std::string product;
        if (readText(root + "/id/vendor", &vendor)) device.vendorId = parseHexId(vendor);
        if (readText(root + "/id/product", &product)) device.productId = parseHexId(product);
        std::string dev;
        if (!readText(std::string(kInputClass) + "/" + device.sysname + "/dev", &dev)) continue;
        unsigned int majorNumber = 0;
        unsigned int minorNumber = 0;
        if (std::sscanf(dev.c_str(), "%u:%u", &majorNumber, &minorNumber) != 2) continue;
        device.majorNumber = majorNumber;
        device.minorNumber = minorNumber;
        devices.push_back(device);
    }
    ::closedir(directory);
    std::sort(devices.begin(), devices.end(), [](const Device& a, const Device& b) {
        return a.sysname < b.sysname;
    });
    return devices;
}

const Device* findMatch(const std::vector<Device>& devices, const std::string& name) {
    const Device* match = nullptr;
    for (const Device& device : devices) {
        if (!containsIgnoreCase(device.name, name)) continue;
        if (match) {
            logLine("ERROR", "Name '%s' matches more than one device (%s and %s)", name.c_str(),
                    match->name.c_str(), device.name.c_str());
            return nullptr;
        }
        match = &device;
    }
    return match;
}

struct NodeSnapshot {
    std::string path;
    mode_t permissions = 0;
    uid_t uid = 0;
    gid_t gid = 0;
    unsigned int majorNumber = 0;
    unsigned int minorNumber = 0;
    std::string selinuxContext;
};

bool validEventPath(const std::string& path) {
    const std::string prefix = std::string(kDevInput) + "/event";
    if (path.rfind(prefix, 0) != 0 || path.size() == prefix.size()) return false;
    return std::all_of(path.begin() + static_cast<std::ptrdiff_t>(prefix.size()), path.end(),
                       [](unsigned char c) { return std::isdigit(c) != 0; });
}

bool captureNode(const Device& device, NodeSnapshot* snapshot) {
    struct stat info {};
    if (::lstat(device.devnode.c_str(), &info) != 0) return false;
    if (!S_ISCHR(info.st_mode) || major(info.st_rdev) != kInputMajor ||
        major(info.st_rdev) != device.majorNumber || minor(info.st_rdev) != device.minorNumber) {
        logLine("ERROR", "Refusing unexpected node %s", device.devnode.c_str());
        return false;
    }
    snapshot->path = device.devnode;
    snapshot->permissions = info.st_mode & 07777;
    snapshot->uid = info.st_uid;
    snapshot->gid = info.st_gid;
    snapshot->majorNumber = major(info.st_rdev);
    snapshot->minorNumber = minor(info.st_rdev);
    char context[256]{};
    const ssize_t size = ::getxattr(device.devnode.c_str(), "security.selinux", context,
                                    sizeof(context) - 1);
    if (size > 0) {
        snapshot->selinuxContext.assign(context, static_cast<size_t>(size));
        if (!snapshot->selinuxContext.empty() && snapshot->selinuxContext.back() == '\0') {
            snapshot->selinuxContext.pop_back();
        }
    }
    return true;
}

std::string serializeSnapshot(const NodeSnapshot& snapshot) {
    std::ostringstream output;
    output << snapshot.path << '\n' << static_cast<unsigned int>(snapshot.permissions) << '\n'
           << snapshot.uid << '\n' << snapshot.gid << '\n' << snapshot.majorNumber << '\n'
           << snapshot.minorNumber << '\n' << snapshot.selinuxContext << '\n';
    return output.str();
}

bool parseUnsigned(const std::string& value, unsigned long* output) {
    try {
        size_t consumed = 0;
        *output = std::stoul(value, &consumed, 10);
        return consumed == value.size();
    } catch (const std::exception&) {
        return false;
    }
}

bool deserializeSnapshot(const std::string& path, NodeSnapshot* snapshot) {
    std::ifstream stream(path);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(stream, line)) lines.push_back(line);
    if (lines.size() < 6 || !validEventPath(lines[0])) return false;
    unsigned long values[5]{};
    for (size_t i = 0; i < 5; ++i) {
        if (!parseUnsigned(lines[i + 1], &values[i])) return false;
    }
    snapshot->path = lines[0];
    snapshot->permissions = static_cast<mode_t>(values[0]);
    snapshot->uid = static_cast<uid_t>(values[1]);
    snapshot->gid = static_cast<gid_t>(values[2]);
    snapshot->majorNumber = static_cast<unsigned int>(values[3]);
    snapshot->minorNumber = static_cast<unsigned int>(values[4]);
    if (lines.size() >= 7) snapshot->selinuxContext = lines[6];
    return snapshot->majorNumber == kInputMajor;
}

bool restoreNode(const NodeSnapshot& snapshot) {
    if (!validEventPath(snapshot.path) || snapshot.majorNumber != kInputMajor) return false;
    struct stat existing {};
    if (::lstat(snapshot.path.c_str(), &existing) == 0) {
        return S_ISCHR(existing.st_mode) && major(existing.st_rdev) == snapshot.majorNumber &&
               minor(existing.st_rdev) == snapshot.minorNumber;
    }
    const std::string stagingPath = std::string(kDevInput) + "/.airxpadfix-node";
    ::unlink(stagingPath.c_str());
    const dev_t deviceNumber = makedev(snapshot.majorNumber, snapshot.minorNumber);
    if (::mknod(stagingPath.c_str(), S_IFCHR | snapshot.permissions, deviceNumber) != 0) {
        logLine("ERROR", "mknod(%s) failed: %s", stagingPath.c_str(), std::strerror(errno));
        return false;
    }
    if (::chown(stagingPath.c_str(), snapshot.uid, snapshot.gid) != 0 ||
        ::chmod(stagingPath.c_str(), snapshot.permissions) != 0) {
        logLine("ERROR", "Could not restore ownership/mode for %s: %s", stagingPath.c_str(),
                std::strerror(errno));
        ::unlink(stagingPath.c_str());
        return false;
    }
    if (!snapshot.selinuxContext.empty() &&
        ::setxattr(stagingPath.c_str(), "security.selinux", snapshot.selinuxContext.c_str(),
                   snapshot.selinuxContext.size() + 1, 0) != 0) {
        logLine("ERROR", "Could not restore SELinux label on %s: %s", stagingPath.c_str(),
                std::strerror(errno));
        ::unlink(stagingPath.c_str());
        return false;
    }
    // Linking the fully-labelled staging inode creates the final name atomically. EventHub only
    // sees IN_CREATE after all security metadata is ready, avoiding a race with system_server.
    if (::link(stagingPath.c_str(), snapshot.path.c_str()) != 0) {
        logLine("ERROR", "link(%s) failed: %s", snapshot.path.c_str(), std::strerror(errno));
        ::unlink(stagingPath.c_str());
        return false;
    }
    ::unlink(stagingPath.c_str());
    logLine("INFO", "Restored %s (%u:%u)", snapshot.path.c_str(), snapshot.majorNumber,
            snapshot.minorNumber);
    return true;
}

bool hideNode(const Device& device, const std::string& recoveryFile, NodeSnapshot* snapshot) {
    if (!captureNode(device, snapshot)) {
        logLine("ERROR", "Cannot snapshot %s", device.devnode.c_str());
        return false;
    }
    if (!writeTextAtomic(recoveryFile, serializeSnapshot(*snapshot))) {
        logLine("ERROR", "Cannot write recovery file %s", recoveryFile.c_str());
        return false;
    }
    if (::unlink(device.devnode.c_str()) != 0) {
        logLine("ERROR", "unlink(%s) failed: %s", device.devnode.c_str(), std::strerror(errno));
        ::unlink(recoveryFile.c_str());
        return false;
    }
    logLine("INFO", "Disconnected Android node %s (%s)", device.devnode.c_str(),
            device.name.c_str());
    return true;
}

bool restoreRecoveryFile(const std::string& recoveryFile, const Device* expectedDevice) {
    NodeSnapshot snapshot;
    if (!deserializeSnapshot(recoveryFile, &snapshot)) return false;
    if (expectedDevice &&
        (snapshot.path != expectedDevice->devnode || snapshot.majorNumber != expectedDevice->majorNumber ||
         snapshot.minorNumber != expectedDevice->minorNumber)) {
        logLine("ERROR", "Recovery metadata does not match current %s; refusing restore",
                expectedDevice->name.c_str());
        return false;
    }
    if (!restoreNode(snapshot)) return false;
    ::unlink(recoveryFile.c_str());
    return true;
}

bool cycleNode(const Device& device, const std::string& recoveryFile, int settleMs) {
    NodeSnapshot snapshot;
    if (!hideNode(device, recoveryFile, &snapshot)) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(settleMs));
    if (!restoreNode(snapshot)) return false;
    ::unlink(recoveryFile.c_str());
    return true;
}

class ControllerSwitcher {
  public:
    ControllerSwitcher(Config config, std::string configPath)
        : config_(std::move(config)), configPath_(std::move(configPath)),
          virtualRecovery_(config_.stateDir + "/virtual-node.state"),
          realRecovery_(config_.stateDir + "/real-node.state"),
          modeFile_(config_.stateDir + "/mode"),
          selectedModeFile_(config_.stateDir + "/selected_mode"),
          hotkey_(config_.hotkeyEnabled, config_.hotkeyHoldMs) {
        proxy_.setHotkeyDetector(&hotkey_);
        ds4_.setHotkeyDetector(&hotkey_);
        hotkey_.setCallback([this](SwitchAction action) { onHotkey(action); });
    }

    bool initialize() {
        if (config_.realName.empty() || config_.virtualName.empty() ||
            lower(config_.realName) == lower(config_.virtualName)) {
            logLine("ERROR", "Controller names must be non-empty and different");
            return false;
        }
        if (::mkdir(config_.stateDir.c_str(), 0700) != 0 && errno != EEXIST) {
            logLine("ERROR", "mkdir(%s) failed: %s", config_.stateDir.c_str(), std::strerror(errno));
            return false;
        }
        readText(modeFile_, &mode_);
        writeTextAtomic(selectedModeFile_, config_.mode + "\n");
        return true;
    }

    void synchronize() {
        const std::vector<Device> devices = enumerateDevices();
        const Device* real = findMatch(devices, config_.realName);
        const Device* virtualDevice = findVirtual(devices);

        if (::access(realRecovery_.c_str(), F_OK) == 0 && !proxy_.active() && !ds4_.created()) {
            /* The real node was hidden by our own hideNode() (unlink) while the
             * bridge was up, and that unlink also POLLHUP'd the bridge's physical
             * fd. Once the bridge is down we MUST restore the node from its saved
             * snapshot. The old code discarded it as "stale after hardware sleep"
             * whenever the node was momentarily absent, leaving the physical
             * controller gone forever and driving an endless
             *   hide -> POLLHUP -> stop -> discard -> re-enumerate -> rebuild loop.
             * Pass `real` when present (validates identity) or nullptr to restore
             * strictly from the snapshot when the node is not enumerated yet. */
            if (!restoreRecoveryFile(realRecovery_, real)) {
                logLine("WARN", "Real controller recovery pending; will retry");
                return;
            }
        }

        if (real) {
            activateReal(*real, virtualDevice);
        } else {
            activateVirtual(virtualDevice);
        }
    }

    void cleanup() {
        closeHotkeyListener();
        hotkey_.reset();
        pendingAction_ = SwitchAction::None;
        proxy_.stop();
        ds4_.stop();
        const std::vector<Device> devices = enumerateDevices();
        const Device* real = findMatch(devices, config_.realName);
        const Device* virtualDevice = findVirtual(devices);
        // The device's default awake order is the persistent virtual controller followed by AIR X.
        // Restore in that order so stopping/uninstalling returns to the stock controller numbering.
        if (::access(virtualRecovery_.c_str(), F_OK) == 0) {
            restoreRecoveryFile(virtualRecovery_, virtualDevice);
        }
        if (::access(realRecovery_.c_str(), F_OK) == 0) {
            if (real) {
                restoreRecoveryFile(realRecovery_, real);
            } else {
                ::unlink(realRecovery_.c_str());
            }
        }
        writeTextAtomic(modeFile_, "stopped\n");
    }

    int physicalFd() const {
        if (config_.mode == "ds4") return ds4_.physicalFd();
        return proxy_.physicalFd();
    }

    int uhidFd() const { return config_.mode == "ds4" ? ds4_.uhidFd() : -1; }

    bool processPhysicalEvents() {
        if (config_.mode == "ds4") return ds4_.processEvents();
        return proxy_.processEvents();
    }

    int hotkeyFd() const { return hotkeyFd_; }

    int hotkeyTimeoutMs(int fallbackMs) const { return hotkey_.timeoutMs(fallbackMs); }

    bool checkHotkeyTimeout() { return hotkey_.checkTimeout(); }

    bool hasPendingSwitch() const { return pendingAction_ != SwitchAction::None; }

    bool processHotkeyEvents() {
        if (hotkeyFd_ < 0) return true;
        struct input_event events[32];
        while (true) {
            const ssize_t size = ::read(hotkeyFd_, events, sizeof(events));
            if (size > 0) {
                if (size % static_cast<ssize_t>(sizeof(struct input_event)) != 0) {
                    logLine("WARN", "Partial event from hotkey listener");
                    closeHotkeyListener();
                    return false;
                }
                const size_t count = static_cast<size_t>(size) / sizeof(struct input_event);
                for (size_t i = 0; i < count; ++i) {
                    (void)hotkey_.feed(events[i].type, events[i].code, events[i].value);
                }
                continue;
            }
            if (size == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                closeHotkeyListener();
                return false;
            }
            if (errno == EINTR) continue;
            return true;
        }
    }

    void applyPendingSwitch() {
        const SwitchAction action = pendingAction_;
        pendingAction_ = SwitchAction::None;
        if (action == SwitchAction::None) return;

        std::string target;
        switch (action) {
            case SwitchAction::Xbox: target = "xbox"; break;
            case SwitchAction::Ds4: target = "ds4"; break;
            default: return;
        }
        if (target == config_.mode) {
            logLine("INFO", "Hotkey requested current mode '%s'; no change", target.c_str());
            return;
        }
        logLine("INFO", "Hotkey switching mode %s -> %s", config_.mode.c_str(), target.c_str());

        closeHotkeyListener();
        proxy_.stop();
        ds4_.stop();

        const std::vector<Device> devices = enumerateDevices();
        const Device* real = findMatch(devices, config_.realName);
        const Device* virtualDevice = findVirtual(devices);
        if (::access(virtualRecovery_.c_str(), F_OK) == 0) {
            if (virtualDevice) restoreRecoveryFile(virtualRecovery_, virtualDevice);
            else ::unlink(virtualRecovery_.c_str());
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(config_.settleMs));
        if (::access(realRecovery_.c_str(), F_OK) == 0) {
            if (real) restoreRecoveryFile(realRecovery_, real);
            else ::unlink(realRecovery_.c_str());
        }

        persistSelectedMode(target);
        mode_ = "virtual"; /* force re-activation of the new mode */
        /* Keep suppressed chord keys: the new bridge will consume their
         * key-up events, so a held SELECT/A never appears stuck in a game. */
        synchronize();

        const bool activated =
            (target == "ds4" && ds4_.created()) ||
            (target == "xbox" && proxy_.active());
        std::string effectiveMode = target;
        if (!activated) {
            /* Never fall back to classic: it installs no hotkey listener, which
             * strands the user with no way to switch modes without re-running the
             * root script. Fall back to the OTHER bridged mode instead - both xbox
             * and ds4 keep the hotkey alive, so switching is always recoverable. */
            effectiveMode = (target == "xbox") ? "ds4" : "xbox";
            logLine("ERROR", "Hotkey could not activate '%s'; falling back to '%s'",
                    target.c_str(), effectiveMode.c_str());
            persistSelectedMode(effectiveMode);
            closeHotkeyListener();
            proxy_.stop();
            ds4_.stop();
            mode_ = "virtual";
            synchronize();
        }
        if (config_.notifyOnSwitch) {
            const ModeNotice notice = buildModeNotice(effectiveMode);
            if (!postModeNotice(notice)) {
                logLine("WARN", "Could not post switch notification");
            }
            if (!postModeToast(notice)) {
                logLine("WARN", "Could not post switch toast");
            }
        }
    }

    /* Single source of truth for a user-selected mode. Writes the in-memory
     * config, the persistent config.conf, and the selected_mode status file in
     * one place, so a switch (or a fallback) can never leave them disagreeing. */
    void persistSelectedMode(const std::string& mode) {
        config_.mode = mode;
        config_.xboxProxy = (mode == "xbox");
        if (!updateConfigMode(configPath_, mode)) {
            logLine("WARN", "Could not persist mode to %s; change lasts until daemon restart",
                    configPath_.c_str());
        }
        writeTextAtomic(selectedModeFile_, mode + "\n");
    }

    /* Called when the physical fd reports POLLHUP/POLLERR or a read fails.
     * Hiding the real node during bridge setup triggers a transient POLLHUP, so
     * don't tear the bridge down inside the grace window after it was created.
     * If losses keep recurring, count them and apply a short escalating backoff
     * before rebuilding, instead of cycling the node at full poll speed. */
    /* Returns true only when the bridge was actually torn down, i.e. the caller
     * should re-synchronize. Grace/backoff suppressions return false so the main
     * loop does not run synchronize() on a bridge that is still healthy. */
    bool handlePhysicalInputLoss() {
        const auto now = std::chrono::steady_clock::now();

        if (bridgeReady_ != std::chrono::steady_clock::time_point{}) {
            const auto readyFor = std::chrono::duration_cast<std::chrono::milliseconds>(
                now - bridgeReady_).count();
            if (readyFor >= 0 && readyFor < config_.bridgeGraceMs) {
                logLine("WARN", "Ignoring physical input loss %lldms after bridge ready (grace)",
                        static_cast<long long>(readyFor));
                return false;
            }
        }

        if (lastLoss_ != std::chrono::steady_clock::time_point{}) {
            const auto sinceLoss = std::chrono::duration_cast<std::chrono::milliseconds>(
                now - lastLoss_).count();
            const int backoffMs = std::min(2000, 200 * (1 << std::min(consecutiveLosses_, 3)));
            if (sinceLoss >= 0 && sinceLoss < backoffMs) {
                logLine("WARN", "Deferring bridge rebuild; %d consecutive losses, backoff %dms",
                        consecutiveLosses_ + 1, backoffMs);
                return false;
            }
        }

        logLine("INFO", "Stopping bridge after physical input loss");
        closeHotkeyListener();
        hotkey_.reset();
        pendingAction_ = SwitchAction::None;
        proxy_.stop();
        ds4_.stop();
        lastLoss_ = now;
        ++consecutiveLosses_;
        bridgeReady_ = std::chrono::steady_clock::time_point{};
        return true;
    }

    /* Mark the point after a successful bridge create; input loss within the
     * grace window is treated as a setup transient, not a real disconnect. */
    void markBridgeReady() {
        bridgeReady_ = std::chrono::steady_clock::now();
        consecutiveLosses_ = 0;
    }

  private:
    /* The Xbox proxy now uses the same display name as the firmware virtual
     * controller. Disambiguate by USB identity before falling back to name. */
    const Device* findVirtual(const std::vector<Device>& devices) const {
        const Device* byName = nullptr;
        int nameMatches = 0;
        const Device* exact = nullptr;
        int exactMatches = 0;
        for (const Device& device : devices) {
            if (!containsIgnoreCase(device.name, config_.virtualName)) continue;
            byName = &device;
            ++nameMatches;
            if (device.vendorId == config_.virtualVendor &&
                device.productId == config_.virtualProduct) {
                exact = &device;
                ++exactMatches;
            }
        }
        if (exactMatches == 1) return exact;
        if (nameMatches == 1) return byName;
        if (nameMatches > 1) {
            logLine("ERROR", "Name '%s' matches %d devices; cannot identify firmware virtual controller",
                    config_.virtualName.c_str(), nameMatches);
        }
        return nullptr;
    }

    static const char* actionName(SwitchAction action) {
        switch (action) {
            case SwitchAction::Xbox: return "xbox";
            case SwitchAction::Ds4: return "ds4";
            default: return "none";
        }
    }

    void onHotkey(SwitchAction action) {
        const std::vector<unsigned short> keys = hotkey_.suppressedCodes();
        if (config_.mode == "ds4") ds4_.releaseKeys(keys);
        else if (config_.mode == "xbox" && config_.xboxProxy) proxy_.releaseKeys(keys);
        logLine("INFO", "Hotkey chord detected (%s); switching mode", actionName(action));
        pendingAction_ = action;
    }

    void openHotkeyListener(const Device& real) {
        if (!config_.hotkeyEnabled || hotkeyFd_ >= 0) return;
        hotkeyFd_ = ::open(real.devnode.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (hotkeyFd_ < 0) {
            logLine("WARN", "Could not attach hotkey listener to %s: %s",
                    real.devnode.c_str(), std::strerror(errno));
            return;
        }
        logLine("INFO", "Hotkey listener attached (SELECT + A/B)");
    }

    void closeHotkeyListener() {
        if (hotkeyFd_ >= 0) ::close(hotkeyFd_);
        hotkeyFd_ = -1;
    }

    void activateReal(const Device& real, const Device* virtualDevice) {
        if (config_.mode == "ds4") {
            activateDs4(real, virtualDevice);
            return;
        }
        if (config_.mode == "xbox" && config_.xboxProxy) {
            activateXboxProxy(real, virtualDevice);
            return;
        }
        const bool virtualHidden = ::access(virtualRecovery_.c_str(), F_OK) == 0;
        if (!virtualHidden && virtualDevice && ::access(virtualDevice->devnode.c_str(), F_OK) == 0) {
            NodeSnapshot ignored;
            if (!hideNode(*virtualDevice, virtualRecovery_, &ignored)) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(config_.settleMs));
        }

        const bool needsPromotion = mode_ != "real";
        if (needsPromotion && config_.cycleReal && ::access(real.devnode.c_str(), F_OK) == 0) {
            logLine("INFO", "Cycling %s so Android assigns controller number 1", real.name.c_str());
            if (!cycleNode(real, realRecovery_, config_.settleMs)) return;
        }
        if (mode_ != "real") {
            mode_ = "real";
            writeTextAtomic(modeFile_, mode_ + "\n");
            logLine("INFO", "Real controller is active");
        }
        /* Classic mode intentionally has no hotkey listener: the user only
         * wants A/B to swap between xbox and ds4. */
    }

    void activateVirtual(const Device* virtualDevice) {
        closeHotkeyListener();
        proxy_.stop();
        bool restoredFromRecovery = false;
        if (::access(virtualRecovery_.c_str(), F_OK) == 0) {
            if (!virtualDevice) {
                logLine("WARN", "Virtual controller is absent from sysfs; deferring node restore");
                return;
            }
            if (!restoreRecoveryFile(virtualRecovery_, virtualDevice)) {
                logLine("ERROR", "Virtual controller recovery is pending; will retry");
                return;
            }
            restoredFromRecovery = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(config_.settleMs));
        }
        if (!virtualDevice) {
            logLine("WARN", "Virtual controller is absent from sysfs");
            return;
        }
        if (mode_ != "virtual" && !restoredFromRecovery &&
            ::access(virtualDevice->devnode.c_str(), F_OK) == 0) {
            logLine("INFO", "Cycling %s so Android assigns controller number 1",
                    virtualDevice->name.c_str());
            if (!cycleNode(*virtualDevice, virtualRecovery_, config_.settleMs)) return;
        }
        if (mode_ != "virtual") {
            mode_ = "virtual";
            writeTextAtomic(modeFile_, mode_ + "\n");
            logLine("INFO", "Virtual controller is active");
        }
    }

    /* Shared stock-node restore path after a failed bridge create: recreate the
     * stock virtual controller before the real one, matching boot order. */
    void restoreStockNodesAfterFailure(const Device& real, const Device* virtualDevice) {
        if (::access(virtualRecovery_.c_str(), F_OK) == 0 && virtualDevice) {
            restoreRecoveryFile(virtualRecovery_, virtualDevice);
            std::this_thread::sleep_for(std::chrono::milliseconds(config_.settleMs));
        }
        if (::access(realRecovery_.c_str(), F_OK) == 0) {
            restoreRecoveryFile(realRecovery_, &real);
        }
        mode_ = "stopped";
        writeTextAtomic(modeFile_, mode_ + "\n");
    }

    void restoreAfterProxyFailure(const Device& real, const Device* virtualDevice) {
        proxy_.stop();
        restoreStockNodesAfterFailure(real, virtualDevice);
    }

    void activateXboxProxy(const Device& real, const Device* virtualDevice) {
        closeHotkeyListener();
        if (proxy_.active()) {
            if (mode_ != "proxy") {
                mode_ = "proxy";
                writeTextAtomic(modeFile_, mode_ + "\n");
            }
            return;
        }
        if (::access(real.devnode.c_str(), F_OK) != 0) {
            logLine("WARN", "Real controller node is unavailable for Xbox proxy");
            return;
        }
        if (!proxy_.openPhysical(real.devnode)) return;

        if (::access(virtualRecovery_.c_str(), F_OK) != 0 && virtualDevice &&
            ::access(virtualDevice->devnode.c_str(), F_OK) == 0) {
            NodeSnapshot ignored;
            if (!hideNode(*virtualDevice, virtualRecovery_, &ignored)) {
                proxy_.stop();
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(config_.settleMs));
        }

        if (::access(realRecovery_.c_str(), F_OK) != 0) {
            NodeSnapshot ignored;
            if (!hideNode(real, realRecovery_, &ignored)) {
                restoreAfterProxyFailure(real, virtualDevice);
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(config_.settleMs));
        }

        if (!proxy_.createVirtualDevices(config_.proxyName, config_.preserveBackKey)) {
            logLine("ERROR", "Could not create Xbox 360 proxy; restoring stock input nodes");
            restoreAfterProxyFailure(real, virtualDevice);
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(config_.settleMs));
        mode_ = "proxy";
        writeTextAtomic(modeFile_, mode_ + "\n");
        markBridgeReady();
        logLine("INFO", "AIR X hardware is active through the Xbox 360 proxy");
    }

    void restoreAfterDs4Failure(const Device& real, const Device* virtualDevice) {
        ds4_.stop();
        restoreStockNodesAfterFailure(real, virtualDevice);
    }

    void activateDs4(const Device& real, const Device* virtualDevice) {
        closeHotkeyListener();
        if (ds4_.created()) {
            if (mode_ != "ds4") {
                mode_ = "ds4";
                writeTextAtomic(modeFile_, mode_ + "\n");
            }
            return;
        }
        if (::access(real.devnode.c_str(), F_OK) != 0) {
            logLine("WARN", "Real controller node is unavailable for DS4 bridge");
            return;
        }
        if (!ds4_.openPhysical(real.devnode)) return;

        if (::access(virtualRecovery_.c_str(), F_OK) != 0 && virtualDevice &&
            ::access(virtualDevice->devnode.c_str(), F_OK) == 0) {
            NodeSnapshot ignored;
            if (!hideNode(*virtualDevice, virtualRecovery_, &ignored)) {
                ds4_.stop();
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(config_.settleMs));
        }

        if (::access(realRecovery_.c_str(), F_OK) != 0) {
            NodeSnapshot ignored;
            if (!hideNode(real, realRecovery_, &ignored)) {
                restoreAfterDs4Failure(real, virtualDevice);
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(config_.settleMs));
        }

        if (!ds4_.createVirtualDevices("Wireless Controller", config_.preserveBackKey)) {
            logLine("ERROR", "Could not create virtual DS4; restoring stock input nodes");
            restoreAfterDs4Failure(real, virtualDevice);
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(config_.settleMs));
        mode_ = "ds4";
        writeTextAtomic(modeFile_, mode_ + "\n");
        markBridgeReady();
        logLine("INFO", "AIR X hardware is active through the virtual DS4 bridge");
    }

    Config config_;
    std::string configPath_;
    std::string virtualRecovery_;
    std::string realRecovery_;
    std::string modeFile_;
    std::string selectedModeFile_;
    std::string mode_;
    XboxProxy proxy_;
    Ds4Bridge ds4_;
    HotkeyDetector hotkey_;
    int hotkeyFd_ = -1;
    SwitchAction pendingAction_ = SwitchAction::None;
    std::chrono::steady_clock::time_point bridgeReady_{};
    std::chrono::steady_clock::time_point lastLoss_{};
    int consecutiveLosses_ = 0;
};

void signalHandler(int) { gRunning = false; }

void usage(const char* executable) {
    std::fprintf(stderr, "Usage: %s [--config PATH] [--once]\n", executable);
}

}  // namespace

int main(int argc, char** argv) {
    /* Relative default; start.sh passes --config explicitly and cds into the
     * install directory first, so no install path is baked into the binary. */
    std::string configPath = "config.conf";
    bool once = false;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--config" && i + 1 < argc) configPath = argv[++i];
        else if (argument == "--once") once = true;
        else {
            usage(argv[0]);
            return 2;
        }
    }

    Config config = loadConfig(configPath);
    const int pollMs = config.pollMs;
    ControllerSwitcher switcher(std::move(config), configPath);
    if (!switcher.initialize()) return 1;

    std::signal(SIGINT, signalHandler);
    std::signal(SIGTERM, signalHandler);
    std::signal(SIGHUP, SIG_IGN);
    /* Switch notifications are posted by forked children; auto-reap them. */
    std::signal(SIGCHLD, SIG_IGN);
    switcher.synchronize();
    if (once) return 0;

    const int inotifyFd = ::inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (inotifyFd >= 0) {
        if (::inotify_add_watch(inotifyFd, kDevInput, IN_CREATE | IN_DELETE | IN_MOVED_TO | IN_MOVED_FROM) < 0) {
            logLine("WARN", "Cannot watch %s; using polling only", kDevInput);
        }
    } else {
        logLine("WARN", "inotify unavailable; using polling only");
    }

    while (gRunning) {
        pollfd descriptors[4]{};
        nfds_t descriptorCount = 0;
        int inotifyIndex = -1;
        int physicalIndex = -1;
        int uhidIndex = -1;
        int hotkeyIndex = -1;
        if (inotifyFd >= 0) {
            inotifyIndex = static_cast<int>(descriptorCount);
            descriptors[descriptorCount++] = pollfd{inotifyFd, POLLIN, 0};
        }
        const int physicalFd = switcher.physicalFd();
        if (physicalFd >= 0) {
            physicalIndex = static_cast<int>(descriptorCount);
            descriptors[descriptorCount++] = pollfd{physicalFd, POLLIN, 0};
        }
        const int uhidFd = switcher.uhidFd();
        if (uhidFd >= 0) {
            uhidIndex = static_cast<int>(descriptorCount);
            descriptors[descriptorCount++] = pollfd{uhidFd, POLLIN, 0};
        }
        const int hotkeyFd = switcher.hotkeyFd();
        if (hotkeyFd >= 0) {
            hotkeyIndex = static_cast<int>(descriptorCount);
            descriptors[descriptorCount++] = pollfd{hotkeyFd, POLLIN, 0};
        }

        /* Wake early when a chord has reached its hold threshold. */
        const int waitMs = std::min(pollMs, switcher.hotkeyTimeoutMs(pollMs));
        const int pollResult = ::poll(descriptors, descriptorCount, waitMs);
        bool shouldSynchronize = pollResult == 0;
        (void)switcher.checkHotkeyTimeout();
        if (pollResult < 0 && errno != EINTR) {
            logLine("WARN", "poll failed: %s", std::strerror(errno));
            shouldSynchronize = true;
        }

        if (inotifyIndex >= 0 && (descriptors[inotifyIndex].revents & POLLIN) != 0) {
            char events[4096];
            while (::read(inotifyFd, events, sizeof(events)) > 0) {}
            shouldSynchronize = true;
        }

        bool needProcess = false;
        bool inputLost = false;
        if (physicalIndex >= 0) {
            const short events = descriptors[physicalIndex].revents;
            if ((events & POLLIN) != 0) needProcess = true;
            if ((events & (POLLERR | POLLHUP | POLLNVAL)) != 0) inputLost = true;
        }
        if (uhidIndex >= 0) {
            const short events = descriptors[uhidIndex].revents;
            if ((events & POLLIN) != 0) needProcess = true;
            if ((events & (POLLERR | POLLHUP | POLLNVAL)) != 0) inputLost = true;
        }
        if (hotkeyIndex >= 0) {
            const short events = descriptors[hotkeyIndex].revents;
            if ((events & POLLIN) != 0 && !switcher.processHotkeyEvents()) {
                shouldSynchronize = true;
            }
            if ((events & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                shouldSynchronize = true;
            }
        }
        if (inputLost || (needProcess && !switcher.processPhysicalEvents())) {
            /* Only re-synchronize when the bridge was actually torn down. During
             * the grace/backoff window the loss is suppressed and the bridge is
             * left intact, so forcing synchronize() here could otherwise run
             * activateVirtual() and destroy a bridge that is still healthy. */
            if (switcher.handlePhysicalInputLoss()) shouldSynchronize = true;
        }
        if (switcher.hasPendingSwitch()) switcher.applyPendingSwitch();
        if (shouldSynchronize) switcher.synchronize();
    }

    if (inotifyFd >= 0) ::close(inotifyFd);
    switcher.cleanup();
    return 0;
}
