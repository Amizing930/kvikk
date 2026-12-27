#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <functional>
#include <thread>

#include "desktop.h"

// Global hotkeys through Hyprland's sockets. Hyprland sends an event for each bind, and a separate
// thread reads them so a busy window doesn't delay macros. The config files are never changed.
// Binds are lost when Hyprland reloads, so they have to be made again.
class Hotkeys : public Desktop {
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
    ~Hotkeys() override;

    static QString socketDirectory();
    QString bind(const QList<Hotkey> &hotkeys, const QList<Trigger> &triggers = {}, const Keymap &keymap = Keymap(), bool letGo = false) override;
    QString record(bool on) override;
    Keymap keymap() const override;
    void movePointer(QPoint to) override;
    std::optional<QPoint> pointer() const override;
    QJsonArray binds() const override;
    QJsonArray windows() const override;
    bool knowsApps() const override { return true; }
    void focusWindow() override;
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
    // Reports when a modifier or the last letter of a word is released.
    static QByteArray letGoScript(const QList<Trigger> &triggers, const Keymap &keymap);
    // Scan codes of the keys that finish a word.
    static QSet<int> lastLetters(const QList<Trigger> &triggers, const Keymap &keymap);
    // The value in Hyprland's answer to getoption.
    static QString optionIn(const QByteArray &answer);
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
