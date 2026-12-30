#include "apps.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardPaths>

#include <xkbcommon/xkbcommon.h>

#include <chrono>

namespace {

constexpr const char *service = "com.aava9.Kvikk", *path = "/Apps", *extension = "kvikk@aava9.com";

// What each script does. SEND calls one of our slots.
const QHash<QString, QByteArray> scripts{
    {"front", "function front(window) { SEND(\"Front\", window ? String(window.resourceClass) : \"\") }\n"
              "workspace.windowActivated.connect(front)\n"
              // Some apps set their class after the window opens.
              "function watch(window) { window.windowClassChanged.connect(function () { if (window.active) front(window) }) }\n"
              "workspace.windowAdded.connect(watch)\n"
              "workspace.windowList().forEach(watch)\n"
              "front(workspace.activeWindow)\n"},
    // Titles are only needed for Steam games, which have a number as their name.
    {"windows", "SEND(\"Windows\", JSON.stringify(workspace.windowList().filter(function (w) { return w.normalWindow && !w.skipTaskbar }).map(function (w) {\n"
                "    const app = String(w.resourceClass)\n"
                "    return { class: app, title: app.startsWith(\"steam_app_\") ? w.caption : \"\" }\n})))\n"},
    {"pointer", "SEND(\"Pointer\", workspace.cursorPos.x, workspace.cursorPos.y, workspace.virtualScreenSize.width, workspace.virtualScreenSize.height)\n"},
    {"focus", "workspace.windowList().filter(function (w) { return String(w.resourceClass) === \"kvikk\" && w.normalWindow }).forEach(function (w) { workspace.activeWindow = w })\n"},
};

// As in KGlobalShortcutInfo: action, its name, component, its name, context, its name, keys, default
// keys.
struct Shortcut {
    QString names[6];
    QList<int> keys, defaults;
};

QDBusArgument &operator<<(QDBusArgument &argument, const Shortcut &shortcut) {
    argument.beginStructure();
    for (const QString &name : shortcut.names)
        argument << name;
    argument << shortcut.keys << shortcut.defaults;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, Shortcut &shortcut) {
    argument.beginStructure();
    for (QString &name : shortcut.names)
        argument >> name;
    argument >> shortcut.keys >> shortcut.defaults;
    argument.endStructure();
    return argument;
}

QString gsettings(const QStringList &arguments) {
    QProcess process;
    process.start("gsettings", arguments);
    return process.waitForFinished(2000) ? QString::fromUtf8(process.readAllStandardOutput()) : QString();
}

QJsonArray kdeBinds() {
    qDBusRegisterMetaType<Shortcut>();
    qDBusRegisterMetaType<QList<Shortcut>>();
    auto bus = QDBusConnection::sessionBus();
    const auto ask = [&bus](const QString &object, const QString &interface, const QString &method) {
        return bus.call(QDBusMessage::createMethodCall("org.kde.kglobalaccel", object, interface, method), QDBus::Block, 1000);
    };
    QJsonArray binds;
    const QDBusReply<QList<QDBusObjectPath>> components = ask("/kglobalaccel", "org.kde.KGlobalAccel", "allComponents");
    for (const QDBusObjectPath &component : components.value()) {
        const QDBusReply<QList<Shortcut>> shortcuts = ask(component.path(), "org.kde.kglobalaccel.Component", "allShortcutInfos");
        for (const Shortcut &shortcut : shortcuts.value())
            for (int keys : shortcut.keys)
                if (keys)
                    binds << Apps::bindFromQt(keys, shortcut.names[0] == "_launch" ? shortcut.names[3] : shortcut.names[1]);
    }
    return binds;
}

QJsonArray gnomeBinds() {
    QString all;
    for (const char *schema : {"org.gnome.desktop.wm.keybindings", "org.gnome.shell.keybindings", "org.gnome.mutter.keybindings",
                               "org.gnome.mutter.wayland.keybindings", "org.gnome.settings-daemon.plugins.media-keys"})
        all += gsettings({"list-recursively", schema});
    // The user's own ones each have a path.
    static const QRegularExpression own("'(/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/[^']+/)'");
    const QString keys = "org.gnome.settings-daemon.plugins.media-keys";
    for (auto it = own.globalMatch(gsettings({"get", keys, "custom-keybindings"})); it.hasNext();) {
        const QString place = keys + ".custom-keybinding:" + it.next().captured(1);
        all += "custom " + gsettings({"get", place, "name"}).trimmed().remove('\'').replace(' ', '-') + " "
               + gsettings({"get", place, "binding"}).trimmed() + "\n";
    }
    return Apps::bindsFromGsettings(all);
}

} // namespace

