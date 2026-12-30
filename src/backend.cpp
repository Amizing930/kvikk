#include "backend.h"

#include "apps.h"
#include "hotkeys.h"
#include "keyboards.h"
#include "picker.h"
#include "screen.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScreen>
#include <QStandardPaths>
#include <QUuid>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <utility>

#include <linux/input.h>

namespace {

constexpr double column = 280;

bool loneModifier(int key) {
    return key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta
           || key == Qt::Key_AltGr || key == Qt::Key_Super_L || key == Qt::Key_Super_R || key == Qt::Key_CapsLock
           || key == 0 || key == Qt::Key_unknown;
}

} // namespace

Backend::Backend(const QString &file, bool live, QObject *parent) : QObject(parent), m_file(file), m_live(live) {
    // Save shortly after the last change, not on every keystroke.
    m_pending.setSingleShot(true);
    m_pending.setInterval(400);
    connect(&m_pending, &QTimer::timeout, this, &Backend::flush);
    m_tryTimer.setInterval(m_live ? 1000 : 10);
    connect(&m_tryTimer, &QTimer::timeout, this, [this] {
        if (--m_tryLeft > 0)
            return;
        m_tryTimer.stop();
        m_player->pressed("trial" + m_trying.toStdString());
    });
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow *window) { windowInFront(window); });
    m_second.setInterval(1000);
    connect(&m_second, &QTimer::timeout, this, [this] {
        if (--m_countdown == 0) {
            m_second.stop();
            if (!m_desktop) {
                // Only in tests.
            } else if (Hotkeys::socketDirectory().isEmpty()) {
                const bool drag = m_pickWhat == "area";
                Picker::open(Screen::everything(), Screen::desktop(), drag,
                             [this](const QRect &area, const QColor &color) { picked(area, color); });
            } else if (m_pickWhat == "pointer") {
                if (const auto at = m_desktop->pointer())
                    picked(QRect(*at, QSize(1, 1)));
            } else {
                auto *slurp = new QProcess(this);
                connect(slurp, &QProcess::finished, this, [this, slurp] {
                    // slurp prints "x,y wxh", or nothing when cancelled.
                    static const QRegularExpression place("^(-?\\d+),(-?\\d+) (\\d+)x(\\d+)$");
                    const auto match = place.match(QString::fromUtf8(slurp->readAllStandardOutput()).trimmed());
                    if (match.hasMatch())
                        picked(QRect(match.captured(1).toInt(), match.captured(2).toInt(), match.captured(3).toInt(), match.captured(4).toInt()));
                    slurp->deleteLater();
                });
                connect(slurp, &QProcess::errorOccurred, slurp, &QObject::deleteLater);
                // slurp reads from stdin first, and would wait forever for an open pipe.
                slurp->setStandardInputFile(QProcess::nullDevice());
                slurp->start("slurp", m_pickWhat == "color" ? QStringList{"-p"} : QStringList());
            }
        }
        emit pickingChanged();
    });

    if (m_live)
        m_device = std::make_unique<InputDevice>();
    Host host;
    host.send = [this](const Step &step) {
        if (step.type == Step::MoveTo) {
            if (m_desktop)
                m_desktop->movePointer({step.x, step.y});
        } else if (m_device) {
            m_device->send(step.type, step.code, step.value);
        }
    };
    host.changed = [this] { QMetaObject::invokeMethod(this, &Backend::refresh, Qt::QueuedConnection); };
    // m_keymap only changes while nothing plays.
    host.type = [this](const QString &text) { return Graph::typing(text, m_keymap).steps; };
    host.modifierDown = [this] { return m_desktop && m_desktop->modifierDown(); };
    host.look = [this](const QVariantMap &values) {
        const QRect area(values.value("x").toInt(), values.value("y").toInt(), values.value("w").toInt(), values.value("h").toInt());
        const bool refused = Screen::refused();
        const auto found = values.contains("color")
            ? Screen::findColor(area, QColor(values.value("color").toString()), values.value("tolerance").toInt())
            : Screen::findText(area, values.value("text").toString());
        if (Screen::refused() != refused)
            QMetaObject::invokeMethod(this, [this] {
                emit changed();
                if (Screen::refused())
                    tell(tr("Kvikk isn't allowed to look at the screen"), tr("Open Kvikk and click Allow."));
            }, Qt::QueuedConnection);
        return found;
    };
    host.notify = [this](const QString &title, const QString &body) {
        if (m_live)
            QProcess::startDetached("notify-send", {"-a", "Kvikk", "--", title, body});
    };
    host.carryOn = [this](const QVariantMap &values, int count) {
        const auto next = Pattern::at(values.value("first").toString(), values.value("second").toString(), count, m_keymap);
        const auto steps = Pattern::play(next.actions, values.value("speed").toInt(), m_screen, m_keymap);
        if (steps.empty())
            QMetaObject::invokeMethod(this, [this] {
                tell(tr("Kvikk stopped at the edge of the screen"), tr("The next click would be outside of it."));
            }, Qt::QueuedConnection);
        return steps;
    };
    m_player = std::make_unique<Player>(std::move(host));
    if (m_live) {
        auto pressed = [this](const std::string &id, bool down) {
            if (id == "stop") {
                if (!down)
                    return;
                m_player->stopAll();
                QMetaObject::invokeMethod(this, [this] {
                    stopTrying();
                    stopRecording(true);
                }, Qt::QueuedConnection);
            } else if (id == "show") {
                if (down)
                    QMetaObject::invokeMethod(this, &Backend::showNext, Qt::QueuedConnection);
            } else if (id.rfind("try-", 0) == 0) {
                if (down)
                    QMetaObject::invokeMethod(this, [this, hotkey = std::atoi(id.c_str() + 4)] { tryShown(hotkey); }, Qt::QueuedConnection);
            } else if (down) {
                m_player->pressed(id);
            } else {
                m_player->released(id);
            }
        };
        auto recorder = [this](const std::string &event) { recorded(event); };
        auto letGo = [this](int modifier) { m_player->letGo(modifier); };
        auto reloaded = [this] {
            QMetaObject::invokeMethod(this, [this] {
                // Typing reads the keymap, so stop everything before replacing it.
                m_player->setMacros({});
                m_keymap = m_desktop->keymap();
                apply();
            }, Qt::QueuedConnection);
        };
        if (Hotkeys::socketDirectory().isEmpty()) {
            m_desktop = std::make_unique<Keyboards>(pressed, reloaded, recorder, letGo, [this](const std::string &id) { m_player->left(id); },
                                                    [this] { QMetaObject::invokeMethod(this, &Backend::apply, Qt::QueuedConnection); });
        } else {
            m_desktop = std::make_unique<Hotkeys>(Hotkeys::socketDirectory(), pressed, reloaded, recorder, letGo,
                                                  [this](const std::string &id) { m_player->left(id); });
        }
        m_keymap = m_desktop->keymap();
    }
    load();
    apply();
}

