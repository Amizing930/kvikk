#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QVariantMap>

#include "player.h"
#include "script.h"

// One block on the canvas. next and other are the ids it is connected to.
struct Block {
    enum Type { Hotkey, Typed, Key, Text, Click, Move, Scroll, Wait, Recording, Color, Words, Notify, Number, If, Switch, Pattern };

    int id = 0;
    Type type = Hotkey;
    double x = 0, y = 0;
    int next = 0; // 0 for no wire
    int other = 0;
    QVariantMap values;

    // Starts a macro. Can't have a wire going in.
    bool starts() const { return type == Hotkey || type == Typed; }
    // Has a second output.
    bool branches() const;

    static QString typeName(Type type);
    // Sets ok to false for an unknown name.
    static Type typeFrom(const QString &name, bool *ok);
    static QVariantMap defaults(Type type);
    // Clamps numbers and rejects unknown fields.
    bool set(const QString &field, const QVariant &value);

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject &object, Block *block);
};

namespace Graph {

const Block *find(const QList<Block> &blocks, int id);
// The steps for typing a text.
Script typing(const QString &text, const Keymap &keymap);
// The steps for one block, or what is wrong with it. Blocks that use the screen or numbers have no
// steps. Not for hotkeys.
Script compile(const Block &block, const Keymap &keymap);
// Builds a macro by following the wires from start. False if a block on the way has a problem.
bool compile(const QList<Block> &blocks, int start, const Keymap &keymap, Macro *macro);

// Recordings look like "120 d 30;80 u 30;5 m 400 300;0 d 272;9 w 1". Each event is the
// milliseconds since the last one, then key down, key up, move or scroll.
std::vector<Step> recorded(const QString &events, int speed);
int recordedMs(const QString &events);

} // namespace Graph
