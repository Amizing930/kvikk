#pragma once

#include <QColor>
#include <QJsonArray>
#include <QObject>
#include <QRect>
#include <QTimer>
#include <QVariantMap>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>

#include "graph.h"
#include "desktop.h"
#include "pattern.h"
#include "player.h"
#include "script.h"

// Loads, edits and saves the macros, and gives them to the player and to Hyprland.
class Backend : public QObject {
    Q_OBJECT
    // Per macro: id, name, enabled, keys, problem, playing, canUndo, canRedo and blocks. Per
    // block: id, type, x, y, next, problem and its values.
    Q_PROPERTY(QVariantList macros READ macros NOTIFY changed)
    Q_PROPERTY(bool on READ on WRITE setOn NOTIFY changed)
    Q_PROPERTY(bool playing READ playing NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
    // Seconds left before picking on screen, and the block that asked.
    Q_PROPERTY(int countdown READ countdown NOTIFY pickingChanged)
    Q_PROPERTY(int pickingBlock READ pickingBlock NOTIFY pickingChanged)
    // The block that is recording, or 0.
    Q_PROPERTY(int recordingBlock READ recordingBlock NOTIFY recordingChanged)
    // Show twice: 0 off, 1 before the first time, 2 during the first, 3 during the second.
    Q_PROPERTY(int showing READ showing NOTIFY recordingChanged)
    // Color theme.
    Q_PROPERTY(QString look READ look WRITE setLook NOTIFY lookChanged)
    // Show the tutorial. On until it's done or skipped, but only for new users.
    Q_PROPERTY(bool tutorial READ tutorial WRITE setTutorial NOTIFY tutorialChanged)
    // On desktops other than Hyprland the user has to allow reading the keyboard.
    Q_PROPERTY(bool needsPermission READ needsPermission NOTIFY changed)
    Q_PROPERTY(bool needsScreen READ needsScreen NOTIFY changed)
    Q_PROPERTY(bool knowsApps READ knowsApps NOTIFY changed)
    // On GNOME the user has to turn on our extension first.
    Q_PROPERTY(bool canTurnOnApps READ canTurnOnApps NOTIFY changed)

public:
    static constexpr const char *stopKeys = "CTRL + ALT + Escape";
    static constexpr const char *showKeys = "CTRL + ALT + Return";

    // live = false is for tests: no virtual keyboard and no hotkeys.
    Backend(const QString &file, bool live, QObject *parent = nullptr);
    ~Backend() override;

    static QString defaultFile();

    QVariantList macros() const { return m_view; }
    bool on() const { return m_on; }
    void setOn(bool on);
    bool playing() const { return m_playing; }
    QString problem() const;
    bool needsPermission() const;
    bool needsScreen() const;
    bool canTurnOnApps() const;
    bool knowsApps() const { return !m_desktop || m_desktop->knowsApps(); }
    Q_INVOKABLE void allowKeyboard();
    // share/kvikk.svg without its background and in this color, as a data URL.
    Q_INVOKABLE static QString logo(const QString &color);
    // Takes a screenshot, so the desktop asks the user. Returns whether it's allowed.
    Q_INVOKABLE bool allowScreen();
    int countdown() const { return m_countdown; }
    int pickingBlock() const { return m_countdown > 0 ? m_pickBlock : 0; }
    int recordingBlock() const { return m_recordingBlock; }
    int showing() const { return m_showing; }
    QString look() const { return m_look; }
    void setLook(const QString &look);
    bool tutorial() const { return m_tutorial; }
    void setTutorial(bool tutorial);

    Q_INVOKABLE int add();
    Q_INVOKABLE void remove(int macro);
    Q_INVOKABLE void rename(int macro, const QString &name);
    Q_INVOKABLE void enable(int macro, bool enabled);

    // Inserts a block after another one and moves the rest along. Returns its id.
    Q_INVOKABLE int insertBlock(int macro, const QString &type, int after);
    // Adds a block at a position, connected to from unless that is 0.
    Q_INVOKABLE int dropBlock(int macro, const QString &type, double x, double y, int from, bool other = false);
    // Removes a block and connects its neighbours.
    Q_INVOKABLE void removeBlock(int macro, int block);
    Q_INVOKABLE void moveBlock(int macro, int block, double x, double y);
    // to = 0 removes the wire. other is the block's second output.
    Q_INVOKABLE void connectBlocks(int macro, int from, int to, bool other = false);
    Q_INVOKABLE void setValue(int macro, int block, const QString &field, const QVariant &value);
    Q_INVOKABLE void undo(int macro);
    Q_INVOKABLE void redo(int macro);

    // Turns a key press into a hotkey ("CTRL + F6") or keys to press ("ctrl+c"). Empty for a
    // modifier alone.
    Q_INVOKABLE QString hotkeyFor(int key, int modifiers, int scanCode) const;
    Q_INVOKABLE QString keysFor(int key, int modifiers, int scanCode) const;
    // Fills a block from the screen after three seconds. what is "pointer", "area" or "color".
    Q_INVOKABLE void pick(int macro, int block, const QString &what);
    // Records every key and click until stopRecording or the stop keys.
    Q_INVOKABLE void startRecording(int macro, int block);
    Q_INVOKABLE void stopRecording(bool byKeys = false);
    // Show twice. showKeys marks the start and end of each time, so switching windows isn't
    // recorded.
    Q_INVOKABLE void startShowing(int macro, int block);
    Q_INVOKABLE void showNext();
    // The macro's hotkey after the second time: ends the showing and plays.
    void tryShown(int hotkey);
    // Resets numbers, switches and patterns.
    Q_INVOKABLE void startOver();
    // Adds one recorded event. Called from any thread.
    void recorded(const std::string &event);
    // The blocks playing right now.
    Q_INVOKABLE QList<int> activeBlocks(int macro) const;
    // Limits a hotkey or word to one window class. Empty means everywhere.
    Q_INVOKABLE void setApp(int macro, int block, const QString &app, const QString &name);
    // The open apps, as {app, name}.
    Q_INVOKABLE QVariantList openApps() const;
    static QString appName(const QString &app, const QString &title);
    // Plays a macro once, three seconds after our window loses focus.
    Q_INVOKABLE void tryIt(int macro);
    Q_INVOKABLE void stopTrying();
    // Our window got or lost focus.
    void windowInFront(bool ours);
    Q_INVOKABLE void stopAll();
    // Tells the user once that macros keep running in the background.
    Q_INVOKABLE void windowClosed();
    // Focuses the window, also from another workspace.
    void focusWindow();
    Q_INVOKABLE void turnOnApps();

    // Why a block can't use this hotkey, or empty if it can.
    Q_INVOKABLE QString hotkeyProblem(int macro, int block, const QString &keys, const QString &app = {}) const;
    // A key needed for normal typing, without modifiers.
    bool typingKey(const QString &keys) const;
    // Removes the click or keys that stopped the recording.
    static QStringList trimRecording(QStringList events, bool byKeys);
    // Saves and applies pending changes.
    void flush();

signals:
    void changed();
    void pickingChanged();
    void recordingChanged();
    void lookChanged();
    void tutorialChanged();

private:
    struct Entry {
        QString id, name;
        bool enabled = true;
        QList<Block> blocks;
        QList<QList<Block>> undo, redo;
        QString lastEdit;
    };

    void load();
    void save();
    void apply();
    void bindHotkeys();
    void refresh();
    // Saves an undo step. Edits in a row with the same name share one.
    void remember(Entry &entry, const QString &edit = {});
    void edited();
    void picked(QRect area, QColor color = QColor());
    int macroNamed(const QString &id) const;
    bool compileTrial(const Entry &entry, Macro *macro) const;
    void beginEvents();
    QStringList takeEvents();
    void cancelShowing();
    void tell(const QString &title, const QString &body);
    QString describe(const QList<Pattern::Action> &actions) const;
    void restore(int macro, QList<QList<Block>> &from, QList<QList<Block>> &to);
    Entry *entry(int macro);
    static Block *find(Entry &entry, int block);
    static Block make(const Entry &entry, Block::Type type, double x, double y);
    static std::string playId(const Entry &entry, const Block &block);
    QString blockProblem(int macro, const Block &block) const;
    QString describe(const Script &script) const;

    QString m_file;
    bool m_live;
    bool m_on = true;
    bool m_playing = false;
    QList<Entry> m_macros;
    QVariantList m_view;
    QJsonArray m_desktopBinds;
    Keymap m_keymap;
    QTimer m_pending;
    static std::string trialId(const Entry &entry) { return "trial" + entry.id.toStdString(); }
    QString m_trying; // macro started by tryIt
    int m_tryLeft = 0; // seconds, 0 while playing
    QTimer m_tryTimer;
    bool m_stopBound = false;
    QTimer m_second;
    int m_countdown = 0;
    QString m_pickMacro, m_pickWhat;
    int m_pickBlock = 0;
    QString m_look = "dark";
    bool m_toldBackground = false;
    bool m_tutorial = false;
    bool m_playersChanged = false;
    QString m_recordingMacro;
    std::atomic<int> m_recordingBlock{0};
    int m_showing = 0;
    QString m_firstTime;
    QString m_tryKeys; // hotkey that ends the showing
    QRect m_screen; // all screens together
    std::mutex m_recordMutex;
    QStringList m_record;
    std::chrono::steady_clock::time_point m_recordedAt;
    QString m_fileProblem;
    QString m_desktopProblem;
    bool m_screenAllowed = false;
    bool m_askingForScreen = false;
    std::unique_ptr<InputDevice> m_device;
    std::unique_ptr<Player> m_player;
    std::unique_ptr<Desktop> m_desktop;
};