Backend::~Backend() {
    if (m_pending.isActive())
        flush();
    // The player and the hotkeys call each other. Without macros the player starts nothing new, so
    // the hotkeys can go first.
    m_player->setMacros({});
    if (m_desktop) {
        m_desktop->record(false);
        m_desktop->bind({});
    }
    m_desktop.reset();
    m_player.reset();
}

QString Backend::defaultFile() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/kvikk/macros.json";
}

void Backend::load() {
    QFile file(m_file);
    if (!file.exists()) {
        m_tutorial = true;
        return;
    }
    const QJsonDocument document = file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll())
                                                                  : QJsonDocument();
    if (!document.isObject()) {
        // Never overwrite a file we couldn't read.
        const QString aside = m_file + ".unreadable-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
        file.close();
        QFile::rename(m_file, aside);
        m_fileProblem = aside;
        return;
    }
    m_look = document.object().value("look").toString("dark");
    m_toldBackground = document.object().value("toldBackground").toBool();
    m_tutorial = document.object().value("tutorial").toBool();
    for (const QJsonValue &value : document.object().value("macros").toArray()) {
        const QJsonObject object = value.toObject();
        Entry entry;
        entry.id = QUuid::createUuid().toString(QUuid::Id128);
        entry.name = object.value("name").toString();
        entry.enabled = object.value("enabled").toBool(true);
        for (const QJsonValue &item : object.value("blocks").toArray()) {
            Block block;
            if (Block::fromJson(item.toObject(), &block) && !find(entry, block.id))
                entry.blocks << block;
        }
        m_macros << entry;
    }
}

void Backend::save() {
    QJsonArray macros;
    for (const Entry &entry : std::as_const(m_macros)) {
        QJsonArray blocks;
        for (const Block &block : entry.blocks)
            blocks << block.toJson();
        macros << QJsonObject{{"name", entry.name}, {"enabled", entry.enabled}, {"blocks", blocks}};
    }
    QDir().mkpath(QFileInfo(m_file).path());
    QSaveFile file(m_file);
    file.setDirectWriteFallback(false);
    const QByteArray json = QJsonDocument(QJsonObject{{"look", m_look}, {"toldBackground", m_toldBackground},
                                                      {"tutorial", m_tutorial}, {"macros", macros}}).toJson();
    // Recordings and texts can be private.
    const bool saved = file.open(QIODevice::WriteOnly)
                       && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
                       && file.write(json) == json.size() && file.commit();
    m_fileProblem = saved ? QString() : m_file;
}

void Backend::apply() {
    bindHotkeys();
    refresh();
}

void Backend::bindHotkeys() {
    // Saving or a Hyprland reload can get here during a recording, so keep the keys that end it
    // bound.
    if (m_recordingBlock) {
        m_player->setMacros({});
        if (!m_desktop)
            return;
        QList<Hotkey> wanted{{"stop", stopKeys}};
        if (m_showing)
            wanted << Hotkey{"show", showKeys};
        // After the second time, the macro's own hotkey ends the showing.
        const Entry *e = m_showing ? entry(macroNamed(m_recordingMacro)) : nullptr;
        for (const Block &block : e ? e->blocks : QList<Block>())
            if (block.type == Block::Hotkey && Hotkeys::validKeys(block.values.value("keys").toString())
                && !typingKey(block.values.value("keys").toString()))
                wanted << Hotkey{"try-" + QString::number(block.id), block.values.value("keys").toString()};
        m_desktopProblem = m_desktop->bind(wanted);
        if (m_showing != 1)
            m_desktopProblem = m_desktop->record(true);
        return;
    }
    if (m_desktop) {
        // Remove ours first, so that only the user's own binds are listed.
        m_desktopProblem = m_desktop->bind({});
        m_desktopBinds = m_desktop->binds();
    }
    m_stopBound = false;
    std::map<std::string, Macro> playable;
    QList<Hotkey> wanted;
    QList<Trigger> triggers;
    bool waits = false;
    for (int i = 0; i < m_macros.size(); ++i) {
        const Entry &entry = m_macros[i];
        // Always included, so that trying one macro doesn't reset the numbers of the others.
        if (Macro trial; compileTrial(entry, &trial))
            playable[trialId(entry)] = std::move(trial);
        if (!m_on)
            continue;
        for (const Block &block : entry.blocks) {
            Macro macro;
            if (!entry.enabled || !block.starts() || !blockProblem(i, block).isEmpty()
                || !Graph::compile(entry.blocks, block.id, m_keymap, &macro))
                continue;
            const std::string id = playId(entry, block);
            macro.group = entry.id.toStdString();
            waits = waits || macro.waitFor;
            playable[id] = std::move(macro);
            if (block.type == Block::Typed)
                triggers << Trigger{QString::fromStdString(id), block.values.value("text").toString(),
                                    block.values.value("app").toString()};
            else
                wanted << Hotkey{QString::fromStdString(id), block.values.value("keys").toString(), block.values.value("app").toString()};
        }
    }
    // m_screen can only change between these two calls, while nothing plays.
    m_player->setMacros({});
    m_screen = QRect();
    for (const QScreen *screen : QGuiApplication::screens())
        m_screen |= screen->geometry();
    m_player->setMacros(std::move(playable));
    if (m_desktop && !(wanted.isEmpty() && triggers.isEmpty())) {
        wanted << Hotkey{"stop", stopKeys};
        m_stopBound = true;
        m_desktopProblem = m_desktop->bind(wanted, triggers, m_keymap, waits);
    }
}

