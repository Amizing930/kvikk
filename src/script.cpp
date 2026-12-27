#include "script.h"

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon.h>

namespace {

// Minimum wait after each step, so a repeating macro doesn't flood the desktop and apps notice
// each press.
constexpr int paceMs = 1;
constexpr int longestWaitMs = 60 * 60 * 1000;

const QHash<QString, int> &namedKeys() {
    static const QHash<QString, int> keys = [] {
        QHash<QString, int> k{
            {"ctrl", KEY_LEFTCTRL}, {"control", KEY_LEFTCTRL}, {"shift", KEY_LEFTSHIFT}, {"alt", KEY_LEFTALT},
            {"altgr", KEY_RIGHTALT}, {"super", KEY_LEFTMETA}, {"win", KEY_LEFTMETA}, {"enter", KEY_ENTER},
            {"return", KEY_ENTER}, {"space", KEY_SPACE}, {"tab", KEY_TAB}, {"escape", KEY_ESC}, {"esc", KEY_ESC},
            {"backspace", KEY_BACKSPACE}, {"delete", KEY_DELETE}, {"insert", KEY_INSERT}, {"home", KEY_HOME},
            {"end", KEY_END}, {"pageup", KEY_PAGEUP}, {"pagedown", KEY_PAGEDOWN}, {"up", KEY_UP},
            {"down", KEY_DOWN}, {"left", KEY_LEFT}, {"right", KEY_RIGHT}, {"print", KEY_SYSRQ},
            {"pause", KEY_PAUSE}, {"menu", KEY_COMPOSE}, {"plus", KEY_KPPLUS}, {"volumeup", KEY_VOLUMEUP},
            {"volumedown", KEY_VOLUMEDOWN}, {"mute", KEY_MUTE}, {"playpause", KEY_PLAYPAUSE},
            {"next", KEY_NEXTSONG}, {"previous", KEY_PREVIOUSSONG}};
        for (int i = 1; i <= 10; ++i)
            k.insert(QString("f%1").arg(i), KEY_F1 + i - 1);
        k.insert("f11", KEY_F11);
        k.insert("f12", KEY_F12);
        for (int i = 13; i <= 24; ++i)
            k.insert(QString("f%1").arg(i), KEY_F13 + i - 13);
        return k;
    }();
    return keys;
}

const QHash<QString, int> &buttons() {
    static const QHash<QString, int> names{
        {"left", BTN_LEFT}, {"right", BTN_RIGHT}, {"middle", BTN_MIDDLE}, {"back", BTN_SIDE}, {"forward", BTN_EXTRA}};
    return names;
}

} // namespace

