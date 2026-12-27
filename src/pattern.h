#pragma once

#include <QList>
#include <QPoint>
#include <QRect>
#include <QString>

#include <vector>

#include "script.h"

// Compares two recordings and works out what comes next. Numbers, letters, dates and weekdays
// count on, and clicks keep moving by the same distance.
namespace Pattern {

// A recorded action, instead of single key events.
struct Action {
    enum Kind { Text, Keys, Click, Drag, Scroll };
    Kind kind = Text;
    int waitMs = 0; // wait before it
    QString text;
    QList<int> codes; // modifiers first, then the key or button
    QPoint from, to;
    int amount = 0;
    bool operator==(const Action &other) const {
        return kind == other.kind && text == other.text && codes == other.codes && from == other.from && to == other.to && amount == other.amount;
    }
};

QList<Action> read(const QString &events, const Keymap &keymap);

// The text for step count, where 0 is first and 1 is second. Null if there's no pattern.
QString textAt(const QString &first, const QString &second, int count);

struct Result {
    enum Problem { None, NotShown, DifferentSteps, UnclearText };
    Problem problem = None;
    QString first, second; // the texts without a pattern
    QList<Action> actions;
};
Result at(const QString &first, const QString &second, int count, const Keymap &keymap);

// The steps to play, with speed in percent. Empty if a click would be outside of screen.
std::vector<Step> play(const QList<Action> &actions, int speed, const QRect &screen, const Keymap &keymap);

} // namespace Pattern