void Backend::flush() {
    m_pending.stop();
    save();
    // Moving or renaming shouldn't stop a playing macro.
    if (std::exchange(m_playersChanged, false))
        apply();
    else
        refresh();
}

void Backend::edited() {
    m_player->stopAll();
    m_playersChanged = true;
    m_pending.start();
    refresh();
}

void Backend::refresh() {
    if (!m_trying.isEmpty() && m_tryLeft == 0 && !m_player->running("trial" + m_trying.toStdString()))
        m_trying.clear();
    QVariantList view;
    m_playing = false;
    for (int i = 0; i < m_macros.size(); ++i) {
        const Entry &entry = m_macros[i];
        QVariantList blocks;
        QStringList keys;
        QHash<int, QString> problems;
        bool playing = false;
        for (const Block &block : entry.blocks) {
            QVariantMap map = block.values;
            if (map.contains("x")) {
                // x and y are already the block's own position.
                map["toX"] = map.take("x");
                map["toY"] = map.take("y");
            }
            if (block.type == Block::Recording) {
                const QString events = map.take("events").toString();
                map["count"] = events.isEmpty() ? 0 : events.count(';') + 1;
                map["length"] = Graph::recordedMs(events);
            }
            problems[block.id] = blockProblem(i, block);
            if (block.type == Block::Pattern) {
                const QString first = map.take("first").toString(), second = map.take("second").toString();
                map["shown"] = !first.isEmpty() && !second.isEmpty();
                map["preview"] = problems[block.id].isEmpty() ? describe(Pattern::at(first, second, 2, m_keymap).actions) : QString();
            }
            map.insert({{"id", block.id}, {"type", Block::typeName(block.type)}, {"x", block.x}, {"y", block.y},
                        {"next", block.next}, {"other", block.other}, {"branches", block.branches()}, {"problem", problems[block.id]}});
            blocks << map;
            if (block.type == Block::Hotkey) {
                if (!map["keys"].toString().isEmpty())
                    keys << map["keys"].toString();
            } else if (block.type == Block::Typed && !map["text"].toString().isEmpty()) {
                keys << "\"" + map["text"].toString() + "\"";
            }
            if (block.starts() && !keys.isEmpty() && !map["app"].toString().isEmpty())
                keys.last() += " · " + map["appName"].toString();
            if (block.starts())
                playing = playing || m_player->running(playId(entry, block));
        }
        const bool trying = m_trying == entry.id;
        playing = playing || m_player->running(trialId(entry));
        Macro trial;
        // Show the first problem found along the wires.
        QString problem = keys.isEmpty() ? tr("Choose a hotkey or a word that starts this macro") : QString();
        for (const Block &start : entry.blocks) {
            if (!start.starts())
                continue;
            QList<int> seen, waiting{start.id};
            while (problem.isEmpty() && !waiting.isEmpty()) {
                const Block *block = Graph::find(entry.blocks, waiting.takeFirst());
                if (!block || seen.contains(block->id))
                    continue;
                seen << block->id;
                problem = problems[block->id];
                waiting << block->next;
                if (block->branches())
                    waiting << block->other;
            }
        }
        m_playing = m_playing || playing;
        view << QVariantMap{{"id", entry.id}, {"name", entry.name}, {"enabled", entry.enabled},
                            {"keys", keys.join(", ")}, {"problem", problem}, {"playing", playing},
                            {"trying", trying ? (m_tryLeft > 0 ? 1 : 2) : 0}, {"canTry", compileTrial(entry, &trial)},
                            {"canUndo", !entry.undo.isEmpty()}, {"canRedo", !entry.redo.isEmpty()},
                            {"blocks", blocks}};
    }
    m_view = view;
    emit changed();
}

QString Backend::blockProblem(int macro, const Block &block) const {
    if (block.type != Block::Hotkey) {
        const QString problem = describe(Graph::compile(block, m_keymap));
        return !problem.isEmpty() || block.type != Block::Typed || block.next ? problem : tr("Connect a block to this one");
    }
    const QString keys = block.values.value("keys").toString();
    if (keys.isEmpty())
        return tr("Choose a hotkey");
    if (!block.values.value("app").toString().isEmpty() && m_desktop && !m_desktop->knowsApps())
        return canTurnOnApps() ? tr("Turn on Kvikk's GNOME extension to use one app") : tr("This desktop doesn't tell Kvikk which app is open");
    if (!Hotkeys::validKeys(keys))
        return tr("There is no key called \"%1\"").arg(keys);
    if (const QString problem = hotkeyProblem(macro, block.id, keys, block.values.value("app").toString()); !problem.isEmpty())
        return problem;
    return block.next ? QString() : tr("Connect a block to this one");
}

