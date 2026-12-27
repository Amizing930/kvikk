#include "hotkeys.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "player.h"

namespace {

int connectTo(const QString &path) {
    const QByteArray bytes = path.toLocal8Bit();
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (bytes.isEmpty() || bytes.size() >= static_cast<qsizetype>(sizeof address.sun_path))
        return -1;
    std::memcpy(address.sun_path, bytes.constData(), bytes.size());
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd >= 0 && connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof address) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

// Excludes our own virtual keyboard, so a macro can't start a macro.
QByteArray notOurs() {
    const QByteArray device = QByteArray(InputDevice::name).toLower().replace(' ', '-');
    // Hyprland adds a number to devices with the same name. A missing one would have its letters
    // swallowed while a hotkey is held.
    QByteArray list = "\"" + device + "\"";
    for (int i = 1; i <= 5; ++i)
        list += ", \"" + device + "-" + QByteArray::number(i) + "\"";
    return "device = { inclusive = false, list = { " + list + " } }";
}

// Escapes every byte, so user text can't break out of the Lua string.
QByteArray quoted(const QString &text) {
    QByteArray lua = "\"";
    for (const char byte : text.toUtf8())
        lua += "\\" + QByteArray::number(static_cast<unsigned char>(byte)).rightJustified(3, '0');
    return lua + "\"";
}

} // namespace

QString Hotkeys::socketDirectory() {
    const QString instance = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    return instance.isEmpty() ? QString() : qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" + instance;
}

Hotkeys::Hotkeys(const QString &directory, Pressed pressed, Reloaded reloaded, Recorded recorded, LetGo letGo, Left left)
    : m_directory(directory), m_pressed(std::move(pressed)), m_reloaded(std::move(reloaded)),
      m_recorded(std::move(recorded)), m_letGo(std::move(letGo)), m_left(std::move(left)) {
    m_quit = eventfd(0, EFD_CLOEXEC);
    m_thread = std::thread([this] { listen(); });
}

Hotkeys::~Hotkeys() {
    const uint64_t one = 1;
    (void)!write(m_quit, &one, sizeof one);
    m_thread.join();
    close(m_quit);
}

bool Hotkeys::validKeys(const QString &keys) {
    // This ends up in Lua code, so only allow key names and plus signs.
    static const QRegularExpression allowed("\\A(?:(?:CTRL|ALT|SHIFT|SUPER) \\+ )*[A-Za-z0-9_]+\\z");
    return allowed.match(keys).hasMatch();
}

QByteArray Hotkeys::script(const QList<Hotkey> &hotkeys) {
    // Keep our binds in a Lua global so we can remove exactly those. Unbinding by key would also
    // remove the user's own binds.
    QByteArray lua = "for _, b in ipairs(kvikk_binds or {}) do pcall(function() b:remove() end) end kvikk_binds = {} "
                     "for _, w in ipairs(kvikk_watch or {}) do pcall(function() w:remove() end) end kvikk_watch = {} kvikk_apps = {} ";
    for (const Hotkey &hotkey : hotkeys) {
        if (!validKeys(hotkey.keys))
            continue;
        // transparent: otherwise Hyprland forgets the release when another key changes, and macros
        // press many keys. The release bind is also non_consuming, or it would swallow what the
        // macro types while the hotkey is held.
        for (const bool down : {true, false})
            lua += "kvikk_binds[#kvikk_binds + 1] = hl.bind(\"" + hotkey.keys.toLatin1() + "\", hl.dsp.event(\"kvikk:"
                   + (down ? "down:" : "up:") + hotkey.id.toLatin1() + "\"), { description = \"Kvikk macro\", "
                   + (down ? "transparent = true, " : "release = true, ignore_mods = true, transparent = true, non_consuming = true, ")
                   + notOurs() + " }) ";
        // Skip apps that have their own macro for this key.
        QByteArray except;
        for (const Hotkey &other : hotkeys)
            if (hotkey.app.isEmpty() && !other.app.isEmpty() && other.keys == hotkey.keys)
                except += quoted(other.app) + ", ";
        if (!hotkey.app.isEmpty() || !except.isEmpty())
            lua += "kvikk_apps[#kvikk_apps + 1] = { down = kvikk_binds[#kvikk_binds - 1], up = kvikk_binds[#kvikk_binds], app = "
                   + quoted(hotkey.app) + ", except = { " + except + "}, left = \"kvikk:left:" + hotkey.id.toLatin1() + "\" } ";
    }
    return lua;
}

QByteArray Hotkeys::request(const QByteArray &command) const {
    const int fd = connectTo(m_directory + "/.socket.sock");
    if (fd < 0)
        return {};
    // Don't freeze the window if Hyprland hangs.
    const timeval limit{1, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit);
    QByteArray answer;
    if (send(fd, command.constData(), command.size(), MSG_NOSIGNAL) == command.size()) {
        char buffer[8192];
        for (ssize_t n; (n = read(fd, buffer, sizeof buffer)) > 0;)
            answer.append(buffer, n);
    }
    close(fd);
    return answer;
}

