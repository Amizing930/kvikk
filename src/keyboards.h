#pragma once

#include <QHash>
#include <QObject>
#include <QProcess>
#include <QSet>

#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "apps.h"
#include "desktop.h"

// Decides what each key press does. Has no devices of its own, so it can be tested.
class KeyWatcher {
public:
    struct Event {
        enum Kind { Pressed, Released, LetGo, Recorded, Left } kind;
        std::string text;
        int modifier = 0;
    };

    void bind(const QList<Hotkey> &hotkeys, const QList<Trigger> &triggers, const Keymap &keymap, bool letGo);
    void record(bool on) { m_recording = on; }
    bool wantsKeys() const { return !m_hotkeys.isEmpty() || !m_triggers.isEmpty() || m_recording; }
    // Handles a key or button and adds what happened to events. Returns whether to pass it on to the
    // desktop.
    bool key(int code, bool down, std::deque<Event> *events);
    // Another app is in front. Adds the hotkeys that stopped working to events.
    void setApp(const QString &app, std::deque<Event> *events);
    // Ctrl, Alt or Super is down.
    bool modifierDown() const;
    void wheel(int amount, std::deque<Event> *events);
    // All keys are up, for example after a keyboard was unplugged.
    void reset();

private:
    struct Bound { int code; int modifiers; std::string id; QString app; };

    bool works(const Bound &hotkey) const;

    void typed(int code, std::deque<Event> *events);

    QList<Bound> m_hotkeys;
    QList<Trigger> m_triggers;
    QHash<QPair<int, bool>, QString> m_letters;
    QSet<int> m_lastLetters;
    QString m_last;
    QString m_app;
    QSet<int> m_down;
    std::map<int, std::string> m_held; // hotkeys that are down, by key code
    bool m_letGo = false;
    bool m_recording = false;
};

// Tells when the user switches to another keyboard layout, on KDE and GNOME.
class LayoutWatcher : public QObject {
    Q_OBJECT

public:
    LayoutWatcher();
    ~LayoutWatcher() override;

signals:
    void changed();

private:
    QProcess m_gsettings;
};

// Hotkeys on desktops that don't have them for apps, like GNOME and KDE. Takes over the keyboards in
// /dev/input and passes every key on through a virtual one, except the hotkeys.
class Keyboards : public Desktop {
public:
    using Pressed = std::function<void(const std::string &id, bool down)>;
    using Recorded = std::function<void(const std::string &event)>;
    using LetGo = std::function<void(int modifier)>;
    using Reloaded = std::function<void()>;
    // A hotkey stopped working because another app got focus.
    using Left = std::function<void(const std::string &id)>;
    // knowsApps() has changed. Called on another thread.
    using Found = std::function<void()>;

    // reloaded runs on the thread that made this, when keymap() has changed.
    Keyboards(Pressed pressed, Reloaded reloaded, Recorded recorded, LetGo letGo, Left left, Found found);
    ~Keyboards() override;

    QString bind(const QList<Hotkey> &hotkeys, const QList<Trigger> &triggers, const Keymap &keymap, bool letGo) override;
    QString record(bool on) override;
    Keymap keymap() const override;
    void movePointer(QPoint to) override;
    bool needsPermission() const override;
    bool modifierDown() const override;
    std::optional<QPoint> pointer() const override;
    QJsonArray binds() const override;
    QJsonArray windows() const override;
    bool knowsApps() const override;
    void focusWindow() override;

private:
    struct Device { int file = -1; bool keyboard = false; bool grabbed = false; };

    void listen();
    void report();
    void scan();
    void grab();
    void readFrom(Device &device);
    void readLights();
    void wake();

    Pressed m_pressed;
    Recorded m_recorded;
    LetGo m_letGo;
    Left m_left;
    LayoutWatcher m_layout;

    // Only used by the listening thread.
    std::map<std::string, Device> m_devices;

    mutable std::mutex m_mutex; // for the next four
    KeyWatcher m_watcher;
    std::deque<KeyWatcher::Event> m_events;
    bool m_quitting = false;
    bool m_denied = false;
    std::condition_variable m_more;

    int m_keys = -1;    // virtual keyboard
    int m_pointer = -1; // virtual pointer with absolute positions
    int m_wake = -1;
    int m_changes = -1; // inotify
    std::thread m_listener;
    // Macros start from their own thread. If one is slow, the keyboard still works.
    std::thread m_reporter;
    // Last, so it goes away first.
    std::unique_ptr<Apps> m_apps;
};
