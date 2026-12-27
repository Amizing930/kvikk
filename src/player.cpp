#include "player.h"

#include <QRegularExpression>

#include <fcntl.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <set>

InputDevice::InputDevice() {
    m_file = open("/dev/uinput", O_WRONLY | O_CLOEXEC);
    if (m_file < 0)
        return;
    ioctl(m_file, UI_SET_EVBIT, EV_KEY);
    for (int key = KEY_ESC; key <= KEY_MICMUTE; ++key)
        ioctl(m_file, UI_SET_KEYBIT, key);
    for (int button = BTN_LEFT; button <= BTN_EXTRA; ++button)
        ioctl(m_file, UI_SET_KEYBIT, button);
    ioctl(m_file, UI_SET_EVBIT, EV_REL);
    for (int axis : {REL_X, REL_Y, REL_WHEEL})
        ioctl(m_file, UI_SET_RELBIT, axis);
    uinput_setup setup{};
    std::snprintf(setup.name, sizeof setup.name, "%s", name);
    setup.id.bustype = BUS_VIRTUAL;
    if (ioctl(m_file, UI_DEV_SETUP, &setup) < 0 || ioctl(m_file, UI_DEV_CREATE) < 0) {
        close(m_file);
        m_file = -1;
    }
}

InputDevice::~InputDevice() {
    if (m_file < 0)
        return;
    ioctl(m_file, UI_DEV_DESTROY);
    close(m_file);
}

void InputDevice::send(int type, int code, int value) {
    if (m_file < 0)
        return;
    input_event events[2]{};
    events[0].type = static_cast<unsigned short>(type);
    events[0].code = static_cast<unsigned short>(code);
    events[0].value = value;
    events[1].type = EV_SYN;
    events[1].code = SYN_REPORT;
    if (write(m_file, events, sizeof events) != static_cast<ssize_t>(sizeof events))
        std::perror("kvikk: /dev/uinput");
}

Player::Player(Host host) : m_host(std::move(host)) {}

Player::~Player() { setMacros({}); }

void Player::requestStop(Run &run) {
    {
        std::lock_guard lock(run.mutex);
        run.stop = true;
    }
    run.wake.notify_all();
}

void Player::setMacros(std::map<std::string, Macro> macros) {
    std::lock_guard lock(m_mutex);
    for (auto &[id, run] : m_runs)
        requestStop(*run);
    for (auto &[id, run] : m_runs)
        run->thread.join();
    m_runs.clear();
    m_macros = std::move(macros);
    std::lock_guard numbers(m_numbersMutex);
    m_numbers.clear();
}

void Player::pressed(const std::string &id) {
    std::lock_guard lock(m_mutex);
    const auto macro = m_macros.find(id);
    if (macro == m_macros.end())
        return;
    if (const auto old = m_runs.find(id); old != m_runs.end()) {
        // Pressing the hotkey again stops the macro, in every mode.
        const bool playing = !old->second->done;
        requestStop(*old->second);
        old->second->thread.join();
        m_runs.erase(old);
        if (playing)
            return;
    }
    auto &run = m_runs[id] = std::make_unique<Run>();
    run->waitFor = macro->second.waitFor;
    // Safe to keep a reference: setMacros waits for all runs before it changes m_macros.
    run->thread = std::thread([this, &run = *run, &macro = macro->second] { play(run, macro); });
}

void Player::released(const std::string &id) {
    std::lock_guard lock(m_mutex);
    const auto macro = m_macros.find(id);
    const auto run = m_runs.find(id);
    if (macro != m_macros.end() && macro->second.mode == Macro::Hold && run != m_runs.end())
        requestStop(*run->second);
}

void Player::letGo(int modifiers) {
    std::lock_guard lock(m_mutex);
    for (auto &[id, run] : m_runs) {
        {
            std::lock_guard waiting(run->mutex);
            run->waitFor &= ~modifiers;
        }
        run->wake.notify_all();
    }
}

