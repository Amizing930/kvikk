#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <functional>
#include <thread>

#include "script.h"

struct Hotkey {
    QString id;   // letters and digits only
    QString keys; // "CTRL + F6"
    // Window class it works in, or empty for all. Beats a hotkey with the same keys that works
    // everywhere.
    QString app = {};
};

// A word that starts a macro when typed.
struct Trigger {
    QString id;
    QString text;
    QString app = {};
};

// Global hotkeys through Hyprland's sockets. Hyprland sends an event for each bind, and a separate
// thread reads them so a busy window doesn't delay macros. The config files are never changed.
// Binds are lost when Hyprland reloads, so they have to be made again.
class Hotkeys {
public:
    // These are all called on the listening thread.
    using Pressed = std::function<void(const std::string &id, bool down)>;
    // Hyprland reloaded and dropped all binds.
    using Reloaded = std::function<void()>;
    // A modifier was released, as its Macro::Modifier.
    using LetGo = std::function<void(int modifier)>;
    // A hotkey stopped working because another app got focus.
    using Left = std::function<void(const std::string &id)>;
    // "d 30" and "u 30" for keys and buttons by event code, "w 1" and "w -1" for the wheel.
    using Recorded = std::function<void(const std::string &event)>;

    Hotkeys(const QString &directory, Pressed pressed, Reloaded reloaded, Recorded recorded = {}, LetGo letGo = {}, Left left = {});
    ~Hotkeys();

    static QString socketDirectory();
    // Replaces all hotkeys and triggers. Returns Hyprland's error, or empty.
    QString bind(const QList<Hotkey> &hotkeys, const QList<Trigger> &triggers = {}, const Keymap &keymap = Keymap(), bool letGo = false);
    // Reports every key and button. They still work as normal.
    QString record(bool on);
    // Sends one request to Hyprland and returns the answer.
    QByteArray request(const QByteArray &command) const;

    static bool validKeys(const QString &keys);
    static QByteArray script(const QList<Hotkey> &hotkeys);
    // Words are matched inside Hyprland, against the last letters typed. Only a match is sent to
    // us.
    static QByteArray triggerScript(const QList<Trigger> &triggers, const Keymap &keymap);
    // Turns app-specific hotkeys on and off when the focus changes. Runs inside Hyprland so it's
    // never late.
    static QByteArray watchScript();
    static QByteArray recordScript(bool on);
    // Reports when a modifier is released.
    static QByteArray letGoScript();
    // The Macro::Modifiers in a hotkey.
    static int modifiersIn(const QString &keys);

private:
    QString evaluate(const QByteArray &lua) const;
    void listen();

    QString m_directory;
    Pressed m_pressed;
    Reloaded m_reloaded;
    Recorded m_recorded;
    LetGo m_letGo;
    Left m_left;
    int m_quit = -1;
    std::thread m_thread;
};
