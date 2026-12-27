#pragma once

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

struct xkb_context;
struct xkb_keymap;

// One step: change one input value, then wait.
struct Step {
    static constexpr unsigned short MoveTo = 0xffff; // the pointer goes to x, y

    unsigned short type = 0; // EV_KEY, EV_REL, MoveTo, or 0 to only wait
    unsigned short code = 0;
    int value = 0;
    int waitMs = 0;
    int randomMs = 0; // up to this much longer, new each time
    int x = 0, y = 0;
    int block = 0;    // the block on the canvas it came from
};

// Finds the keys that write a character on the user's keyboard layout.
class Keymap {
public:
    explicit Keymap(const QString &layout = "us", const QString &variant = {}, const QString &options = {});

    bool valid() const { return m_keymap != nullptr; }
    // Key codes to hold in order. Empty if the layout can't write the character.
    QList<int> keysFor(char32_t character) const { return m_characters.value(character); }
    // What each key types alone and with Shift.
    struct Typed { int scanCode; bool shift; QString text; };
    QList<Typed> typed() const;
    // Our name for a key, from its scan code.
    QString scriptNameOf(unsigned scanCode) const;
    // Hyprland's name for a key, from its scan code.
    QString nameOf(unsigned scanCode) const;

private:
    std::shared_ptr<xkb_context> m_context;
    std::shared_ptr<xkb_keymap> m_keymap;
    QHash<char32_t, QList<int>> m_characters;
};

// Steps as text, one per line: key ctrl+c, type Hello, click right, scroll down 3, wait 50, down
// shift, up shift. # starts a comment.
struct Script {
    enum Problem { None, UnknownStep, UnknownKey, UnknownButton, BadNumber, MissingText, CannotType, Empty,
                   MissingName, MissingColor, MissingArea, NothingRecorded, NotShown, DifferentSteps, UnclearText };

    std::vector<Step> steps;
    Problem problem = None;
    int line = 0;
    QString detail;

    static Script parse(const QString &text, const Keymap &keymap);
};