void Player::left(const std::string &id) {
    std::lock_guard lock(m_mutex);
    const auto macro = m_macros.find(id);
    const auto run = m_runs.find(id);
    if (macro != m_macros.end() && macro->second.mode != Macro::Times && run != m_runs.end())
        requestStop(*run->second);
}

void Player::stop(const std::string &id) {
    std::lock_guard lock(m_mutex);
    if (const auto run = m_runs.find(id); run != m_runs.end())
        requestStop(*run->second);
}

void Player::stopAll() {
    std::lock_guard lock(m_mutex);
    for (auto &[id, run] : m_runs)
        requestStop(*run);
}

bool Player::running(const std::string &id) {
    std::lock_guard lock(m_mutex);
    const auto run = m_runs.find(id);
    return run != m_runs.end() && !run->second->done;
}

int Player::activeBlock(const std::string &id) {
    std::lock_guard lock(m_mutex);
    const auto run = m_runs.find(id);
    return run != m_runs.end() && !run->second->done ? run->second->block.load() : 0;
}

double Player::valueOf(const std::string &group, const QString &text) {
    bool ok = false;
    const double number = text.trimmed().toDouble(&ok);
    if (ok)
        return number;
    std::lock_guard lock(m_numbersMutex);
    return m_numbers[group].value(text.trimmed().toLower());
}

QString Player::fill(const std::string &group, const QString &text) {
    static const QRegularExpression name("\\{([^{}\n]+)\\}");
    std::lock_guard lock(m_numbersMutex);
    const auto &numbers = m_numbers[group];
    QString filled;
    qsizetype end = 0;
    for (auto it = name.globalMatch(text); it.hasNext();) {
        const auto match = it.next();
        const auto number = numbers.constFind(match.captured(1).trimmed().toLower());
        filled += text.mid(end, match.capturedStart() - end);
        // Leave unknown names as they are.
        filled += number == numbers.constEnd() ? match.captured() : QString::number(*number, 'g', 12);
        end = match.capturedEnd();
    }
    return filled + text.mid(end);
}