QString Backend::describe(const Script &script) const {
    switch (script.problem) {
    case Script::None: return {};
    case Script::Empty: return tr("Nothing to do yet");
    case Script::UnknownStep: return tr("\"%1\" is not a step").arg(script.detail);
    case Script::UnknownKey:
        if (script.detail.isEmpty())
            return tr("Choose a key");
        return tr("There is no key called \"%1\"").arg(script.detail);
    case Script::UnknownButton: return tr("There is no mouse button called \"%1\"").arg(script.detail);
    case Script::BadNumber: return tr("Needs a number, 1 or more");
    case Script::MissingText: return tr("Write the text to type");
    case Script::MissingName: return tr("Fill in every field");
    case Script::MissingColor: return tr("Pick a color");
    case Script::MissingArea: return tr("Pick where on the screen to look");
    case Script::NothingRecorded: return tr("Nothing recorded yet");
    case Script::NotShown: return tr("Show it twice first");
    case Script::DifferentSteps: return tr("The two times had different steps. Try again, doing the same things in the same order.");
    case Script::UnclearText:
        return tr("Can't tell what comes after \"%1\" and \"%2\"").arg(script.detail.section('\n', 0, 0), script.detail.section('\n', 1));
    case Script::CannotType: return tr("Your keyboard layout can't type \"%1\"").arg(script.detail);
    }
    return {};
}

bool Backend::needsPermission() const { return m_desktop && m_desktop->needsPermission(); }

bool Backend::needsScreen() const { return Screen::refused(); }

bool Backend::allowScreen() {
    if (!m_live || !Screen::asks() || (m_screenAllowed && !Screen::refused()))
        return true;
    if (m_askingForScreen)
        return false;
    m_askingForScreen = true;
    m_screenAllowed = !Screen::everything().isNull();
    m_askingForScreen = false;
    emit changed();
    return m_screenAllowed;
}

QString Backend::logo(const QString &color) {
    QFile file(":/kvikk.svg");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray svg = file.readAll().replace("<rect width=\"180\" height=\"180\"/>", "").replace("#fff", color.toLatin1());
    return "data:image/svg+xml;base64," + QString::fromLatin1(svg.toBase64());
}

void Backend::allowKeyboard() {
    // It's next to the app, both when installed in /usr and in another place.
    auto *allow = new QProcess(this);
    connect(allow, &QProcess::finished, this, [this, allow] {
        allow->deleteLater();
        // It takes a moment before the keyboards can be opened.
        QTimer::singleShot(1500, this, &Backend::apply);
    });
    connect(allow, &QProcess::errorOccurred, allow, &QObject::deleteLater);
    allow->start("pkexec", {QDir::cleanPath(QCoreApplication::applicationDirPath() + "/../lib/kvikk/allow-keyboard")});
}

QString Backend::problem() const {
    if (!m_fileProblem.isEmpty())
        return tr("There is a problem with this file: %1").arg(m_fileProblem);
    if (!m_live)
        return {};
    if (!m_device || !m_device->valid())
        return tr("Kvikk isn't allowed to press keys: no access to /dev/uinput. See Install in the README");
    if (needsPermission())
        return tr("Kvikk has to read your keyboard to notice your hotkeys. If you allow it, other programs you run can read it too.");
    if (needsScreen())
        return tr("Kvikk isn't allowed to look at the screen, so it can't find colors or text. If Allow does nothing, turn on Screenshots for Kvikk in Settings, Apps.");
    return m_desktopProblem.isEmpty() ? QString() : tr("Hyprland refused the hotkeys: %1").arg(m_desktopProblem);
}

void Backend::setOn(bool on) {
    if (m_on == on)
        return;
    m_on = on;
    apply();
}

Backend::Entry *Backend::entry(int macro) {
    return macro >= 0 && macro < m_macros.size() ? &m_macros[macro] : nullptr;
}

Block *Backend::find(Entry &entry, int block) {
    for (Block &candidate : entry.blocks)
        if (candidate.id == block)
            return &candidate;
    return nullptr;
}

Block Backend::make(const Entry &entry, Block::Type type, double x, double y) {
    Block block;
    for (const Block &other : entry.blocks)
        block.id = std::max(block.id, other.id);
    ++block.id;
    block.type = type;
    block.x = std::round(x);
    block.y = std::round(y);
    block.values = Block::defaults(type);
    return block;
}

std::string Backend::playId(const Entry &entry, const Block &block) {
    return entry.id.toStdString() + "x" + std::to_string(block.id);
}

// The undo list shares its data with entry.blocks until one of them changes, so look blocks up
// again with find() after calling this.
void Backend::remember(Entry &entry, const QString &edit) {
    if (!edit.isEmpty() && edit == entry.lastEdit)
        return;
    entry.lastEdit = edit;
    entry.undo << entry.blocks;
    if (entry.undo.size() > 200)
        entry.undo.removeFirst();
    entry.redo.clear();
}

void Backend::restore(int macro, QList<QList<Block>> &from, QList<QList<Block>> &to) {
    if (from.isEmpty())
        return;
    to << m_macros[macro].blocks;
    m_macros[macro].blocks = from.takeLast();
    m_macros[macro].lastEdit.clear();
    edited();
}

void Backend::undo(int macro) {
    if (Entry *e = entry(macro))
        restore(macro, e->undo, e->redo);
}

void Backend::redo(int macro) {
    if (Entry *e = entry(macro))
        restore(macro, e->redo, e->undo);
}

