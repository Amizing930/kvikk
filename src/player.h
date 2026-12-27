#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <QHash>
#include <QPoint>
#include <QVariantMap>

#include "script.h"

// One block in a macro. next and other are indexes in the macro's list, or -1.
struct Node {
    enum Kind {
        Steps,     // plays steps
        Text,      // types text, with {names} filled in
        Number,    // changes a number
        If,        // next when a comparison holds, other when not
        Switch,    // next and other in turn
        Look,      // finds something on screen, or goes to other
        Notify,    // shows a message
        Pattern,   // carries on with what was shown twice
        MoveFound, // the pointer goes to what Look found
    };
    Kind kind = Steps;
    int block = 0;
    std::vector<Step> steps;
    QVariantMap values;
    int next = -1;
    int other = -1;
};

struct Macro {
    enum Mode { Times, Toggle, Hold };
    enum Modifier { Ctrl = 1, Alt = 2, Shift = 4, Super = 8, Letter = 16 };
    std::vector<Node> nodes;
    Mode mode = Times;
    int times = 1;
    // Modifiers to wait for before starting, so they don't mix with what the macro types. Letter is
    // the last letter of a typed word: pressing a key that's already down does nothing.
    int waitFor = 0;
    std::string group; // macros of one group share their numbers
};

// Callbacks from the player. They run on the playing thread.
struct Host {
    std::function<void(const Step &step)> send;
    // A macro started or ended.
    std::function<void()> changed;
    std::function<std::vector<Step>(const QString &text)> type;
    // Typing waits while this is true, or the letters would be shortcuts.
    std::function<bool()> modifierDown;
    std::function<std::optional<QPoint>(const QVariantMap &values)> look;
    std::function<void(const QString &title, const QString &body)> notify;
    // The next steps of a pattern. count starts at 2. Empty ends the macro.
    std::function<std::vector<Step>(const QVariantMap &values, int count)> carryOn;
};

// Virtual keyboard and mouse through /dev/uinput.
class InputDevice {
public:
    static constexpr const char *name = "Kvikk virtual input";
    InputDevice();
    ~InputDevice();
    InputDevice(const InputDevice &) = delete;
    InputDevice &operator=(const InputDevice &) = delete;
    bool valid() const { return m_file >= 0; }
    void send(int type, int code, int value);

private:
    int m_file = -1;
};

// Plays each macro on its own thread. Can be called from any thread.
class Player {
public:
    explicit Player(Host host);
    ~Player();

    // Stops everything, replaces all macros and resets the numbers.
    void setMacros(std::map<std::string, Macro> macros);
    void pressed(const std::string &id);
    void released(const std::string &id);
    // These modifiers were released.
    void letGo(int modifiers);
    // The app a macro belongs to lost focus. Stops macros that repeat, but not ones that play a
    // set number of times, since they may have switched windows themselves.
    void left(const std::string &id);
    void stop(const std::string &id);
    void stopAll();
    bool running(const std::string &id);
    // The current block, or 0 when not playing.
    int activeBlock(const std::string &id);

private:
    struct Run {
        std::thread thread;
        std::atomic<bool> stop{false};
        std::atomic<bool> done{false};
        std::atomic<int> block{0};
        int waitFor = 0; // guarded by mutex
        std::condition_variable wake;
        std::mutex mutex;
    };
    static void requestStop(Run &run);
    void play(Run &run, const Macro &macro);

    // A number, or the name of one.
    double valueOf(const std::string &group, const QString &text);
    QString fill(const std::string &group, const QString &text);

    Host m_host;
    std::mutex m_numbersMutex;
    std::map<std::string, QHash<QString, double>> m_numbers;
    std::mutex m_sendMutex;
    std::mutex m_mutex;
    std::map<std::string, Macro> m_macros;
    std::map<std::string, std::unique_ptr<Run>> m_runs;
};