bool Apps::onKde() { return qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper().contains("KDE"); }

bool Apps::onGnome() { return qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper().contains("GNOME"); }

Apps::Apps(InFront inFront, Found found)
    : m_inFront(std::move(inFront)), m_found(std::move(found)),
      m_bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, "kvikk-apps")) {
    m_bus.registerObject(path, this, QDBusConnection::ExportScriptableSlots);
    moveToThread(&m_thread);
    connect(&m_thread, &QThread::started, this, &Apps::start);
    m_thread.start();
}

Apps::~Apps() {
    m_thread.quit();
    m_thread.wait();
    if (!m_scripts.isEmpty())
        for (auto it = scripts.cbegin(); it != scripts.cend(); ++it) {
            auto call = QDBusMessage::createMethodCall("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "unloadScript");
            m_bus.call(call << "kvikk-" + it.key(), QDBus::Block, 500);
            QFile::remove(m_scripts + it.key() + ".js");
        }
    m_bus.unregisterService(service);
    m_bus.unregisterObject(path);
}

void Apps::start() {
    if (onKde()) {
        m_scripts = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/kvikk-";
        for (auto it = scripts.cbegin(); it != scripts.cend(); ++it) {
            const QByteArray send = "function SEND() { callDBus.apply(null, [\"" + m_bus.baseService().toLatin1() + "\", \"" + path + "\", \""
                                    + service + "\"].concat(Array.prototype.slice.call(arguments))) }\n";
            QFile file(m_scripts + it.key() + ".js");
            if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
                file.write(send + it.value());
        }
        // KWin forgets the script when it restarts.
        auto *watcher = new QDBusServiceWatcher("org.kde.KWin", m_bus, QDBusServiceWatcher::WatchForRegistration, this);
        connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, [this] { runInKWin("front"); });
        runInKWin("front");
    } else if (onGnome()) {
        // The extension looks for this name.
        m_bus.registerService(service);
    }
}