int Backend::add() {
    Entry entry;
    entry.id = QUuid::createUuid().toString(QUuid::Id128);
    entry.name = tr("New macro");
    entry.blocks << make(entry, Block::Hotkey, 0, 0);
    m_macros << entry;
    edited();
    return m_macros.size() - 1;
}

void Backend::remove(int macro) {
    if (!entry(macro))
        return;
    m_macros.removeAt(macro);
    m_playersChanged = true;
    flush();
}

void Backend::rename(int macro, const QString &name) {
    if (Entry *e = entry(macro)) {
        e->name = name;
        m_pending.start();
        refresh();
    }
}

void Backend::enable(int macro, bool enabled) {
    if (Entry *e = entry(macro)) {
        e->enabled = enabled;
        edited();
    }
}

int Backend::insertBlock(int macro, const QString &type, int after) {
    bool ok = false;
    const Block::Type wanted = Block::typeFrom(type, &ok);
    Entry *e = entry(macro);
    if (!e || !ok)
        return 0;
    remember(*e);
    const Block *previous = Graph::find(e->blocks, after);
    const bool starts = wanted == Block::Hotkey || wanted == Block::Typed;
    double left = 0, right = -column, bottom = 0;
    for (const Block &block : std::as_const(e->blocks)) {
        left = std::min(left, block.x);
        right = std::max(right, block.x);
        bottom = std::max(bottom, block.y + 300);
    }
    // Hotkeys start a new row, loose blocks go last.
    if (starts || !previous) {
        const Block block = make(*e, wanted, starts ? left : right + column,
                                 starts ? bottom : 0);
        e->blocks << block;
        edited();
        return block.id;
    }
    Block block = make(*e, wanted, previous->x + column, previous->y);
    block.next = previous->next;
    // Make room by moving the blocks after it, but not the ones a loop goes back to.
    QList<int> seen{after};
    for (Block *next = find(*e, block.next); next && !seen.contains(next->id) && next->x >= block.x - column / 2;
         next = find(*e, next->next)) {
        seen << next->id;
        next->x += column;
    }
    find(*e, after)->next = block.id;
    e->blocks << block;
    edited();
    return block.id;
}

int Backend::dropBlock(int macro, const QString &type, double x, double y, int from, bool other) {
    bool ok = false;
    const Block::Type wanted = Block::typeFrom(type, &ok);
    Entry *e = entry(macro);
    if (!e || !ok)
        return 0;
    remember(*e);
    const Block block = make(*e, wanted, x, y);
    if (Block *previous = find(*e, from); previous && !block.starts())
        (other ? previous->other : previous->next) = block.id;
    e->blocks << block;
    edited();
    return block.id;
}

void Backend::removeBlock(int macro, int block) {
    Entry *e = entry(macro);
    const Block *gone = e ? find(*e, block) : nullptr;
    if (!gone)
        return;
    const int next = gone->next;
    remember(*e);
    for (Block &other : e->blocks)
        for (int *wire : {&other.next, &other.other})
            if (*wire == block)
                *wire = next == other.id ? 0 : next;
    e->blocks.removeIf([block](const Block &other) { return other.id == block; });
    edited();
}

void Backend::moveBlock(int macro, int block, double x, double y) {
    Entry *e = entry(macro);
    Block *moved = e ? find(*e, block) : nullptr;
    if (!moved || (moved->x == std::round(x) && moved->y == std::round(y)))
        return;
    remember(*e);
    moved = find(*e, block);
    moved->x = std::round(x);
    moved->y = std::round(y);
    // The position doesn't affect playback.
    m_pending.start();
    refresh();
}

void Backend::connectBlocks(int macro, int from, int to, bool other) {
    Entry *e = entry(macro);
    Block *start = e ? find(*e, from) : nullptr;
    const Block *end = e ? find(*e, to) : nullptr;
    if (!start || (other ? start->other : start->next) == to || from == to || (to && (!end || end->starts())))
        return;
    remember(*e);
    (other ? find(*e, from)->other : find(*e, from)->next) = to;
    edited();
}

void Backend::setValue(int macro, int block, const QString &field, const QVariant &value) {
    Entry *e = entry(macro);
    Block *target = e ? find(*e, block) : nullptr;
    Block after = target ? *target : Block();
    if (!target || !after.set(field, value) || after.values == target->values)
        return;
    remember(*e, QString::number(block) + field);
    find(*e, block)->values = after.values;
    edited();
}

void Backend::setApp(int macro, int block, const QString &app, const QString &name) {
    Entry *e = entry(macro);
    Block *target = e ? find(*e, block) : nullptr;
    if (!target || !target->starts() || target->values.value("app").toString() == app)
        return;
    remember(*e);
    target = find(*e, block);
    target->set("app", app);
    target->set("appName", name);
    edited();
}

QString Backend::appName(const QString &app, const QString &title) {
    // Steam games are called steam_app_<number>.
    if (app.startsWith("steam_app_") && !title.isEmpty())
        return title;
    // Web apps look like chrome-discord.com__channels_@me-Default.
    static const QRegularExpression web("^[a-z]+-([a-z0-9-]+(\\.[a-z0-9-]+)+)_");
    if (const auto match = web.match(app); match.hasMatch())
        return match.captured(1);
    const QString last = app.section('.', -1);
    return last.isEmpty() ? app : last;
}

QVariantList Backend::openApps() const {
    const QJsonArray windows = m_desktop ? m_desktop->windows() : QJsonArray();
    QMap<QString, QString> names;
    for (const QJsonValue &window : windows) {
        const QString app = window["class"].toString();
        if (!app.isEmpty() && app != "kvikk" && !names.contains(app))
            names[app] = appName(app, window["title"].toString());
    }
    QVariantList apps;
    for (auto it = names.cbegin(); it != names.cend(); ++it) {
        const bool twin = names.values().count(it.value()) > 1;
        apps << QVariantMap{{"app", it.key()}, {"name", twin ? it.key() : it.value()}};
    }
    return apps;
}

