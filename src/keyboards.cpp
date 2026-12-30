#include "keyboards.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QGuiApplication>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>

#include <dirent.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include "hotkeys.h"
#include "player.h"

namespace {

constexpr int pointerMax = 65535;

int modifierOf(int code) {
    switch (code) {
    case KEY_LEFTCTRL: case KEY_RIGHTCTRL: return Macro::Ctrl;
    case KEY_LEFTALT: case KEY_RIGHTALT: return Macro::Alt;
    case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT: return Macro::Shift;
    case KEY_LEFTMETA: case KEY_RIGHTMETA: return Macro::Super;
    }
    return 0;
}

int modifiersOf(const QSet<int> &down) {
    int modifiers = 0;
    for (int code : down)
        modifiers |= modifierOf(code);
    return modifiers;
}

bool has(const unsigned char *bits, int bit) { return bits[bit / 8] & (1 << (bit % 8)); }

void emitTo(int file, int type, int code, int value) {
    input_event event{};
    event.type = static_cast<unsigned short>(type);
    event.code = static_cast<unsigned short>(code);
    event.value = value;
    (void)!write(file, &event, sizeof event);
}

int create(const char *name, const std::function<void(int)> &setUp) {
    const int file = open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (file < 0)
        return -1;
    setUp(file);
    uinput_setup setup{};
    std::snprintf(setup.name, sizeof setup.name, "%s", name);
    setup.id.bustype = BUS_VIRTUAL;
    if (ioctl(file, UI_DEV_SETUP, &setup) < 0 || ioctl(file, UI_DEV_CREATE) < 0) {
        close(file);
        return -1;
    }
    return file;
}

QString run(const QString &program, const QStringList &arguments) {
    QProcess process;
    process.start(program, arguments);
    return process.waitForFinished(2000) ? QString::fromUtf8(process.readAllStandardOutput()).trimmed() : QString();
}

} // namespace

void KeyWatcher::bind(const QList<Hotkey> &hotkeys, const QList<Trigger> &triggers, const Keymap &keymap, bool letGo) {
    QHash<QString, int> codes;
    for (int code = KEY_MAX; code > 0; --code)
        if (const QString name = keymap.nameOf(unsigned(code) + 8).toLower(); !name.isEmpty())
            codes[name] = code;
    m_hotkeys.clear();
    for (const Hotkey &hotkey : hotkeys) {
        QString name = hotkey.keys.split(" + ").last().toLower();
        // Page Down and Page Up each have two names.
        if (!codes.contains(name))
            name = name == "page_down" ? "next" : name == "page_up" ? "prior" : name;
        if (codes.contains(name))
            m_hotkeys << Bound{codes[name], Hotkeys::modifiersIn(hotkey.keys), hotkey.id.toStdString(), hotkey.app};
    }
    m_triggers = triggers;
    // App-specific words first, so they win.
    std::stable_partition(m_triggers.begin(), m_triggers.end(), [](const Trigger &trigger) { return !trigger.app.isEmpty(); });
    m_letters.clear();
    for (const Keymap::Typed &key : keymap.typed())
        m_letters.insert({key.scanCode - 8, key.shift}, key.text);
    m_lastLetters = Hotkeys::lastLetters(triggers, keymap);
    m_last.clear();
    m_letGo = letGo;
}

bool KeyWatcher::works(const Bound &hotkey) const {
    if (!hotkey.app.isEmpty())
        return hotkey.app.compare(m_app, Qt::CaseInsensitive) == 0;
    // Not in apps that have their own macro for this key.
    return std::none_of(m_hotkeys.begin(), m_hotkeys.end(), [&](const Bound &other) {
        return other.code == hotkey.code && other.modifiers == hotkey.modifiers && !other.app.isEmpty() && works(other);
    });
}

void KeyWatcher::setApp(const QString &app, std::deque<Event> *events) {
    if (app == m_app)
        return;
    QList<Bound> before;
    std::copy_if(m_hotkeys.begin(), m_hotkeys.end(), std::back_inserter(before), [this](const Bound &hotkey) { return works(hotkey); });
    m_app = app;
    m_last.clear();
    for (const Bound &hotkey : std::as_const(before))
        if (!works(hotkey))
            events->push_back({Event::Left, hotkey.id});
}

