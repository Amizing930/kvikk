#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QList>
#include <QPoint>
#include <QSet>
#include <QString>

#include <optional>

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

// What Kvikk needs from the desktop. Hotkeys does it on Hyprland, Keyboards everywhere else.
class Desktop {
public:
    virtual ~Desktop() = default;

    // Replaces all hotkeys and triggers. Returns an error, or empty.
    virtual QString bind(const QList<Hotkey> &hotkeys, const QList<Trigger> &triggers = {}, const Keymap &keymap = Keymap(), bool letGo = false) = 0;
    // Reports every key and button. They still work as normal.
    virtual QString record(bool on) = 0;
    // The user's keyboard layout.
    virtual Keymap keymap() const = 0;
    virtual void movePointer(QPoint to) = 0;
    // Empty when the desktop doesn't tell.
    virtual std::optional<QPoint> pointer() const { return {}; }
    // The desktop's own hotkeys, with modmask, key and description like Hyprland lists them.
    virtual QJsonArray binds() const { return {}; }
    // The open windows, with class and title.
    virtual QJsonArray windows() const { return {}; }
    virtual bool knowsApps() const { return false; }
    virtual void focusWindow() {}
    // The user holds Ctrl, Alt or Super. Can be called from any thread.
    virtual bool modifierDown() const { return false; }
    // The user has to allow reading the keyboard first.
    virtual bool needsPermission() const { return false; }
};