void Apps::runInKWin(const QString &what) {
    auto scripting = [this](const char *method, const QVariantList &arguments) {
        auto call = QDBusMessage::createMethodCall("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", method);
        call.setArguments(arguments);
        return m_bus.call(call, QDBus::Block, 1000);
    };
    scripting("unloadScript", {"kvikk-" + what});
    const QDBusReply<int> id = scripting("loadScript", {m_scripts + what + ".js", "kvikk-" + what});
    // Starts every script that isn't running yet. Starting it by its number can hit another one,
    // because KWin gives the same number twice after a script is removed.
    if (id.isValid() && id.value() >= 0)
        m_bus.send(QDBusMessage::createMethodCall("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "start"));
}

void Apps::send(const QString &what) {
    if (onKde())
        runInKWin(what);
    else
        // By hand, because Qt crashes on closing when it exports our signals.
        m_bus.send(QDBusMessage::createSignal(path, service, "Asked") << what);
}

void Apps::focus() {
    if (m_known)
        send("focus");
}

bool Apps::ask(const QString &what) {
    if (!m_known)
        return false;
    {
        std::lock_guard lock(m_mutex);
        m_answered.clear();
    }
    send(what);
    std::unique_lock lock(m_mutex);
    return m_arrived.wait_for(lock, std::chrono::milliseconds(500), [&] { return m_answered == what; });
}

QJsonArray Apps::windows() {
    std::lock_guard asking(m_asking);
    if (!ask("windows"))
        return {};
    std::lock_guard lock(m_mutex);
    return m_windows;
}

std::optional<QPoint> Apps::pointer() {
    std::lock_guard asking(m_asking);
    if (!ask("pointer"))
        return {};
    std::lock_guard lock(m_mutex);
    return m_pointer;
}

void Apps::Front(const QString &app) {
    const bool first = !m_known.exchange(true);
    m_inFront(app);
    if (first)
        m_found();
}

void Apps::Windows(const QString &json) {
    {
        std::lock_guard lock(m_mutex);
        m_windows = QJsonDocument::fromJson(json.toUtf8()).array();
        m_answered = "windows";
    }
    m_arrived.notify_all();
}

void Apps::Pointer(int x, int y, int width, int height) {
    // GNOME can count in other pixels than Qt when the screen is scaled.
    const QScreen *screen = QGuiApplication::primaryScreen();
    const QRect all = screen ? screen->virtualGeometry() : QRect(0, 0, width, height);
    {
        std::lock_guard lock(m_mutex);
        m_pointer = width > 0 && height > 0
            ? std::optional(QPoint(all.x() + x * all.width() / width, all.y() + y * all.height() / height)) : std::nullopt;
        m_answered = "pointer";
    }
    m_arrived.notify_all();
}

QJsonArray Apps::binds() { return onKde() ? kdeBinds() : onGnome() ? gnomeBinds() : QJsonArray(); }

QJsonObject Apps::bindFromQt(int keys, const QString &description) {
    // The ones that Qt and the keyboard layout call something else.
    static const QHash<int, QString> names{
        {Qt::Key_Escape, "Escape"}, {Qt::Key_Enter, "KP_Enter"}, {Qt::Key_PageUp, "Prior"}, {Qt::Key_PageDown, "Next"},
        {Qt::Key_Delete, "Delete"}, {Qt::Key_Insert, "Insert"}, {Qt::Key_Backspace, "BackSpace"}, {Qt::Key_Backtab, "Tab"},
        {Qt::Key_VolumeUp, "XF86AudioRaiseVolume"}, {Qt::Key_VolumeDown, "XF86AudioLowerVolume"},
        {Qt::Key_VolumeMute, "XF86AudioMute"}, {Qt::Key_MediaPlay, "XF86AudioPlay"}, {Qt::Key_MediaNext, "XF86AudioNext"},
        {Qt::Key_MediaPrevious, "XF86AudioPrev"}, {Qt::Key_MediaStop, "XF86AudioStop"},
    };
    const int key = keys & ~Qt::KeyboardModifierMask;
    const int modifiers = (keys & Qt::ShiftModifier ? 1 : 0) | (keys & Qt::ControlModifier ? 4 : 0) | (keys & Qt::AltModifier ? 8 : 0)
                          | (keys & Qt::MetaModifier ? 64 : 0);
    QString name = names.value(key, QKeySequence(key).toString(QKeySequence::PortableText));
    // "=" is called equal.
    char sign[64];
    if (name.size() == 1 && xkb_keysym_get_name(xkb_utf32_to_keysym(name.at(0).unicode()), sign, sizeof sign) > 0)
        name = QString::fromLatin1(sign);
    return {{"modmask", modifiers}, {"key", name}, {"description", description}};
}

// Each line has a schema, a name and a value, like "org.gnome.shell.keybindings toggle-overview
// ['<Super>s']".
QJsonArray Apps::bindsFromGsettings(const QString &list) {
    static const QRegularExpression row("^\\S+ (\\S+) (.+)$", QRegularExpression::MultilineOption);
    static const QRegularExpression quoted("'((?:<\\w+>)+)?(\\w+)'");
    QJsonArray binds;
    for (auto rows = row.globalMatch(list); rows.hasNext();) {
        const auto line = rows.next();
        for (auto all = quoted.globalMatch(line.captured(2)); all.hasNext();) {
            const auto bind = all.next();
            const QString held = bind.captured(1).toLower();
            // Without a modifier it can also be a normal setting. Only keys like F11 and Print count.
            static const QRegularExpression alone("^(F\\d+|Print|XF86\\w+)$");
            if (held.isEmpty() && !alone.match(bind.captured(2)).hasMatch())
                continue;
            const int modifiers = (held.contains("<shift>") ? 1 : 0) | (held.contains("<control>") || held.contains("<primary>") || held.contains("<ctrl>") ? 4 : 0)
                                  | (held.contains("<alt>") || held.contains("<mod1>") ? 8 : 0) | (held.contains("<super>") || held.contains("<mod4>") ? 64 : 0);
            binds << QJsonObject{{"modmask", modifiers}, {"key", bind.captured(2)}, {"description", line.captured(1).replace('-', ' ')}};
        }
    }
    return binds;
}

void Apps::turnOnExtension() {
    auto call = QDBusMessage::createMethodCall("org.gnome.Shell", "/org/gnome/Shell", "org.gnome.Shell.Extensions", "EnableExtension");
    const QDBusReply<bool> on = QDBusConnection::sessionBus().call(call << QString(extension), QDBus::Block, 3000);
    if (on.isValid() && on.value())
        return;
    // GNOME hasn't seen it yet, so ask for it at the next login.
    QString list = gsettings({"get", "org.gnome.shell", "enabled-extensions"}).trimmed();
    if (list.contains(extension))
        return;
    list = list.endsWith("[]") ? QString("['%1']").arg(extension) : list.chopped(1) + QString(", '%1']").arg(extension);
    gsettings({"set", "org.gnome.shell", "enabled-extensions", list});
}