bool KeyWatcher::key(int code, bool down, std::deque<Event> *events) {
    if (m_recording)
        events->push_back({Event::Recorded, (down ? "d " : "u ") + std::to_string(code)});
    if (!down) {
        m_down.remove(code);
        if (const auto held = m_held.find(code); held != m_held.end()) {
            events->push_back({Event::Released, held->second});
            m_held.erase(held);
            return false;
        }
        if (m_letGo && modifierOf(code))
            events->push_back({Event::LetGo, {}, modifierOf(code)});
        if (m_letGo && m_lastLetters.contains(code + 8))
            events->push_back({Event::LetGo, {}, Macro::Letter});
        return true;
    }
    const int modifiers = modifiersOf(m_down);
    m_down.insert(code);
    for (const Bound &hotkey : std::as_const(m_hotkeys))
        if (hotkey.code == code && hotkey.modifiers == modifiers && works(hotkey)) {
            m_held[code] = hotkey.id;
            events->push_back({Event::Pressed, hotkey.id});
            return false;
        }
    if (!m_triggers.isEmpty() && !(modifiers & ~Macro::Shift))
        typed(code, events);
    return true;
}

void KeyWatcher::typed(int code, std::deque<Event> *events) {
    static const QSet<int> elsewhere{KEY_ENTER, KEY_TAB, KEY_ESC, KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_HOME, KEY_END, BTN_LEFT};
    if (elsewhere.contains(code)) {
        // The cursor moved, so start over.
        m_last.clear();
    } else if (code == KEY_BACKSPACE) {
        m_last.chop(1);
    } else {
        m_last = (m_last + m_letters.value({code, (modifiersOf(m_down) & Macro::Shift) != 0})).right(200);
        for (const Trigger &trigger : std::as_const(m_triggers))
            if ((trigger.app.isEmpty() || trigger.app.compare(m_app, Qt::CaseInsensitive) == 0) && !trigger.text.isEmpty() && m_last.endsWith(trigger.text)) {
                m_last.clear();
                events->push_back({Event::Pressed, trigger.id.toStdString()});
                return;
            }
    }
}

void KeyWatcher::wheel(int amount, std::deque<Event> *events) {
    if (m_recording && amount)
        events->push_back({Event::Recorded, amount > 0 ? "w 1" : "w -1"});
}

LayoutWatcher::LayoutWatcher() {
    if (qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper().contains("KDE")) {
        auto bus = QDBusConnection::sessionBus();
        for (const char *signal : {"layoutChanged", "layoutListChanged"})
            bus.connect("org.kde.keyboard", "/Layouts", "org.kde.KeyboardLayouts", signal, this, SIGNAL(changed()));
        return;
    }
    // Prints a line for each change.
    connect(&m_gsettings, &QProcess::readyReadStandardOutput, this, [this] {
        m_gsettings.readAllStandardOutput();
        emit changed();
    });
    m_gsettings.start("gsettings", {"monitor", "org.gnome.desktop.input-sources"});
}

LayoutWatcher::~LayoutWatcher() {
    m_gsettings.kill();
    m_gsettings.waitForFinished(500);
}

bool KeyWatcher::modifierDown() const { return modifiersOf(m_down) & ~Macro::Shift; }

void KeyWatcher::reset() {
    m_down.clear();
    m_held.clear();
    m_last.clear();
}