Keymap::Keymap(const QString &layout, const QString &variant, const QString &options) {
    m_context.reset(xkb_context_new(XKB_CONTEXT_NO_FLAGS), [](xkb_context *c) { if (c) xkb_context_unref(c); });
    if (!m_context)
        return;
    const QByteArray l = layout.toUtf8(), v = variant.toUtf8(), o = options.toUtf8();
    xkb_rule_names names{};
    names.layout = l.constData();
    names.variant = v.constData();
    names.options = o.constData();
    auto *map = xkb_keymap_new_from_names(m_context.get(), &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    // Custom options can be missing here, so try again without them.
    if (!map) {
        names.options = "";
        map = xkb_keymap_new_from_names(m_context.get(), &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    }
    if (!map)
        return;
    m_keymap.reset(map, [](xkb_keymap *k) { xkb_keymap_unref(k); });

    // Find out how to write each character: try every key alone, with Shift, with AltGr and with
    // both. The simplest way wins.
    const QList<QList<int>> holds{{}, {KEY_LEFTSHIFT}, {KEY_RIGHTALT}, {KEY_LEFTSHIFT, KEY_RIGHTALT}};
    for (const QList<int> &hold : holds) {
        xkb_state *state = xkb_state_new(map);
        for (int key : hold)
            xkb_state_update_key(state, key + 8, XKB_KEY_DOWN);
        for (int key = KEY_1; key <= KEY_102ND; ++key) {
            // Skip the number pad, it depends on Num Lock.
            if (key >= KEY_NUMLOCK && key <= KEY_KPDOT)
                continue;
            const char32_t character = xkb_state_key_get_utf32(state, key + 8);
            if (character >= 0x20 && character != 0x7f && !m_characters.contains(character))
                m_characters.insert(character, hold + QList<int>{key});
        }
        xkb_state_unref(state);
    }
}

QString Keymap::nameOf(unsigned scanCode) const {
    if (!m_keymap || scanCode <= 8)
        return {};
    const xkb_keysym_t *symbols = nullptr;
    if (xkb_keymap_key_get_syms_by_level(m_keymap.get(), scanCode, 0, 0, &symbols) != 1)
        return {};
    char name[64];
    return xkb_keysym_get_name(symbols[0], name, sizeof name) > 0 ? QString::fromUtf8(name) : QString();
}

QList<Keymap::Typed> Keymap::typed() const {
    QList<Typed> list;
    for (auto it = m_characters.begin(); it != m_characters.end(); ++it) {
        const char32_t character = it.key();
        if (it->size() == 1 || (it->size() == 2 && it->first() == KEY_LEFTSHIFT))
            list << Typed{it->last() + 8, it->size() == 2, QString::fromUcs4(&character, 1)};
    }
    return list;
}

QString Keymap::scriptNameOf(unsigned scanCode) const {
    if (scanCode <= 8)
        return {};
    const int code = int(scanCode) - 8;
    // Keys can have two names, so always use the first alphabetically.
    QStringList names = namedKeys().keys(code);
    names.sort();
    if (!names.isEmpty())
        return names.first();
    const QList<char32_t> characters = m_characters.keys(QList<int>{code});
    return characters.isEmpty() ? QString() : QString::fromUcs4(&characters.first(), 1);
}

Script Script::parse(const QString &text, const Keymap &keymap) {
    Script script;
    const QStringList lines = text.split('\n');
    auto fail = [&](Problem problem, int line, const QString &detail = {}) {
        script.steps.clear();
        script.problem = problem;
        script.line = line;
        script.detail = detail;
        return script;
    };
    auto change = [&](unsigned short type, int code, int value) {
        Step step;
        step.type = type;
        step.code = static_cast<unsigned short>(code);
        step.value = value;
        step.waitMs = paceMs;
        script.steps.push_back(step);
    };
    auto press = [&](const QList<int> &keys) {
        for (int key : keys)
            change(EV_KEY, key, 1);
        for (auto key = keys.crbegin(); key != keys.crend(); ++key)
            change(EV_KEY, *key, 0);
    };

    for (int i = 0; i < lines.size(); ++i) {
        const int line = i + 1;
        const QString trimmed = lines[i].trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith('#'))
            continue;
        const qsizetype space = trimmed.indexOf(' ');
        const QString verb = trimmed.left(space).toLower();
        const QString rest = space < 0 ? QString() : trimmed.mid(space + 1).trimmed();
        const QString lower = rest.toLower();

        if (verb == "type") {
            // Keep spaces at the start and end of the text.
            QString raw = lines[i];
            while (!raw.isEmpty() && raw.front().isSpace())
                raw.remove(0, 1);
            raw = raw.mid(5);
            if (raw.isEmpty())
                return fail(MissingText, line);
            for (char32_t character : raw.toStdU32String()) {
                const QList<int> keys = keymap.keysFor(character);
                if (keys.isEmpty())
                    return fail(CannotType, line, QString::fromUcs4(&character, 1));
                press(keys);
            }
        } else if (verb == "key" || verb == "down" || verb == "up") {
            QList<int> keys;
            for (const QString &part : lower.split('+')) {
                const QString name = part.trimmed();
                int code = namedKeys().value(name, 0);
                if (!code && name.size() == 1) {
                    const QList<int> found = keymap.keysFor(name.front().unicode());
                    if (found.size() == 1)
                        code = found.first();
                }
                if (!code && verb != "key")
                    code = buttons().value(QString(name).remove("mouse"), 0);
                if (!code)
                    return fail(UnknownKey, line, name);
                keys << code;
            }
            if (verb == "key") {
                press(keys);
            } else {
                for (int key : keys)
                    change(EV_KEY, key, verb == "down");
            }
        } else if (verb == "click") {
            const int button = buttons().value(lower.isEmpty() ? "left" : lower, 0);
            if (!button)
                return fail(UnknownButton, line, rest);
            press({button});
        } else if (verb == "scroll") {
            const QStringList parts = lower.split(' ', Qt::SkipEmptyParts);
            if (parts.isEmpty() || parts.size() > 2 || (parts[0] != "up" && parts[0] != "down"))
                return fail(UnknownStep, line, trimmed);
            bool ok = true;
            const int notches = parts.size() == 2 ? parts[1].toInt(&ok) : 1;
            if (!ok || notches < 1 || notches > 1000)
                return fail(BadNumber, line, parts.value(1));
            for (int n = 0; n < notches; ++n)
                change(EV_REL, REL_WHEEL, parts[0] == "up" ? 1 : -1);
        } else if (verb == "wait") {
            bool ok = false;
            const int ms = lower.toInt(&ok);
            if (!ok || ms < 1 || ms > longestWaitMs)
                return fail(BadNumber, line, rest);
            Step step;
            step.waitMs = ms;
            script.steps.push_back(step);
        } else {
            return fail(UnknownStep, line, verb);
        }
    }
    if (script.steps.empty())
        return fail(Empty, 0);
    return script;
}