QString Backend::hotkeyFor(int key, int modifiers, int scanCode) const {
    if (loneModifier(key))
        return {};
    QString name = m_keymap.nameOf(scanCode);
    if (name.isEmpty())
        name = QKeySequence(key).toString(QKeySequence::PortableText);
    QString keys;
    if (modifiers & Qt::ControlModifier)
        keys += "CTRL + ";
    if (modifiers & Qt::AltModifier)
        keys += "ALT + ";
    if (modifiers & Qt::ShiftModifier)
        keys += "SHIFT + ";
    if (modifiers & Qt::MetaModifier)
        keys += "SUPER + ";
    keys += name.size() == 1 ? name.toUpper() : name;
    return Hotkeys::validKeys(keys) ? keys : QString();
}

QString Backend::keysFor(int key, int modifiers, int scanCode) const {
    if (loneModifier(key))
        return {};
    QString name = m_keymap.scriptNameOf(scanCode);
    if (name.isEmpty())
        name = QKeySequence(key).toString(QKeySequence::PortableText).toLower();
    QString keys;
    if (modifiers & Qt::ControlModifier)
        keys += "ctrl+";
    if (modifiers & Qt::AltModifier)
        keys += "alt+";
    if (modifiers & Qt::ShiftModifier)
        keys += "shift+";
    if (modifiers & Qt::MetaModifier)
        keys += "super+";
    return keys + name;
}

bool Backend::typingKey(const QString &keys) const {
    const QStringList parts = keys.split(" + ");
    const QString key = parts.last();
    static const QStringList needed{"space", "return", "tab", "backspace", "escape", "delete",
                                    "left", "right", "up", "down"};
    const bool alone = !parts.contains("CTRL") && !parts.contains("ALT") && !parts.contains("SUPER");
    return alone && (key.size() == 1 || needed.contains(key.toLower())
                     || (!m_keymap.keysFor(U'a').isEmpty() && !key.isEmpty() && key.at(0).isLower()));
}

QString Backend::hotkeyProblem(int macro, int block, const QString &keys, const QString &app) const {
    const QStringList parts = keys.split(" + ");
    const QString key = parts.last();
    // Binding one of these alone would block normal typing. In a single app, like a game, that's
    // fine.
    if (app.isEmpty() && typingKey(keys))
        return tr("You need %1 for normal typing. Add Ctrl, Alt or Super, or use an F key.").arg(keys);
    if (keys == showKeys)
        return tr("%1 is for showing Kvikk something twice").arg(keys);
    if (keys == stopKeys)
        return tr("%1 stops every macro").arg(keys);
    // The first macro to use a key gets it.
    for (int i = 0; i <= macro && i < m_macros.size(); ++i)
        for (const Block &other : m_macros[i].blocks) {
            if (i == macro && other.id == block)
                break;
            if (other.type == Block::Hotkey && other.values.value("keys").toString() == keys
                && other.values.value("app").toString() == app)
                return tr("%1 is already used by \"%2\"").arg(keys, m_macros[i].name);
        }
    const int mask = (parts.contains("SHIFT") ? 1 : 0) | (parts.contains("CTRL") ? 4 : 0)
                     | (parts.contains("ALT") ? 8 : 0) | (parts.contains("SUPER") ? 64 : 0);
    // Page Down and Page Up each have two names.
    auto same = [](QString name) {
        name = name.toLower();
        return name == "page_down" ? QString("next") : name == "page_up" ? QString("prior") : name;
    };
    for (const QJsonValue &value : m_desktopBinds) {
        const QJsonObject bind = value.toObject();
        if (bind.value("submap").toString().isEmpty()
            && bind.value("modmask").toInt() == mask && same(bind.value("key").toString()) == same(key))
            return tr("%1 is already used by the desktop: %2").arg(keys, bind.value("description").toString());
    }
    return {};
}

void Backend::pick(int macro, int block, const QString &what) {
    const Entry *e = entry(macro);
    if (!e || m_countdown > 0)
        return;
    const QString id = e->id;
    // Ask now, while this window is in front.
    if (!allowScreen() || macroNamed(id) < 0 || m_countdown > 0)
        return;
    m_pickMacro = id;
    m_pickBlock = block;
    m_pickWhat = what;
    m_countdown = 3;
    m_second.start();
    emit pickingChanged();
}

int Backend::macroNamed(const QString &id) const {
    for (int i = 0; i < m_macros.size(); ++i)
        if (m_macros[i].id == id)
            return i;
    return -1;
}

void Backend::picked(QRect area, QColor color) {
    const int macro = macroNamed(m_pickMacro);
    if (macro < 0)
        return;
    if (m_pickWhat == "color") {
        if (!color.isValid()) {
            const QImage pixel = Screen::grab(QRect(area.topLeft(), QSize(1, 1)));
            if (pixel.isNull())
                return;
            color = pixel.pixelColor(0, 0);
        }
        setValue(macro, m_pickBlock, "color", color.name());
        // Search a small area around the pixel, unless an area is already set.
        const Block *block = find(m_macros[macro], m_pickBlock);
        if (!block || block->values.value("w").toInt() > 0)
            return;
        area = QRect(qMax(0, area.x() - 10), qMax(0, area.y() - 10), 20, 20);
    }
    setValue(macro, m_pickBlock, "x", area.x());
    setValue(macro, m_pickBlock, "y", area.y());
    if (m_pickWhat != "pointer") {
        setValue(macro, m_pickBlock, "w", area.width());
        setValue(macro, m_pickBlock, "h", area.height());
    }
}