Keyboards::Keyboards(Pressed pressed, Reloaded reloaded, Recorded recorded, LetGo letGo, Left left, Found found)
    : m_pressed(std::move(pressed)), m_recorded(std::move(recorded)), m_letGo(std::move(letGo)), m_left(std::move(left)) {
    QObject::connect(&m_layout, &LayoutWatcher::changed, &m_layout, std::move(reloaded));
    m_keys = create("Kvikk keyboard", [](int file) {
        ioctl(file, UI_SET_EVBIT, EV_KEY);
        for (int key = KEY_ESC; key < BTN_MISC; ++key)
            ioctl(file, UI_SET_KEYBIT, key);
        for (int key = KEY_OK; key < BTN_DPAD_UP; ++key)
            ioctl(file, UI_SET_KEYBIT, key);
        ioctl(file, UI_SET_EVBIT, EV_LED);
        for (int light : {LED_NUML, LED_CAPSL, LED_SCROLLL})
            ioctl(file, UI_SET_LEDBIT, light);
    });
    m_pointer = create("Kvikk pointer", [](int file) {
        ioctl(file, UI_SET_EVBIT, EV_KEY);
        for (int button : {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE})
            ioctl(file, UI_SET_KEYBIT, button);
        ioctl(file, UI_SET_EVBIT, EV_ABS);
        for (int axis : {ABS_X, ABS_Y}) {
            ioctl(file, UI_SET_ABSBIT, axis);
            uinput_abs_setup range{};
            range.code = static_cast<unsigned short>(axis);
            range.absinfo.maximum = pointerMax;
            ioctl(file, UI_ABS_SETUP, &range);
        }
    });
    m_wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    m_changes = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    // IN_ATTRIB because udev gives permission a moment after a device shows up.
    inotify_add_watch(m_changes, "/dev/input", IN_CREATE | IN_ATTRIB | IN_DELETE);
    scan();
    m_listener = std::thread([this] { listen(); });
    m_reporter = std::thread([this] { report(); });
    if (Apps::onKde() || Apps::onGnome())
        m_apps = std::make_unique<Apps>([this](const QString &app) {
            {
                std::lock_guard lock(m_mutex);
                m_watcher.setApp(app, &m_events);
            }
            m_more.notify_one();
        }, std::move(found));
}

Keyboards::~Keyboards() {
    {
        std::lock_guard lock(m_mutex);
        m_quitting = true;
    }
    m_more.notify_all();
    wake();
    m_listener.join();
    m_reporter.join();
    // Closing a keyboard gives it back to the desktop.
    for (auto &[path, device] : m_devices)
        close(device.file);
    for (int file : {m_keys, m_pointer, m_wake, m_changes})
        if (file >= 0)
            close(file);
}

void Keyboards::wake() {
    const uint64_t one = 1;
    (void)!write(m_wake, &one, sizeof one);
}

QString Keyboards::bind(const QList<Hotkey> &hotkeys, const QList<Trigger> &triggers, const Keymap &keymap, bool letGo) {
    {
        std::lock_guard lock(m_mutex);
        m_watcher.bind(hotkeys, triggers, keymap, letGo);
    }
    wake();
    return {};
}

QString Keyboards::record(bool on) {
    {
        std::lock_guard lock(m_mutex);
        m_watcher.record(on);
    }
    wake();
    return {};
}

bool Keyboards::modifierDown() const {
    std::lock_guard lock(m_mutex);
    return m_watcher.modifierDown();
}

bool Keyboards::needsPermission() const {
    std::lock_guard lock(m_mutex);
    return m_denied;
}

std::optional<QPoint> Keyboards::pointer() const { return m_apps ? m_apps->pointer() : std::nullopt; }

QJsonArray Keyboards::binds() const { return Apps::binds(); }

QJsonArray Keyboards::windows() const { return m_apps ? m_apps->windows() : QJsonArray(); }

bool Keyboards::knowsApps() const { return m_apps && m_apps->known(); }

void Keyboards::focusWindow() {
    if (m_apps)
        m_apps->focus();
}