QByteArray Hotkeys::triggerScript(const QList<Trigger> &triggers, const Keymap &keymap) {
    if (triggers.isEmpty())
        return {};
    QByteArray lua = "kvikk_last = \"\" kvikk_words = {} ";
    // App-specific words first, so they win.
    for (const bool everywhere : {false, true})
        for (const Trigger &trigger : triggers)
            if (trigger.app.isEmpty() == everywhere)
                lua += "kvikk_words[#kvikk_words + 1] = { " + quoted(trigger.text) + ", " + quoted("kvikk:down:" + trigger.id) + ", "
                       + quoted(trigger.app) + " } ";
    lua += "local function typed(letter) kvikk_last = (kvikk_last .. letter):sub(-200) "
           "for _, w in ipairs(kvikk_words) do if kvikk_last:sub(-#w[1]) == w[1] and (w[3] == \"\" or w[3] == kvikk_app) then "
           "kvikk_last = \"\" hl.dispatch(hl.dsp.event(w[2])) return end end end "
           "local function on(keys, what) kvikk_binds[#kvikk_binds + 1] = hl.bind(keys, what, "
           "{ description = \"Kvikk text trigger\", non_consuming = true, transparent = true, " + notOurs() + " }) end ";
    for (const Keymap::Typed &key : keymap.typed())
        lua += "on(\"" + QByteArray(key.shift ? "SHIFT + " : "") + "code:" + QByteArray::number(key.scanCode)
               + "\", function() typed(" + quoted(key.text) + ") end) ";
    lua += "on(\"BackSpace\", function() kvikk_last = kvikk_last:gsub(utf8.charpattern .. \"$\", \"\") end) ";
    // The cursor moved, so start over.
    for (const char *key : {"Return", "Tab", "Escape", "Left", "Right", "Up", "Down", "Home", "End", "mouse:272"})
        lua += "on(\"" + QByteArray(key) + "\", function() kvikk_last = \"\" end) ";
    return lua;
}

QByteArray Hotkeys::watchScript() {
    return "local function active(window) kvikk_app = window and window.class or \"\" "
           "for _, a in ipairs(kvikk_apps) do local on = a.app == \"\" or a.app == kvikk_app "
           "for _, app in ipairs(a.except) do if app == kvikk_app then on = false end end "
           "if a.down:is_enabled() ~= on then a.down:set_enabled(on) a.up:set_enabled(on) "
           "if not on then hl.dispatch(hl.dsp.event(a.left)) end end end end "
           "kvikk_watch[1] = hl.on(\"window.active\", active) "
           // Some apps set their class after the window opens.
           "kvikk_watch[2] = hl.on(\"window.class\", function() active(hl.get_active_window()) end) "
           "active(hl.get_active_window()) ";
}

QByteArray Hotkeys::recordScript(bool on) {
    QByteArray lua = "for _, b in ipairs(kvikk_record or {}) do pcall(function() b:remove() end) end kvikk_record = {} ";
    if (!on)
        return lua;
    return lua + "local function on(keys, event, up) kvikk_record[#kvikk_record + 1] = hl.bind(keys, "
           "hl.dsp.event(\"kvikk:rec:\" .. event), { description = \"Kvikk recorder\", non_consuming = true, "
           "transparent = true, ignore_mods = true, release = up, " + notOurs() + " }) end "
           "for code = 1, 194 do if code < 128 or code > 182 then on(\"code:\" .. (code + 8), \"d \" .. code, false) "
           "on(\"code:\" .. (code + 8), \"u \" .. code, true) end end "
           "for button = 272, 276 do on(\"mouse:\" .. button, \"d \" .. button, false) "
           "on(\"mouse:\" .. button, \"u \" .. button, true) end "
           "on(\"mouse_down\", \"w WHEELDOWN\", false) on(\"mouse_up\", \"w WHEELUP\", false) ";
}

int Hotkeys::modifiersIn(const QString &keys) {
    return (keys.contains("CTRL + ") ? Macro::Ctrl : 0) | (keys.contains("ALT + ") ? Macro::Alt : 0)
           | (keys.contains("SHIFT + ") ? Macro::Shift : 0) | (keys.contains("SUPER + ") ? Macro::Super : 0);
}

QSet<int> Hotkeys::lastLetters(const QList<Trigger> &triggers, const Keymap &keymap) {
    QSet<int> codes;
    for (const Keymap::Typed &key : keymap.typed())
        for (const Trigger &trigger : triggers)
            if (!key.text.isEmpty() && trigger.text.endsWith(key.text))
                codes.insert(key.scanCode);
    return codes;
}