void Backend::beginEvents() {
    std::lock_guard lock(m_recordMutex);
    m_record.clear();
    m_recordedAt = std::chrono::steady_clock::now();
}

QStringList Backend::takeEvents() {
    std::lock_guard lock(m_recordMutex);
    return std::exchange(m_record, {});
}

void Backend::startRecording(int macro, int block) {
    const Entry *e = entry(macro);
    if (!e || m_recordingBlock || !m_desktop)
        return;
    m_player->stopAll();
    m_recordingMacro = e->id;
    beginEvents();
    m_recordingBlock = block;
    apply();
    emit recordingChanged();
}

void Backend::startShowing(int macro, int block) {
    const Entry *e = entry(macro);
    if (!e || m_recordingBlock || (m_live && !m_desktop))
        return;
    m_recordingMacro = e->id;
    m_recordingBlock = block;
    m_showing = 1;
    m_firstTime.clear();
    m_tryKeys.clear();
    for (const Block &b : e->blocks)
        if (b.type == Block::Hotkey && m_tryKeys.isEmpty() && !typingKey(b.values.value("keys").toString()))
            m_tryKeys = b.values.value("keys").toString().remove(' ');
    apply();
    emit recordingChanged();
}

void Backend::showNext() {
    if (!m_showing)
        return;
    if (m_showing == 1) {
        beginEvents();
        m_showing = 2;
        if (m_desktop)
            m_desktopProblem = m_desktop->record(true);
        tell(tr("Kvikk is watching"), tr("Do it once, then press %1.").arg("Ctrl+Alt+Enter"));
    } else {
        const QString events = trimRecording(takeEvents(), true).join(';');
        // Ignore it if nothing was done in between.
        if (Pattern::read(events, m_keymap).isEmpty())
            return;
        if (m_showing == 2) {
            m_firstTime = events;
            m_showing = 3;
            beginEvents();
            tell(tr("Got it. Now do the next one"), m_tryKeys.isEmpty() ? tr("Then press %1 again.").arg("Ctrl+Alt+Enter")
                                                                    : tr("Then press %1 and Kvikk does the one after.").arg(m_tryKeys));
        } else {
            const int macro = macroNamed(m_recordingMacro), block = m_recordingBlock;
            const Pattern::Result next = Pattern::at(m_firstTime, events, 2, m_keymap);
            const QString first = std::exchange(m_firstTime, {});
            cancelShowing();
            setValue(macro, block, "first", first);
            setValue(macro, block, "second", events);
            flush();
            const Entry *e = entry(macro);
            const Block *shown = e ? Graph::find(e->blocks, block) : nullptr;
            if (!shown)
                return;
            if (next.problem == Pattern::Result::None)
                tell(tr("Kvikk can carry on"), tr("Next: %1").arg(describe(next.actions)));
            else
                tell(tr("Kvikk couldn't work it out"), blockProblem(macro, *shown));
            return;
        }
    }
    emit recordingChanged();
}

void Backend::tryShown(int hotkey) {
    if (m_showing != 3)
        return;
    // Leave out the press of the hotkey itself.
    const Entry *e = entry(macroNamed(m_recordingMacro));
    const Block *start = e ? Graph::find(e->blocks, hotkey) : nullptr;
    if (!start)
        return;
    const std::string id = playId(*e, *start);
    {
        const QString key = start->values.value("keys").toString().section(" + ", -1);
        const Script pressed = Script::parse("key " + key, m_keymap);
        std::lock_guard lock(m_recordMutex);
        for (const Step &step : pressed.steps)
            if (!m_record.isEmpty() && step.type == EV_KEY && m_record.last().endsWith(" d " + QString::number(step.code)))
                m_record.removeLast();
    }
    showNext();
    if (!m_showing)
        m_player->pressed(id);
}

void Backend::cancelShowing() {
    m_showing = 0;
    m_recordingBlock = 0;
    takeEvents();
    if (m_desktop)
        m_desktopProblem = m_desktop->record(false);
    apply();
    emit recordingChanged();
}

void Backend::startOver() { apply(); }

void Backend::tell(const QString &title, const QString &body) {
    if (m_live)
        QProcess::startDetached("notify-send", {"-a", "Kvikk", "-i", "kvikk", "-h", "string:x-canonical-private-synchronous:kvikk", "--", title, body});
}

QString Backend::describe(const QList<Pattern::Action> &actions) const {
    QStringList parts;
    for (const Pattern::Action &action : actions) {
        if (action.kind == Pattern::Action::Text)
            parts << tr("type \"%1\"").arg(action.text);
        else if (action.kind == Pattern::Action::Click)
            parts << tr("click at %1, %2").arg(action.from.x()).arg(action.from.y());
        else if (action.kind == Pattern::Action::Drag)
            parts << tr("drag to %1, %2").arg(action.to.x()).arg(action.to.y());
        else if (action.kind == Pattern::Action::Scroll)
            parts << tr("scroll");
        else {
            QStringList keys;
            for (int code : action.codes)
                keys << m_keymap.scriptNameOf(unsigned(code) + 8);
            parts << keys.join('+');
        }
    }
    const bool more = parts.size() > 6;
    return parts.mid(0, 6).join(", ") + (more ? " …" : "");
}

