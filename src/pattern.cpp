#include "pattern.h"

#include <QDate>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <linux/input-event-codes.h>

#include <cstdlib>

#include "graph.h"

namespace {

// Pixels of movement to ignore, since nobody clicks the exact same spot twice.
constexpr int jitter = 6;

const QSet<int> &modifiers() {
    static const QSet<int> codes{KEY_LEFTCTRL, KEY_RIGHTCTRL, KEY_LEFTSHIFT, KEY_RIGHTSHIFT, KEY_LEFTALT,
                                 KEY_RIGHTALT, KEY_LEFTMETA, KEY_RIGHTMETA};
    return codes;
}

// Sequences that start over.
const QList<QStringList> &cycles() {
    static const QList<QStringList> all{
        {"monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday"},
        {"mon", "tue", "wed", "thu", "fri", "sat", "sun"},
        {"mandag", "tirsdag", "onsdag", "torsdag", "fredag", "lørdag", "søndag"},
        {"january", "february", "march", "april", "may", "june", "july", "august", "september", "october", "november", "december"},
        {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"},
        {"januar", "februar", "mars", "april", "mai", "juni", "juli", "august", "september", "oktober", "november", "desember"},
        {"januar", "februar", "marts", "april", "maj", "juni", "juli", "august", "september", "oktober", "november", "december"}};
    return all;
}

int wrap(qint64 value, int size) { return int(((value % size) + size) % size); }

QStringList pieces(const QString &text) {
    // Match dates first, or their numbers would count separately.
    static const QRegularExpression piece("\\d{4}-\\d{2}-\\d{2}|\\d{1,2}\\.\\d{1,2}\\.\\d{4}|\\d+|\\p{L}+|[^\\d\\p{L}]+");
    QStringList found;
    for (auto it = piece.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    return found;
}

QString pieceAt(const QString &a, const QString &b, int count) {
    if (a == b)
        return a;
    for (const char *format : {"yyyy-MM-dd", "dd.MM.yyyy", "d.M.yyyy"}) {
        const QDate from = QDate::fromString(a, format), to = QDate::fromString(b, format);
        if (!from.isValid() || !to.isValid())
            continue;
        // Same day in another month: count in months instead of days.
        const int months = (to.year() - from.year()) * 12 + to.month() - from.month();
        const QDate next = from.day() == to.day() ? from.addMonths(months * count) : from.addDays(from.daysTo(to) * count);
        return next.toString(format);
    }
    bool numberA = false, numberB = false;
    const qint64 x = a.toLongLong(&numberA), y = b.toLongLong(&numberB);
    if (numberA && numberB) {
        const qint64 value = x + (y - x) * count;
        // Keep leading zeros: 007, 008.
        const bool padded = (a.size() > 1 && a.startsWith('0')) || (b.size() > 1 && b.startsWith('0'));
        const QString digits = QString::number(std::abs(value));
        return (value < 0 ? "-" : "") + (padded ? digits.rightJustified(qMax(a.size(), b.size()), '0') : digits);
    }
    for (const QStringList &cycle : cycles()) {
        const qsizetype i = cycle.indexOf(a.toLower()), j = cycle.indexOf(b.toLower());
        if (i < 0 || j < 0)
            continue;
        QString next = cycle[wrap(i + qint64(j - i) * count, cycle.size())];
        if (b == b.toUpper())
            return next.toUpper();
        if (b.front().isUpper())
            next[0] = next[0].toUpper();
        return next;
    }
    auto letter = [](const QString &text) { return text.size() == 1 && text[0].toLower() >= 'a' && text[0].toLower() <= 'z'; };
    if (letter(a) && letter(b) && a[0].isUpper() == b[0].isUpper()) {
        const char16_t base = a[0].isUpper() ? 'A' : 'a';
        return QChar(char16_t(base + wrap(a[0].unicode() - base + qint64(b[0].unicode() - a[0].unicode()) * count, 26)));
    }
    return {};
}

QPoint pointAt(QPoint a, QPoint b, int count) {
    auto along = [count](int from, int to) { return std::abs(to - from) <= jitter ? from : from + (to - from) * count; };
    return {along(a.x(), b.x()), along(a.y(), b.y())};
}

} // namespace

QList<Pattern::Action> Pattern::read(const QString &events, const Keymap &keymap) {
    QHash<QPair<int, bool>, QString> letters;
    for (const Keymap::Typed &key : keymap.typed())
        letters.insert({key.scanCode - 8, key.shift}, key.text);

    QList<Action> actions;
    QList<int> held;
    // A modifier pressed by itself counts as a key.
    int alone = 0;
    QPoint pointer, pressedAt;
    int waited = 0;
    auto add = [&](Action action) {
        action.waitMs = waited;
        waited = 0;
        actions << action;
    };
    for (const QString &event : events.split(';', Qt::SkipEmptyParts)) {
        const QStringList parts = event.split(' ');
        if (parts.size() < 3)
            continue;
        waited += parts[0].toInt();
        const int number = parts[2].toInt();
        const bool button = number >= BTN_LEFT && number <= BTN_EXTRA;
        if (parts[1] == "m" && parts.size() == 4) {
            pointer = QPoint(number, parts[3].toInt());
        } else if (parts[1] == "w") {
            alone = 0;
            const int notch = number > 0 ? 1 : -1;
            if (!actions.isEmpty() && actions.last().kind == Action::Scroll && (actions.last().amount > 0) == (notch > 0)) {
                actions.last().amount += notch;
                waited = 0;
            } else {
                Action scroll;
                scroll.kind = Action::Scroll;
                scroll.amount = notch;
                add(scroll);
            }
        } else if (parts[1] == "d" && modifiers().contains(number)) {
            if (!held.contains(number))
                held << number;
            alone = number;
        } else if (parts[1] == "u" && modifiers().contains(number)) {
            // Ignore it if it was already held at the start.
            if (held.removeAll(number) && alone == number) {
                Action key;
                key.kind = Action::Keys;
                key.codes = held + QList<int>{number};
                if (number != KEY_LEFTSHIFT && number != KEY_RIGHTSHIFT)
                    add(key);
            }
            alone = 0;
        } else if (parts[1] == "d" && button) {
            alone = 0;
            pressedAt = pointer;
            Action click;
            click.kind = Action::Click;
            click.codes = held + QList<int>{number};
            click.from = click.to = pointer;
            add(click);
        } else if (parts[1] == "u" && button) {
            if (!actions.isEmpty() && actions.last().kind == Action::Click && actions.last().codes.last() == number
                && (pointer - pressedAt).manhattanLength() > jitter * 2) {
                actions.last().kind = Action::Drag;
                actions.last().to = pointer;
                waited = 0;
            }
        } else if (parts[1] == "d") {
            alone = 0;
            const bool shift = held.contains(KEY_LEFTSHIFT) || held.contains(KEY_RIGHTSHIFT);
            const bool typing = held.size() == (shift ? 1 : 0);
            const QString letter = typing ? letters.value({number, shift}) : QString();
            const bool after = !actions.isEmpty() && actions.last().kind == Action::Text;
            if (!letter.isEmpty()) {
                if (after) {
                    actions.last().text += letter;
                    waited = 0;
                } else {
                    Action text;
                    text.text = letter;
                    add(text);
                }
            } else if (number == KEY_BACKSPACE && held.isEmpty() && after) {
                // Backspace removes the typo from the pattern.
                actions.last().text.chop(1);
                waited = 0;
                if (actions.last().text.isEmpty())
                    waited = actions.takeLast().waitMs;
            } else {
                Action key;
                key.kind = Action::Keys;
                key.codes = held + QList<int>{number};
                add(key);
            }
        }
    }
    return actions;
}

QString Pattern::textAt(const QString &first, const QString &second, int count) {
    const QStringList a = pieces(first), b = pieces(second);
    if (a.size() != b.size())
        return {};
    QString text = "";
    for (qsizetype i = 0; i < a.size(); ++i) {
        const QString next = pieceAt(a[i], b[i], count);
        if (next.isNull())
            return {};
        text += next;
    }
    return text;
}

Pattern::Result Pattern::at(const QString &first, const QString &second, int count, const Keymap &keymap) {
    Result result;
    const QList<Action> a = read(first, keymap), b = read(second, keymap);
    if (a.isEmpty() || b.isEmpty()) {
        result.problem = Result::NotShown;
        return result;
    }
    bool same = a.size() == b.size();
    for (qsizetype i = 0; same && i < a.size(); ++i)
        same = a[i].kind == b[i].kind && a[i].codes == b[i].codes && (a[i].amount > 0) == (b[i].amount > 0);
    if (!same) {
        result.problem = Result::DifferentSteps;
        return result;
    }
    for (qsizetype i = 0; i < a.size(); ++i) {
        // Use the timing of the second time, it's usually faster.
        Action next = b[i];
        if (next.kind == Action::Text) {
            next.text = textAt(a[i].text, b[i].text, count);
            if (next.text.isNull()) {
                result.problem = Result::UnclearText;
                result.first = a[i].text;
                result.second = b[i].text;
                result.actions.clear();
                return result;
            }
        }
        next.from = pointAt(a[i].from, b[i].from, count);
        next.to = pointAt(a[i].to, b[i].to, count);
        result.actions << next;
    }
    return result;
}

std::vector<Step> Pattern::play(const QList<Action> &actions, int speed, const QRect &screen, const Keymap &keymap) {
    std::vector<Step> steps;
    auto wait = [&](int ms) {
        Step step;
        step.waitMs = qMax(1, ms);
        steps.push_back(step);
    };
    auto key = [&](int code, bool down) {
        Step step;
        step.type = EV_KEY;
        step.code = static_cast<unsigned short>(code);
        step.value = down;
        step.waitMs = 1;
        steps.push_back(step);
    };
    auto move = [&](QPoint to) {
        Step step;
        step.type = Step::MoveTo;
        step.x = to.x();
        step.y = to.y();
        // Give the window under the pointer time to react.
        step.waitMs = 10;
        steps.push_back(step);
    };
    for (const Action &action : actions) {
        const bool pointer = action.kind == Action::Click || action.kind == Action::Drag;
        // Stop at the edge of the screen.
        if (pointer && !screen.isEmpty() && (!screen.contains(action.from) || !screen.contains(action.to)))
            return {};
        wait(int(qBound(qint64(1), qint64(action.waitMs) * 100 / qMax(1, speed), qint64(60000))));
        if (action.kind == Action::Text) {
            const Script typed = Graph::typing(action.text, keymap);
            steps.insert(steps.end(), typed.steps.begin(), typed.steps.end());
            continue;
        }
        if (action.kind == Action::Scroll) {
            for (int i = 0; i < std::abs(action.amount); ++i) {
                Step step;
                step.type = EV_REL;
                step.code = REL_WHEEL;
                step.value = action.amount > 0 ? 1 : -1;
                step.waitMs = 5;
                steps.push_back(step);
            }
            continue;
        }
        if (pointer)
            move(action.from);
        for (int code : action.codes)
            key(code, true);
        if (action.kind == Action::Drag) {
            // Some apps need a move in between to notice a drag.
            move((action.from + action.to) / 2);
            move(action.to);
        }
        for (auto code = action.codes.crbegin(); code != action.codes.crend(); ++code)
            key(*code, false);
    }
    return steps;
}