QByteArray Hotkeys::letGoScript(const QList<Trigger> &triggers, const Keymap &keymap) {
    // By key code, because Alt has another name while Shift is down. 66 is Caps Lock, which some
    // use as Ctrl.
    QList<QPair<int, int>> keys{{37, Macro::Ctrl}, {105, Macro::Ctrl}, {66, Macro::Ctrl},
                                             {64, Macro::Alt}, {108, Macro::Alt}, {50, Macro::Shift},
                                             {62, Macro::Shift}, {133, Macro::Super}, {134, Macro::Super}};
    for (int code : lastLetters(triggers, keymap))
        keys << qMakePair(code, int(Macro::Letter));
    QByteArray lua;
    for (const auto &[code, modifier] : std::as_const(keys))
        lua += "kvikk_binds[#kvikk_binds + 1] = hl.bind(\"code:" + QByteArray::number(code) + "\", hl.dsp.event(\"kvikk:free:"
               + QByteArray::number(modifier) + "\"), { description = \"Kvikk macro\", release = true, non_consuming = true, "
                 "transparent = true, ignore_mods = true, " + notOurs() + " }) ";
    return lua;
}

QString Hotkeys::evaluate(const QByteArray &lua) const {
    const QByteArray answer = request("eval " + lua).trimmed();
    if (answer == "ok")
        return {};
    return answer.isEmpty() ? QString("Hyprland did not answer") : QString::fromUtf8(answer);
}

QString Hotkeys::bind(const QList<Hotkey> &hotkeys, const QList<Trigger> &triggers, const Keymap &keymap, bool letGo) {
    const bool watch = std::any_of(hotkeys.begin(), hotkeys.end(), [](const Hotkey &hotkey) { return !hotkey.app.isEmpty(); })
                       || std::any_of(triggers.begin(), triggers.end(), [](const Trigger &trigger) { return !trigger.app.isEmpty(); });
    return evaluate(script(hotkeys) + triggerScript(triggers, keymap) + (watch ? watchScript() : QByteArray()) + (letGo ? letGoScript(triggers, keymap) : QByteArray()));
}

QString Hotkeys::optionIn(const QByteArray &answer) {
    const QString value = QJsonDocument::fromJson(answer).object().value("str").toString();
    // Hyprland's way of saying it isn't set.
    return value == "[[EMPTY]]" ? QString() : value;
}

Keymap Hotkeys::keymap() const {
    // With several layouts, keys land on the first one.
    auto option = [this](const char *name) {
        return optionIn(request(QByteArray("j/getoption input:") + name));
    };
    return Keymap(option("kb_layout").section(',', 0, 0), option("kb_variant").section(',', 0, 0), option("kb_options"));
}

void Hotkeys::movePointer(QPoint to) {
    request("dispatch hl.dsp.cursor.move({ x = " + QByteArray::number(to.x()) + ", y = " + QByteArray::number(to.y()) + " })");
}

std::optional<QPoint> Hotkeys::pointer() const {
    const QJsonObject at = QJsonDocument::fromJson(request("j/cursorpos")).object();
    return at.contains("x") ? std::optional(QPoint(at.value("x").toInt(), at.value("y").toInt())) : std::nullopt;
}

QJsonArray Hotkeys::binds() const { return QJsonDocument::fromJson(request("j/binds")).array(); }

QJsonArray Hotkeys::windows() const { return QJsonDocument::fromJson(request("j/clients")).array(); }

void Hotkeys::focusWindow() { request("dispatch hl.dsp.focus({ window = \"class:^kvikk$\" })"); }

QString Hotkeys::record(bool on) { return evaluate(recordScript(on)); }

void Hotkeys::listen() {
    bool first = true;
    while (true) {
        const int fd = connectTo(m_directory + "/.socket2.sock");
        if (fd >= 0) {
            // Binds made while disconnected may be lost.
            if (!first)
                m_reloaded();
            first = false;
            std::string pending;
            while (true) {
                pollfd waits[2]{{fd, POLLIN, 0}, {m_quit, POLLIN, 0}};
                if (poll(waits, 2, -1) < 0)
                    continue;
                if (waits[1].revents) {
                    close(fd);
                    return;
                }
                char buffer[4096];
                const ssize_t n = read(fd, buffer, sizeof buffer);
                if (n <= 0)
                    break;
                pending.append(buffer, n);
                for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1)) {
                    const std::string line = pending.substr(0, end);
                    if (line.rfind("custom>>kvikk:down:", 0) == 0)
                        m_pressed(line.substr(19), true);
                    else if (line.rfind("custom>>kvikk:up:", 0) == 0)
                        m_pressed(line.substr(17), false);
                    else if (line.rfind("custom>>kvikk:free:", 0) == 0 && m_letGo)
                        m_letGo(std::atoi(line.c_str() + 19));
                    else if (line.rfind("custom>>kvikk:left:", 0) == 0 && m_left)
                        m_left(line.substr(19));
                    else if (line.rfind("custom>>kvikk:rec:", 0) == 0 && m_recorded)
                        m_recorded(line.substr(18));
                    else if (line.rfind("configreloaded>>", 0) == 0)
                        m_reloaded();
                }
            }
            close(fd);
        }
        // Hyprland isn't running. Try again in 2 seconds.
        pollfd quit{m_quit, POLLIN, 0};
        if (poll(&quit, 1, 2000) > 0)
            return;
    }
}