// Called on the listening thread.
void Backend::recorded(const std::string &event) {
    if (!m_recordingBlock)
        return;
    // Clicks are saved with their position. Mouse buttons are 272 and up.
    std::optional<QPoint> at;
    if ((event[0] == 'd' || event[0] == 'u') && event.size() == 5 && event.compare(2, 2, "27") == 0)
        at = m_desktop->pointer();
    // Without positions, a click can't be carried on with.
    if (event[0] != 'w' && event.size() == 5 && event.compare(2, 2, "27") == 0 && !at && m_showing)
        return;
    std::lock_guard lock(m_recordMutex);
    if (m_record.size() >= 20000)
        return;
    const auto now = std::chrono::steady_clock::now();
    // No wait before the first event.
    qint64 ms = m_record.isEmpty() ? 0 : std::chrono::duration_cast<std::chrono::milliseconds>(now - m_recordedAt).count();
    m_recordedAt = now;
    if (at) {
        m_record << QString("%1 m %2 %3").arg(ms).arg(at->x()).arg(at->y());
        ms = 0;
    }
    m_record << QString::number(ms) + " " + QString::fromStdString(event);
}

void Backend::stopRecording(bool byKeys) {
    if (!m_recordingBlock)
        return;
    if (m_showing) {
        cancelShowing();
        return;
    }
    const int block = m_recordingBlock.exchange(0);
    m_desktopProblem = m_desktop ? m_desktop->record(false) : QString();
    const QStringList events = takeEvents();
    setValue(macroNamed(m_recordingMacro), block, "events", trimRecording(events, byKeys).join(';'));
    m_playersChanged = true;
    flush();
    emit recordingChanged();
}

QStringList Backend::trimRecording(QStringList events, bool byKeys) {
    if (byKeys) {
        static const QStringList chord{"29", "97", "56", "100", "1", "28"};
        while (!events.isEmpty() && events.last().section(' ', 1, 1) == "d" && chord.contains(events.last().section(' ', 2)))
            events.removeLast();
        return events;
    }
    for (qsizetype i = events.size() - 1; i >= 0; --i)
        if (events[i].endsWith(" d 272"))
            return events.mid(0, i > 0 && events[i - 1].section(' ', 1, 1) == "m" ? i - 1 : i);
    return events;
}

void Backend::setTutorial(bool tutorial) {
    if (m_tutorial == tutorial)
        return;
    m_tutorial = tutorial;
    m_pending.start();
    emit tutorialChanged();
}

void Backend::setLook(const QString &look) {
    if (m_look == look)
        return;
    m_look = look;
    m_pending.start();
    emit lookChanged();
}

QList<int> Backend::activeBlocks(int macro) const {
    QList<int> active;
    if (macro < 0 || macro >= m_macros.size())
        return active;
    if (const int at = m_player->activeBlock(trialId(m_macros[macro])))
        active << at;
    for (const Block &block : m_macros[macro].blocks)
        if (block.starts())
            if (const int at = m_player->activeBlock(playId(m_macros[macro], block)))
                active << at;
    return active;
}

void Backend::stopAll() {
    m_player->stopAll();
    stopTrying();
}

bool Backend::compileTrial(const Entry &entry, Macro *macro) const {
    for (const Block &start : entry.blocks) {
        if (!start.starts())
            continue;
        QList<Block> blocks = entry.blocks;
        // The word wasn't typed, so there's nothing to erase.
        if (start.type == Block::Typed)
            for (Block &block : blocks)
                if (block.id == start.id)
                    block.set("erase", 0);
        if (!Graph::compile(blocks, start.id, m_keymap, macro))
            continue;
        macro->mode = Macro::Times;
        macro->times = 1;
        macro->waitFor = 0;
        macro->group = entry.id.toStdString();
        return true;
    }
    return false;
}

void Backend::tryIt(int macro) {
    if (m_recordingBlock || !entry(macro))
        return;
    stopAll();
    if (m_pending.isActive())
        flush();
    const Entry *e = entry(macro);
    Macro trial;
    if (!compileTrial(*e, &trial))
        return;
    m_trying = e->id;
    m_tryLeft = 3;
    // Without active hotkeys the stop keys aren't bound yet.
    if (m_desktop && !m_stopBound) {
        m_desktopProblem = m_desktop->bind({{"stop", stopKeys}});
        m_stopBound = true;
    }
    windowInFront(QGuiApplication::focusWindow());
    refresh();
}

void Backend::windowInFront(bool ours) {
    if (m_trying.isEmpty())
        return;
    if (m_tryLeft == 0) {
        // Stop when our own window gets focus, so it doesn't click in here.
        if (ours)
            stopTrying();
        return;
    }
    m_tryLeft = 3;
    if (ours) {
        m_tryTimer.stop();
        return;
    }
    m_tryTimer.start();
    const Entry *e = entry(macroNamed(m_trying));
    tell(tr("Trying \"%1\" in 3 seconds").arg(e ? e->name : QString()), tr("%1 stops it.").arg("Ctrl+Alt+Escape"));
}

void Backend::stopTrying() {
    if (m_trying.isEmpty())
        return;
    m_tryTimer.stop();
    m_tryLeft = 0;
    m_player->stop("trial" + m_trying.toStdString());
    m_trying.clear();
    refresh();
}

void Backend::windowClosed() {
    if (m_toldBackground || !m_live)
        return;
    m_toldBackground = true;
    m_pending.start();
    QProcess::startDetached("notify-send", {"-a", "Kvikk", "-i", "kvikk", "--", tr("Kvikk is still running"),
                                            tr("Your macros keep working. To quit, open Kvikk again and press Ctrl+Q.")});
}

bool Backend::canTurnOnApps() const { return m_live && !knowsApps() && Apps::onGnome(); }

void Backend::turnOnApps() { Apps::turnOnExtension(); }

void Backend::focusWindow() {
    if (m_desktop)
        m_desktop->focusWindow();
}