void Player::play(Run &run, const Macro &macro) {
    // Without this the kernel can add 50 microseconds to each wait.
    prctl(PR_SET_TIMERSLACK, 1UL);
    if (m_host.changed)
        m_host.changed();

    {
        // Give up after 10 seconds, in case the release was missed.
        std::unique_lock lock(run.mutex);
        if (!run.wake.wait_for(lock, std::chrono::seconds(10), [&run] { return run.stop || run.waitFor == 0; }))
            run.stop = true;
    }

    std::set<unsigned short> held;
    auto send = [&](const Step &step) {
        if (step.type == EV_KEY) {
            if (step.value)
                held.insert(step.code);
            else
                held.erase(step.code);
        }
        std::lock_guard lock(m_sendMutex);
        m_host.send(step);
    };
    // Count from the previous deadline, so small delays don't add up.
    auto deadline = std::chrono::steady_clock::now();
    auto pause = [&](int ms) {
        deadline = std::max(deadline, std::chrono::steady_clock::now() - std::chrono::milliseconds(1))
                   + std::chrono::milliseconds(ms);
        std::unique_lock lock(run.mutex);
        run.wake.wait_until(lock, deadline, [&run] { return run.stop.load(); });
    };
    std::minstd_rand random(std::random_device{}());
    auto playSteps = [&](const std::vector<Step> &steps, bool typing = false) {
        for (const Step &step : steps) {
            while (typing && !run.stop && step.type == EV_KEY && step.value && m_host.modifierDown && m_host.modifierDown())
                pause(10);
            if (run.stop)
                return;
            if (step.type)
                send(step);
            pause(step.waitMs + (step.randomMs > 0 ? std::uniform_int_distribution<int>(0, step.randomMs)(random) : 0));
        }
    };

    std::optional<QPoint> found;
    int round = 0;
    for (int at = 0; !run.stop && at < int(macro.nodes.size());) {
        const Node &node = macro.nodes[at];
        run.block = node.block;
        int next = node.next;
        auto text = [&](const char *field) { return node.values.value(field).toString(); };
        auto value = [&](const char *field) { return valueOf(macro.group, text(field)); };
        switch (node.kind) {
        case Node::Steps:
            playSteps(node.steps);
            break;
        case Node::Text:
            playSteps(m_host.type ? m_host.type(fill(macro.group, text("text"))) : std::vector<Step>(), true);
            break;
        case Node::Number: {
            const double a = value("a"), b = value("b"), old = value("name");
            double result = a;
            switch (node.values.value("operation").toInt()) {
            case 1: result = old + a; break;
            case 2: result = old - a; break;
            case 3: result = old * a; break;
            case 4: result = a == 0 ? 0 : old / a; break;
            case 5: {
                // Whole numbers, both ends included.
                const double low = std::ceil(std::min(a, b)), high = std::floor(std::max(a, b));
                result = high < low ? low : std::floor(std::uniform_real_distribution<double>(low, high + 1)(random));
                break;
            }
            }
            std::lock_guard lock(m_numbersMutex);
            m_numbers[macro.group][text("name").trimmed().toLower()] = result;
            break;
        }
        case Node::If: {
            const double a = value("a"), b = value("b");
            const int compare = node.values.value("compare").toInt();
            const bool holds = compare == 0 ? qFuzzyCompare(a + 1, b + 1) : compare == 1 ? a > b : a < b;
            next = holds ? node.next : node.other;
            break;
        }
        case Node::Switch: {
            std::lock_guard lock(m_numbersMutex);
            // The line break keeps it apart from number names.
            double &state = m_numbers[macro.group]["\n" + QString::number(node.block)];
            state = state == 0 ? 1 : 0;
            next = state == 1 ? node.next : node.other;
            break;
        }
        case Node::Look: {
            const bool once = node.values.value("wait").toInt() == 1;
            std::optional<QPoint> seen;
            while (!run.stop) {
                seen = m_host.look ? m_host.look(node.values) : std::nullopt;
                if (seen || once)
                    break;
                pause(10);
            }
            if (seen)
                found = seen;
            else
                next = node.other;
            break;
        }
        case Node::Notify:
            if (m_host.notify)
                m_host.notify(fill(macro.group, text("title")), fill(macro.group, text("body")));
            // Don't flood the desktop with messages.
            pause(250);
            break;
        case Node::Pattern: {
            const QString counter = "\n" + QString::number(node.block);
            int done = 0;
            {
                std::lock_guard lock(m_numbersMutex);
                done = int(m_numbers[macro.group].value(counter));
            }
            const auto steps = m_host.carryOn ? m_host.carryOn(node.values, done + 2) : std::vector<Step>();
            if (steps.empty()) {
                run.stop = true;
                break;
            }
            playSteps(steps);
            // If it was stopped halfway, do it again next time.
            if (!run.stop) {
                std::lock_guard lock(m_numbersMutex);
                m_numbers[macro.group][counter] = done + 1;
            }
            break;
        }
        case Node::MoveFound:
            if (found) {
                Step step;
                step.type = Step::MoveTo;
                step.x = found->x();
                step.y = found->y();
                send(step);
            }
            break;
        }
        // Keep a loop without key presses from using a whole CPU core.
        if (node.kind != Node::Steps)
            pause(1);
        if (next < 0) {
            if (macro.mode == Macro::Times && ++round >= macro.times)
                break;
            next = 0;
        }
        at = next;
    }
    // Release every key that is still down.
    for (unsigned short code : std::set<unsigned short>(held)) {
        Step release;
        release.type = EV_KEY;
        release.code = code;
        send(release);
    }
    run.done = true;
    if (m_host.changed)
        m_host.changed();
}