Keymap Keyboards::keymap() const {
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper();
    if (desktop.contains("KDE")) {
        // Which of the layouts is in use now.
        QDBusInterface layouts("org.kde.keyboard", "/Layouts", "org.kde.KeyboardLayouts");
        const int index = int(QDBusReply<uint>(layouts.call("getLayout")).value());
        const QSettings settings(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/kxkbrc", QSettings::IniFormat);
        const QString layout = settings.value("Layout/LayoutList").toStringList().value(index);
        if (settings.value("Layout/Use").toBool() && !layout.isEmpty())
            return Keymap(layout, settings.value("Layout/VariantList").toStringList().value(index));
    } else {
        // Like [('xkb', 'no'), ('xkb', 'us+dvorak')], with the one in use first in mru-sources.
        static const QRegularExpression source("\\('xkb', '([^'+]+)\\+?([^']*)'\\)");
        for (const char *key : {"mru-sources", "sources"})
            if (const auto match = source.match(run("gsettings", {"get", "org.gnome.desktop.input-sources", key})); match.hasMatch())
                return Keymap(match.captured(1), match.captured(2));
    }
    const QDBusInterface system("org.freedesktop.locale1", "/org/freedesktop/locale1", "org.freedesktop.locale1", QDBusConnection::systemBus());
    const QString layout = system.property("X11Layout").toString().section(',', 0, 0);
    return layout.isEmpty() ? Keymap() : Keymap(layout, system.property("X11Variant").toString().section(',', 0, 0));
}

void Keyboards::movePointer(QPoint to) {
    const QScreen *screen = QGuiApplication::primaryScreen();
    if (m_pointer < 0 || !screen)
        return;
    const QRect all = screen->virtualGeometry();
    auto scaled = [](int at, int from, int size) { return int((qBound(0, at - from, size - 1) + 0.5) * pointerMax / qMax(1, size)); };
    emitTo(m_pointer, EV_ABS, ABS_X, scaled(to.x(), all.x(), all.width()));
    emitTo(m_pointer, EV_ABS, ABS_Y, scaled(to.y(), all.y(), all.height()));
    emitTo(m_pointer, EV_SYN, SYN_REPORT, 0);
}

void Keyboards::scan() {
    bool denied = false, keyboards = false;
    DIR *folder = opendir("/dev/input");
    while (const dirent *entry = folder ? readdir(folder) : nullptr) {
        if (std::strncmp(entry->d_name, "event", 5) != 0)
            continue;
        const std::string path = std::string("/dev/input/") + entry->d_name;
        if (const auto known = m_devices.find(path); known != m_devices.end()) {
            keyboards = keyboards || known->second.keyboard;
            continue;
        }
        const int file = open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (file < 0) {
            denied = denied || errno == EACCES;
            continue;
        }
        char name[256] = "";
        unsigned char keys[KEY_MAX / 8 + 1] = {}, axes[REL_MAX / 8 + 1] = {};
        ioctl(file, EVIOCGNAME(sizeof name - 1), name);
        ioctl(file, EVIOCGBIT(EV_KEY, sizeof keys), keys);
        ioctl(file, EVIOCGBIT(EV_REL, sizeof axes), axes);
        Device device;
        device.file = file;
        // A device that is also a mouse is only read, because its movements aren't passed on.
        device.keyboard = has(keys, KEY_A) && has(keys, KEY_Z) && has(keys, KEY_ENTER) && !has(axes, REL_X);
        const bool useful = device.keyboard || has(keys, BTN_LEFT) || has(keys, KEY_F1) || has(keys, KEY_A);
        // Not our own, so a macro can't start a macro.
        if (!useful || std::strncmp(name, "Kvikk", 5) == 0) {
            close(file);
            continue;
        }
        keyboards = keyboards || device.keyboard;
        m_devices[path] = device;
    }
    if (folder)
        closedir(folder);
    std::lock_guard lock(m_mutex);
    m_denied = denied && !keyboards;
}

void Keyboards::grab() {
    bool wanted;
    {
        std::lock_guard lock(m_mutex);
        wanted = m_watcher.wantsKeys() && m_keys >= 0;
    }
    for (auto &[path, device] : m_devices) {
        if (!device.keyboard || device.grabbed == wanted)
            continue;
        // Wait until no key is down. Otherwise the desktop never hears that it was released.
        unsigned char down[KEY_MAX / 8 + 1] = {};
        ioctl(device.file, EVIOCGKEY(sizeof down), down);
        if (std::any_of(std::begin(down), std::end(down), [](unsigned char bits) { return bits != 0; }))
            continue;
        if (ioctl(device.file, EVIOCGRAB, wanted ? 1 : 0) == 0)
            device.grabbed = wanted;
    }
}

void Keyboards::readFrom(Device &device) {
    input_event events[64];
    const ssize_t size = read(device.file, events, sizeof events);
    if (size < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (size <= 0) {
        // It was unplugged. Let go of everything, in case a key was down.
        close(device.file);
        device.file = -1;
        for (int key = KEY_ESC; device.grabbed && key < BTN_MISC; ++key)
            emitTo(m_keys, EV_KEY, key, 0);
        emitTo(m_keys, EV_SYN, SYN_REPORT, 0);
        std::lock_guard lock(m_mutex);
        m_watcher.reset();
        return;
    }
    bool sent = false;
    for (ssize_t i = 0; i < size / ssize_t(sizeof *events); ++i) {
        const input_event &event = events[i];
        // The desktop repeats held keys itself, so skip value 2.
        if (event.type == EV_KEY && event.value != 2) {
            bool pass;
            {
                std::lock_guard lock(m_mutex);
                pass = m_watcher.key(event.code, event.value != 0, &m_events);
            }
            if (pass && device.grabbed) {
                emitTo(m_keys, EV_KEY, event.code, event.value);
                emitTo(m_keys, EV_SYN, SYN_REPORT, 0);
            }
            sent = true;
        } else if (event.type == EV_REL && event.code == REL_WHEEL) {
            std::lock_guard lock(m_mutex);
            m_watcher.wheel(event.value, &m_events);
            sent = true;
        }
    }
    if (sent)
        m_more.notify_one();
}

// Caps Lock and the other lights: the desktop sets them on our keyboard, so copy them.
void Keyboards::readLights() {
    input_event event;
    while (read(m_keys, &event, sizeof event) == ssize_t(sizeof event))
        if (event.type == EV_LED)
            for (auto &[path, device] : m_devices)
                if (device.grabbed) {
                    emitTo(device.file, EV_LED, event.code, event.value);
                    emitTo(device.file, EV_SYN, SYN_REPORT, 0);
                }
}

void Keyboards::listen() {
    while (true) {
        {
            std::lock_guard lock(m_mutex);
            if (m_quitting)
                return;
        }
        grab();
        std::vector<pollfd> waits{{m_wake, POLLIN, 0}, {m_changes, POLLIN, 0}, {m_keys, POLLIN, 0}};
        std::vector<Device *> devices;
        for (auto &[path, device] : m_devices) {
            waits.push_back({device.file, POLLIN, 0});
            devices.push_back(&device);
        }
        if (poll(waits.data(), waits.size(), -1) < 0)
            continue;
        if (waits[0].revents) {
            uint64_t count;
            (void)!read(m_wake, &count, sizeof count);
        }
        if (waits[2].revents)
            readLights();
        for (size_t i = 0; i < devices.size(); ++i)
            if (waits[i + 3].revents)
                readFrom(*devices[i]);
        for (auto it = m_devices.begin(); it != m_devices.end();)
            it = it->second.file < 0 ? m_devices.erase(it) : std::next(it);
        if (waits[1].revents) {
            char buffer[4096];
            while (read(m_changes, buffer, sizeof buffer) > 0) {
            }
            scan();
        }
    }
}

void Keyboards::report() {
    std::unique_lock lock(m_mutex);
    while (true) {
        m_more.wait(lock, [this] { return m_quitting || !m_events.empty(); });
        if (m_quitting)
            return;
        const KeyWatcher::Event event = m_events.front();
        m_events.pop_front();
        lock.unlock();
        switch (event.kind) {
        case KeyWatcher::Event::Pressed: m_pressed(event.text, true); break;
        case KeyWatcher::Event::Released: m_pressed(event.text, false); break;
        case KeyWatcher::Event::LetGo: m_letGo(event.modifier); break;
        case KeyWatcher::Event::Recorded: m_recorded(event.text); break;
        case KeyWatcher::Event::Left: m_left(event.text); break;
        }
        lock.lock();
    }
}
