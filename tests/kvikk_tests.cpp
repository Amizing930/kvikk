#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

#include <linux/input-event-codes.h>

#include "apps.h"
#include "autostart.h"
#include "backend.h"
#include "hotkeys.h"
#include "keyboards.h"
#include "pattern.h"
#include "screen.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

// Finds an item by objectName. findChild doesn't find what a Repeater, ListView or Loader creates.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A host that only sends steps.
Host sends(std::function<void(const Step &)> send) {
    Host host;
    host.send = std::move(send);
    return host;
}

Macro plays(const QString &script, Macro::Mode mode = Macro::Times, int times = 1) {
    Macro macro;
    macro.nodes.resize(1);
    macro.nodes[0].steps = Script::parse(script, Keymap("us")).steps;
    macro.mode = mode;
    macro.times = times;
    return macro;
}

Block block(int id, Block::Type type, int next, const QVariantMap &values = {}, int other = 0) {
    Block made;
    made.id = id;
    made.type = type;
    made.next = next;
    made.other = other;
    made.values = Block::defaults(type);
    for (auto it = values.begin(); it != values.end(); ++it)
        made.set(it.key(), it.value());
    return made;
}

} // namespace

class KvikkTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void scriptReadsEveryStep() {
        const Keymap us("us");
        QVERIFY(us.valid());
        auto parse = [&](const QString &text) { return Script::parse(text, us); };
        const Script key = parse("# copy\n  KEY Ctrl+C\n");
        QCOMPARE(key.problem, Script::None);
        QCOMPARE(key.steps.size(), size_t(4));
        QCOMPARE(int(key.steps[0].code), KEY_LEFTCTRL);
        QCOMPARE(int(key.steps[1].code), KEY_C);
        QCOMPARE(key.steps[1].value, 1);
        QCOMPARE(key.steps[2].value, 0);
        QCOMPARE(int(key.steps[3].code), KEY_LEFTCTRL);
        QCOMPARE(parse("type aB ").steps.size(), size_t(2 + 4 + 2));
        QCOMPARE(int(parse("click").steps[0].code), BTN_LEFT);
        QCOMPARE(parse("scroll down 3").steps.size(), size_t(3));
        QCOMPARE(parse("scroll down 3").steps[0].value, -1);
        QCOMPARE(parse("wait 50").steps[0].waitMs, 50);
        QCOMPARE(parse("down shift").steps.size(), size_t(1));
        // Every step has a wait.
        for (const Step &step : parse("key a\nclick\nscroll up").steps)
            QVERIFY(step.waitMs >= 1);
    }

    void scriptSaysWhatIsWrong() {
        const Keymap us("us");
        auto check = [&](const QString &text, Script::Problem problem, int line) {
            const Script script = Script::parse(text, us);
            QCOMPARE(script.problem, problem);
            QCOMPARE(script.line, line);
            QVERIFY(script.steps.empty());
        };
        check("", Script::Empty, 0);
        check("key a\njump", Script::UnknownStep, 2);
        check("key ctrl+nope", Script::UnknownKey, 1);
        check("key", Script::UnknownKey, 1);
        check("click sideways", Script::UnknownButton, 1);
        check("wait 0", Script::BadNumber, 1);
        check("wait soon", Script::BadNumber, 1);
        check("scroll up 0", Script::BadNumber, 1);
        check("type", Script::MissingText, 1);
        check("type blå", Script::CannotType, 1);
    }

    void scriptFollowsTheLayout() {
        const Script script = Script::parse("type å@", Keymap("no"));
        QCOMPARE(script.problem, Script::None);
        QCOMPARE(int(script.steps[0].code), KEY_LEFTBRACE);
        QCOMPARE(int(script.steps[2].code), KEY_RIGHTALT);
    }

    void playerPlaysASetNumberOfTimes() {
        std::mutex mutex;
        QList<int> sent;
        Player player(sends([&](const Step &s) { std::lock_guard lock(mutex); sent << (s.value ? s.code : -s.code); }));
        player.setMacros({{"m", plays("key a", Macro::Times, 3)}});
        player.pressed("nobody");
        player.pressed("m");
        QTRY_VERIFY(!player.running("m"));
        QCOMPARE(sent, (QList<int>{KEY_A, -KEY_A, KEY_A, -KEY_A, KEY_A, -KEY_A}));
    }

    void playerTogglesAndHolds() {
        std::atomic<int> downs{0}, balance{0};
        Player player(sends([&](const Step &s) { downs += s.value; balance += s.value ? 1 : -1; }));
        player.setMacros({{"t", plays("click", Macro::Toggle)}, {"h", plays("click", Macro::Hold)}});
        player.pressed("t");
        QTRY_VERIFY(downs > 5);
        player.released("t");
        QVERIFY(player.running("t"));
        player.pressed("t");
        QVERIFY(!player.running("t"));
        player.pressed("h");
        QTRY_VERIFY(downs > 10);
        player.released("h");
        QTRY_VERIFY(!player.running("h"));
        QCOMPARE(balance.load(), 0);
    }

    void playerLetsGoOfKeysAndWakesFromLongWaits() {
        QList<int> sent;
        Player player(sends([&](const Step &s) { sent << s.value; }));
        player.setMacros({{"m", plays("down w\nwait 600000")}});
        player.pressed("m");
        QTest::qWait(50);
        QVERIFY(player.running("m"));
        player.stopAll();
        QTRY_VERIFY(!player.running("m"));
        QCOMPARE(sent, (QList<int>{1, 0}));
    }

    void hotkeysOnlyLetNamesIntoLua() {
        QVERIFY(Hotkeys::validKeys("F6"));
        QVERIFY(Hotkeys::validKeys("CTRL + ALT + Escape"));
        QVERIFY(!Hotkeys::validKeys("F6\") os.exit() --"));
        QVERIFY(!Hotkeys::validKeys("F6\n"));
        QVERIFY(!Hotkeys::validKeys(""));
        QVERIFY(!Hotkeys::script({{"a", "F6\")"}}).contains("F6"));
    }

    void hotkeysLetTypingThrough() {
        // A consuming release bind would swallow what the macro types.
        const QByteArray lua = Hotkeys::script({{"a", "F6"}});
        const QByteArray release = lua.mid(lua.indexOf("kvikk:up:a"));
        QVERIFY(release.contains("non_consuming = true"));
        QCOMPARE(lua.count(" transparent = true"), 2);
    }

    void hotkeysBelongToApps() {
        const QByteArray lua = Hotkeys::script({{"a", "F6", "game"}, {"b", "F6"}, {"c", "F7"}});
        // The global hotkey is off in the game. F7 has no app-specific version.
        QCOMPARE(lua.count("kvikk_apps[#kvikk_apps + 1]"), 2);
        QVERIFY(!lua.contains("kvikk:left:c"));
        QVERIFY(Hotkeys::script({{"a", "F6", "\") os.exit() --"}}).count("os.exit") == 0);
    }

    void playerStopsRepeatingWhenItsAppIsLeft() {
        Player player(sends([](const Step &) {}));
        Macro often = plays("key a\nwait 5"), once = plays("wait 150");
        often.mode = Macro::Toggle;
        player.setMacros({{"often", often}, {"once", once}});
        player.pressed("often");
        player.pressed("once");
        player.left("often");
        player.left("once");
        QTRY_VERIFY_WITH_TIMEOUT(!player.running("often"), 100);
        QVERIFY(player.running("once"));
        QTRY_VERIFY(!player.running("once"));
    }

    void backendKeepsHotkeysToApps() {
        QTemporaryDir dir;
        Backend backend(dir.path() + "/m.json", false);
        auto problem = [&](int macro) { return backend.macros().value(macro).toMap()["blocks"].toList().value(0).toMap()["problem"].toString(); };
        for (int i = 0; i < 2; ++i) {
            backend.add();
            backend.insertBlock(i, "click", 1);
            backend.setValue(i, 1, "keys", "F6");
        }
        QVERIFY(!problem(1).isEmpty());
        backend.setApp(1, 1, "org.some.Game", "Game");
        QCOMPARE(problem(1), QString());
        QCOMPARE(backend.macros().value(1).toMap()["keys"].toString(), QString("F6 · Game"));
        backend.setApp(0, 1, "org.some.Game", "Game");
        QVERIFY(!problem(1).isEmpty());
        // A single letter is only allowed in one app.
        backend.setValue(1, 1, "keys", "E");
        QCOMPARE(problem(1), QString());
        backend.setApp(1, 1, "", "");
        QVERIFY(!problem(1).isEmpty());
        // Undo restores both values.
        backend.undo(1);
        QCOMPARE(backend.macros().value(1).toMap()["keys"].toString(), QString("E · Game"));

        QCOMPARE(Backend::appName("chrome-discord.com__channels_@me-Default", "x"), QString("discord.com"));
        QCOMPARE(Backend::appName("org.omarchy.agent", "x"), QString("agent"));
        QCOMPARE(Backend::appName("steam_app_440", "Team Fortress 2"), QString("Team Fortress 2"));
        QCOMPARE(Backend::appName("omawrite", "x"), QString("omawrite"));
    }

    void backendTriesAMacro() {
        QTemporaryDir dir;
        Backend backend(dir.path() + "/m.json", false);
        auto view = [&](const char *field) { return backend.macros().value(0).toMap()[field]; };
        backend.add();
        QVERIFY(!view("canTry").toBool());
        // Works without a hotkey and with macros turned off.
        const int wait = backend.insertBlock(0, "wait", 1);
        backend.setValue(0, wait, "ms", 120);
        backend.setOn(false);
        QVERIFY(view("canTry").toBool());
        QVERIFY(!view("problem").toString().isEmpty());
        backend.tryIt(0);
        QCOMPARE(view("trying").toInt(), 1);
        // Waits while our window has focus.
        backend.windowInFront(true);
        QTest::qWait(80);
        QCOMPARE(view("trying").toInt(), 1);
        QVERIFY(!view("playing").toBool());
        backend.windowInFront(false);
        QTRY_VERIFY(view("playing").toBool());
        QCOMPARE(view("trying").toInt(), 2);
        QCOMPARE(backend.activeBlocks(0), QList<int>{wait});
        QTRY_COMPARE(view("trying").toInt(), 0);
        // Going back to our window stops a loop.
        backend.connectBlocks(0, wait, wait, false);
        backend.tryIt(0);
        QTRY_VERIFY(view("playing").toBool());
        backend.windowInFront(true);
        QTRY_VERIFY(!view("playing").toBool());
        QCOMPARE(view("trying").toInt(), 0);
        backend.tryIt(0);
        backend.stopTrying();
        QTest::qWait(80);
        QVERIFY(!view("playing").toBool());
    }

    void hotkeysHearHyprland() {
        QTemporaryDir dir;
        QLocalServer server;
        QVERIFY(server.listen(dir.path() + "/.socket2.sock"));
        std::mutex mutex;
        QStringList heard;
        Hotkeys hotkeys(dir.path(),
                        [&](const std::string &id, bool down) {
                            std::lock_guard lock(mutex);
                            heard << QString::fromStdString(id) + (down ? " down" : " up");
                        },
                        [&] { std::lock_guard lock(mutex); heard << "reloaded"; });
        QTRY_VERIFY(server.hasPendingConnections());
        auto *socket = server.nextPendingConnection();
        socket->write("workspace>>2\ncustom>>kvikk:down:ab");
        socket->flush();
        QTest::qWait(20);
        socket->write("c\ncustom>>kvikk:up:abc\nconfigreloaded>>\n");
        socket->flush();
        QTRY_COMPARE([&] { std::lock_guard lock(mutex); return heard; }(),
                     (QStringList{"abc down", "abc up", "reloaded"}));
    }

    void graphFollowsTheWires() {
        const Keymap us("us");
        QList<Block> blocks{block(1, Block::Hotkey, 3, {{"mode", 1}, {"times", 4}}),
                            block(2, Block::Key, 0, {{"keys", "a"}, {"times", 2}, {"gap", 7}}),
                            block(3, Block::Click, 2, {{"button", "right"}, {"action", 1}})};
        Macro macro;
        QVERIFY(Graph::compile(blocks, 1, us, &macro));
        QCOMPARE(macro.mode, Macro::Toggle);
        QCOMPARE(macro.nodes.size(), size_t(2));
        QCOMPARE(macro.nodes[0].block, 3);
        QCOMPARE(int(macro.nodes[0].steps[0].code), BTN_RIGHT);
        QCOMPARE(macro.nodes[0].next, 1);
        QCOMPARE(macro.nodes[1].next, -1);
        QCOMPARE(macro.nodes[1].steps.size(), size_t(2 + 1 + 2));
        QCOMPARE(macro.nodes[1].steps[2].waitMs, 7);
        // Loops from there.
        blocks[1].next = 3;
        QVERIFY(Graph::compile(blocks, 1, us, &macro));
        QCOMPARE(macro.nodes[1].next, 0);
        // One block with a problem stops the whole macro.
        blocks[1].set("keys", "nope");
        QVERIFY(!Graph::compile(blocks, 1, us, &macro));
        QVERIFY(!Graph::compile(blocks, 2, us, &macro));
        // A field can't add extra steps, and text keeps its lines.
        QCOMPARE(Graph::compile(block(1, Block::Key, 0, {{"keys", "a\nkey b"}}), us).problem, Script::UnknownKey);
        QCOMPARE(Graph::compile(block(1, Block::Text, 0, {{"text", "a\n\nb"}}), us).steps.size(), size_t(8));
        QCOMPARE(Graph::compile(block(1, Block::Text, 0), us).problem, Script::MissingText);
        QCOMPARE(Graph::compile(block(1, Block::Move, 0, {{"x", 5}, {"y", -6}}), us).steps[0].y, -6);
        QCOMPARE(block(1, Block::Wait, 0, {{"ms", 1e12}}).values["ms"].toInt(), 3600000);
        QCOMPARE(block(1, Block::Wait, 0, {{"ms", 0}}).values["ms"].toInt(), 1);
    }

    void graphSaysWhatNewBlocksNeed() {
        const Keymap us("us");
        auto problem = [&](Block::Type type, const QVariantMap &values) { return Graph::compile(block(1, type, 0, values), us).problem; };
        QCOMPARE(problem(Block::Color, {}), Script::MissingColor);
        QCOMPARE(problem(Block::Color, {{"color", "#ff0000"}}), Script::MissingArea);
        QCOMPARE(problem(Block::Color, {{"color", "#ff0000"}, {"w", 5}, {"h", 5}}), Script::None);
        QCOMPARE(problem(Block::Words, {}), Script::MissingText);
        QCOMPARE(problem(Block::Recording, {}), Script::NothingRecorded);
        QCOMPARE(problem(Block::Notify, {}), Script::MissingText);
        QCOMPARE(problem(Block::Number, {{"name", " "}}), Script::MissingName);
        QCOMPARE(problem(Block::Typed, {{"text", ";mail"}}), Script::None);
        QCOMPARE(problem(Block::Typed, {{"text", "blå"}}), Script::CannotType);
    }

    void graphReadsARecording() {
        const auto steps = Graph::recorded("0 u 29;0 d 30;100 u 30;40 m 7 8;0 d 272;9 w -1;junk;5 d 99999", 200);
        // Skips releases without a press, and garbage.
        QCOMPARE(steps.size(), size_t(1 + 2 + 2 + 1 + 2));
        QCOMPARE(int(steps[0].code), KEY_A);
        QCOMPARE(steps[1].waitMs, 49); // half of 100, less the step's own
        QCOMPARE(steps[4].x, 7);
        QCOMPARE(int(steps[5].code), BTN_LEFT);
        QCOMPARE(steps[7].value, -1);
        QCOMPARE(Graph::recordedMs("0 d 30;100 u 30"), 100);
        QCOMPARE(Backend::trimRecording({"0 d 30", "5 u 30", "9 m 1 2", "0 d 272"}, false), (QStringList{"0 d 30", "5 u 30"}));
        QCOMPARE(Backend::trimRecording({"0 d 30", "5 d 29", "9 d 56", "3 d 1"}, true), QStringList{"0 d 30"});
    }

    // Counts to three with a message each time, then types it.
    void playerCountsAndBranches() {
        const Keymap us("us");
        const QList<Block> blocks{block(1, Block::Typed, 2, {{"text", "ab"}}),
                                  block(2, Block::Number, 3, {{"name", "N"}, {"operation", 1}, {"a", "1"}}),
                                  block(3, Block::Notify, 4, {{"title", "at {n}"}, {"body", "{what}"}}),
                                  block(4, Block::If, 5, {{"a", "n"}, {"compare", 0}, {"b", "3"}}, 2),
                                  block(5, Block::Text, 0, {{"text", "{n}"}})};
        std::mutex mutex;
        QList<int> sent;
        QStringList told;
        Host host = sends([&](const Step &s) { std::lock_guard lock(mutex); if (s.value) sent << s.code; });
        host.type = [&](const QString &text) { return Graph::typing(text, us).steps; };
        host.notify = [&](const QString &title, const QString &body) { std::lock_guard lock(mutex); told << title + body; };
        Player player(host);
        Macro macro;
        QVERIFY(Graph::compile(blocks, 1, us, &macro));
        player.setMacros({{"m", macro}});
        player.pressed("m");
        player.letGo(Macro::Letter);
        QTRY_VERIFY(!player.running("m"));
        QCOMPARE(told, (QStringList{"at 1{what}", "at 2{what}", "at 3{what}"}));
        // Erases the two typed letters first.
        QCOMPARE(sent, (QList<int>{KEY_BACKSPACE, KEY_BACKSPACE, KEY_3}));
    }

    void playerTakesTurnsAndRollsNumbers() {
        const Keymap us("us");
        const QList<Block> blocks{block(1, Block::Hotkey, 2), block(2, Block::Switch, 3, {}, 4),
                                  block(3, Block::Key, 0, {{"keys", "a"}}), block(4, Block::Key, 0, {{"keys", "b"}}),
                                  block(5, Block::Hotkey, 6, {{"times", 60}}),
                                  block(6, Block::Number, 7, {{"operation", 5}, {"a", "3"}, {"b", "1"}}),
                                  block(7, Block::Text, 0, {{"text", "{n}"}})};
        std::mutex mutex;
        QList<int> sent;
        Host host = sends([&](const Step &s) { std::lock_guard lock(mutex); if (s.value) sent << s.code; });
        host.type = [&](const QString &text) { return Graph::typing(text, us).steps; };
        Player player(host);
        Macro turns, rolls;
        QVERIFY(Graph::compile(blocks, 1, us, &turns));
        QVERIFY(Graph::compile(blocks, 5, us, &rolls));
        player.setMacros({{"t", turns}, {"r", rolls}});
        for (int i = 0; i < 3; ++i) {
            player.pressed("t");
            QTRY_VERIFY(!player.running("t"));
        }
        QCOMPARE(sent, (QList<int>{KEY_A, KEY_B, KEY_A}));
        sent.clear();
        player.pressed("r");
        QTRY_VERIFY(!player.running("r"));
        QCOMPARE(sent.size(), 60);
        QCOMPARE(QSet<int>(sent.begin(), sent.end()), (QSet<int>{KEY_1, KEY_2, KEY_3}));
    }

    void playerWaitsForWhatItLooksFor() {
        const Keymap us("us");
        const QVariantMap color{{"color", "#ff0000"}, {"w", 5}, {"h", 5}};
        QVariantMap once = color;
        once["wait"] = 1;
        const QList<Block> blocks{block(1, Block::Hotkey, 2), block(2, Block::Color, 3, color), block(3, Block::Move, 0, {{"found", 1}}),
                                  block(4, Block::Hotkey, 5), block(5, Block::Color, 0, once, 6), block(6, Block::Key, 0, {{"keys", "a"}})};
        std::atomic<int> looks{0};
        std::mutex mutex;
        QList<QPoint> moves;
        QList<int> keys;
        Host host = sends([&](const Step &s) {
            std::lock_guard lock(mutex);
            if (s.type == Step::MoveTo)
                moves << QPoint(s.x, s.y);
            else if (s.value)
                keys << s.code;
        });
        host.look = [&](const QVariantMap &) { return ++looks == 4 ? std::optional(QPoint(11, 12)) : std::nullopt; };
        Player player(host);
        Macro waits, checks;
        QVERIFY(Graph::compile(blocks, 1, us, &waits));
        QVERIFY(Graph::compile(blocks, 4, us, &checks));
        player.setMacros({{"w", waits}, {"c", checks}});
        player.pressed("w");
        QTRY_VERIFY(!player.running("w"));
        QCOMPARE(moves, QList<QPoint>{QPoint(11, 12)});
        player.pressed("c");
        QTRY_VERIFY(!player.running("c"));
        QCOMPARE(keys, QList<int>{KEY_A});
        // Can be stopped while it searches.
        player.pressed("w");
        QTRY_VERIFY(looks > 8);
        player.stopAll();
        QTRY_VERIFY(!player.running("w"));
    }

    void screenFindsColorsAndText() {
        QImage image(20, 10, QImage::Format_RGB32);
        image.fill(Qt::black);
        QVERIFY(!Screen::colorIn(image, Qt::red, 10));
        for (int x = 10; x < 15; ++x)
            image.setPixelColor(x, 4, QColor(250, 5, 5));
        QVERIFY(!Screen::colorIn(image, Qt::red, 4));
        QCOMPARE(*Screen::colorIn(image, Qt::red, 5), QPointF(12.5, 4.5));
        const QByteArray table = "level\tpage\n5\t1\t1\t1\t1\t1\t10\t20\t30\t10\t96\tGame\n5\t1\t1\t1\t1\t2\t50\t20\t30\t10\t96\tOver!\n";
        QCOMPARE(*Screen::textIn(table, "game  over"), QPointF(45, 25));
        QCOMPARE(*Screen::textIn(table, "OVER"), QPointF(65, 25));
        QVERIFY(!Screen::textIn(table, "start"));
        QVERIFY(!Screen::textIn(table, " "));
    }

    void screenshotsAreNeverLeftBehind() {
        QTemporaryDir dir;
        auto picture = [&](const QString &name) {
            QFile file(dir.filePath(name));
            [[maybe_unused]] const bool open = file.open(QIODevice::WriteOnly);
            return QVariantMap{{"uri", QUrl::fromLocalFile(file.fileName()).toString()}};
        };
        // In time: the caller gets the file.
        QPointer<PortalAnswer> answer = new PortalAnswer;
        QVERIFY(!answer->arrived());
        answer->response(0, picture("a b.png"));
        QVERIFY(answer->arrived());
        QCOMPARE(answer->take(), dir.filePath("a b.png"));
        QTRY_VERIFY(answer.isNull());
        // Too late: it's removed right away.
        answer = new PortalAnswer;
        QCOMPARE(answer->take(), QString());
        answer->response(0, picture("late.png"));
        QVERIFY(!QFile::exists(dir.filePath("late.png")));
        QTRY_VERIFY(answer.isNull());
        QVERIFY(!Screen::refused());
        answer = new PortalAnswer;
        answer->response(1, {});
        QVERIFY(Screen::refused());
        QCOMPARE(answer->take(), QString());
    }

    void triggersNeverBecomeCode() {
        const QByteArray lua = Hotkeys::triggerScript({{"a", "\") os.exit() --"}}, Keymap("us"));
        QVERIFY(!lua.contains("os.exit"));
        QVERIFY(lua.contains("\\034\\041\\032\\111\\115"));
        QVERIFY(Hotkeys::triggerScript({}, Keymap("us")).isEmpty());
        // Only the keys that finish a word are watched for release.
        QCOMPARE(Hotkeys::lastLetters({{"a", ";mail"}, {"b", "Hi"}}, Keymap("us")), QSet<int>({KEY_L + 8, KEY_I + 8}));
        QVERIFY(Hotkeys::letGoScript({{"a", ";mail"}}, Keymap("us")).contains("\"code:46\", hl.dsp.event(\"kvikk:free:16\")"));
        // Removing the recorder adds no binds.
        QVERIFY(!Hotkeys::recordScript(false).contains("hl.bind"));
    }

    void playerWaitsUntilModifiersAreLetGo() {
        std::atomic<int> sent{0};
        Player player(sends([&](const Step &) { ++sent; }));
        Macro macro = plays("key a");
        macro.waitFor = Macro::Ctrl | Macro::Shift;
        player.setMacros({{"m", macro}});
        player.pressed("m");
        player.letGo(Macro::Ctrl);
        player.letGo(Macro::Alt);
        QTest::qWait(40);
        QVERIFY(player.running("m"));
        QCOMPARE(sent.load(), 0);
        player.letGo(Macro::Shift);
        QTRY_VERIFY(!player.running("m"));
        QCOMPARE(sent.load(), 2);
        // Never plays if stopped while waiting.
        player.pressed("m");
        player.stopAll();
        QTRY_VERIFY(!player.running("m"));
        player.letGo(Macro::Ctrl | Macro::Shift);
        QCOMPARE(sent.load(), 2);
    }

    void graphKnowsWhichKeysAreHeld() {
        const Keymap us("us");
        auto waits = [&](Block::Type type, const QVariantMap &values) {
            Macro macro;
            Graph::compile({block(1, type, 2, values), block(2, Block::Wait, 0)}, 1, us, &macro);
            return macro.waitFor;
        };
        QCOMPARE(waits(Block::Hotkey, {{"keys", "F6"}}), 0);
        QCOMPARE(waits(Block::Hotkey, {{"keys", "CTRL + SUPER + F6"}}), int(Macro::Ctrl | Macro::Super));
        QCOMPARE(waits(Block::Hotkey, {{"keys", "CTRL + F6"}, {"mode", 2}}), 0);
        QCOMPARE(waits(Block::Typed, {{"text", ";mail"}}), int(Macro::Letter));
        QCOMPARE(waits(Block::Typed, {{"text", "mail!"}}), int(Macro::Letter | Macro::Shift));
    }

    void typingWaitsWhileAModifierIsDown() {
        std::atomic<int> sent{0};
        std::atomic<bool> down{true};
        Host host;
        host.send = [&](const Step &) { ++sent; };
        host.type = [](const QString &text) { return Graph::typing(text, Keymap("us")).steps; };
        host.modifierDown = [&] { return down.load(); };
        Player player(host);
        Macro macro;
        Node node;
        node.kind = Node::Text;
        node.values = {{"text", "ab"}};
        macro.nodes = {node};
        player.setMacros({{"m", macro}});
        player.pressed("m");
        QTest::qWait(80);
        QCOMPARE(sent.load(), 0);
        down = false;
        QTRY_VERIFY(sent.load() >= 4);
        // Stopping works while it waits.
        down = true;
        QTRY_VERIFY(!player.running("m"));
        player.pressed("m");
        player.stopAll();
        QTRY_VERIFY(!player.running("m"));
    }

    void logoFollowsTheLook() {
        const QString prefix = "data:image/svg+xml;base64,", url = Backend::logo("#123456");
        QVERIFY(url.startsWith(prefix));
        const QByteArray svg = QByteArray::fromBase64(url.mid(prefix.size()).toLatin1());
        QVERIFY(svg.contains("#123456"));
        QVERIFY(!svg.contains("<rect") && !svg.contains("#fff"));
    }

    void emptyHyprlandOptionsAreEmpty() {
        QCOMPARE(Hotkeys::optionIn(R"({"option": "input:kb_variant", "str": "[[EMPTY]]", "set": false})"), QString());
        QCOMPARE(Hotkeys::optionIn(R"({"option": "input:kb_layout", "str": "no", "set": true})"), QString("no"));
        QCOMPARE(Hotkeys::optionIn("no such option"), QString());
    }

    void keyWatcherFindsHotkeysAndWords() {
        KeyWatcher watcher;
        const Keymap keymap("us");
        watcher.bind({{"a1", "F6"}, {"b2", "CTRL + ALT + Escape"}, {"c3", "Page_Down"}, {"d4", "F7", "game"}}, {{"w", ";Hi"}}, keymap, true);
        QVERIFY(watcher.wantsKeys());
        std::deque<KeyWatcher::Event> events;
        auto taken = [&] {
            QString all;
            for (const auto &event : events)
                all += QString::number(event.kind) + QString::fromStdString(event.text) + (event.modifier ? "m" + QString::number(event.modifier) : "") + " ";
            events.clear();
            return all.trimmed();
        };
        auto tap = [&](int code) { return int(watcher.key(code, true, &events)) + int(watcher.key(code, false, &events)); };

        // Hotkeys are kept from the desktop, everything else is passed on.
        QCOMPARE(tap(KEY_F6), 0);
        QCOMPARE(taken(), QString("0a1 1a1"));
        QCOMPARE(tap(KEY_PAGEDOWN), 0);
        QCOMPARE(taken(), QString("0c3 1c3"));
        QCOMPARE(tap(KEY_F7), 2);
        QCOMPARE(taken(), QString());

        // The modifiers have to match.
        QVERIFY(watcher.key(KEY_LEFTCTRL, true, &events));
        QCOMPARE(tap(KEY_F6), 2);
        QVERIFY(watcher.key(KEY_LEFTALT, true, &events));
        QVERIFY(!watcher.key(KEY_ESC, true, &events));
        QVERIFY(watcher.key(KEY_LEFTCTRL, false, &events));
        QVERIFY(!watcher.key(KEY_ESC, false, &events));
        QVERIFY(watcher.key(KEY_LEFTALT, false, &events));
        QCOMPARE(taken(), QString("0b2 2m1 1b2 2m2"));

        // A word, with a typing mistake on the way. Moving the cursor starts over.
        auto word = [&](bool move) {
            tap(KEY_SEMICOLON);
            watcher.key(KEY_LEFTSHIFT, true, &events);
            tap(KEY_H);
            watcher.key(KEY_LEFTSHIFT, false, &events);
            tap(KEY_U);
            tap(KEY_BACKSPACE);
            if (move)
                tap(KEY_LEFT);
            events.clear();
            tap(KEY_I);
        };
        word(false);
        // The macro waits for the last letter to come up, or typing it again would do nothing.
        QCOMPARE(taken(), QString("0w 2m16"));
        word(true);
        QCOMPARE(taken(), QString("2m16"));

        watcher.bind({}, {}, keymap, false);
        QVERIFY(!watcher.wantsKeys());
        watcher.record(true);
        QCOMPARE(tap(KEY_A), 2);
        watcher.wheel(-1, &events);
        QCOMPARE(taken(), QString("3d 30 3u 30 3w -1"));
    }

    void keyWatcherKeepsHotkeysToApps() {
        KeyWatcher watcher;
        const Keymap keymap("us");
        watcher.bind({{"all", "F6"}, {"game", "F6", "org.some.Game"}, {"letter", "E", "org.some.Game"}},
                     {{"wordAll", "hi"}, {"wordGame", "hi", "org.some.Game"}}, keymap, false);
        std::deque<KeyWatcher::Event> events;
        auto taken = [&] {
            QStringList all;
            for (const auto &event : events)
                all << QString::number(event.kind) + QString::fromStdString(event.text);
            events.clear();
            return all.join(' ');
        };
        auto tap = [&](int code) { return int(watcher.key(code, true, &events)) + int(watcher.key(code, false, &events)); };

        QCOMPARE(tap(KEY_F6), 0);
        QCOMPARE(taken(), QString("0all 1all"));
        QCOMPARE(tap(KEY_E), 2);
        tap(KEY_H);
        tap(KEY_I);
        QCOMPARE(taken(), QString("0wordAll"));

        // KWin and Hyprland don't agree on capital letters.
        watcher.setApp("org.some.game", &events);
        QCOMPARE(taken(), QString("4all"));
        QCOMPARE(tap(KEY_F6), 0);
        QCOMPARE(taken(), QString("0game 1game"));
        QCOMPARE(tap(KEY_E), 0);
        QCOMPARE(taken(), QString("0letter 1letter"));
        tap(KEY_H);
        tap(KEY_I);
        QCOMPARE(taken(), QString("0wordGame"));

        // Half a word in one app doesn't count in the next, and a held key is still let go.
        tap(KEY_H);
        QVERIFY(!watcher.key(KEY_F6, true, &events));
        events.clear();
        watcher.setApp("other", &events);
        QCOMPARE(taken(), QString("4game 4letter"));
        QVERIFY(!watcher.key(KEY_F6, false, &events));
        QCOMPARE(taken(), QString("1game"));
        tap(KEY_I);
        QCOMPARE(taken(), QString());
    }

    void appsReadTheDesktopsHotkeys() {
        const QJsonObject close = Apps::bindFromQt(int(Qt::ALT) | Qt::Key_F4, "Close");
        QCOMPARE(close["modmask"].toInt(), 8);
        QCOMPARE(close["key"].toString(), QString("F4"));
        QCOMPARE(Apps::bindFromQt(int(Qt::META) | Qt::Key_PageDown, "").value("key").toString(), QString("Next"));
        QCOMPARE(Apps::bindFromQt(int(Qt::META) | Qt::Key_Equal, "").value("key").toString(), QString("equal"));

        const QJsonArray binds = Apps::bindsFromGsettings(
            "org.gnome.desktop.wm.keybindings close ['<Alt>F4']\n"
            "org.gnome.desktop.wm.keybindings switch-to-workspace-left ['<Super>Page_Up', '<Primary><Alt>Left']\n"
            "org.gnome.desktop.wm.keybindings maximize @as []\n"
            "org.gnome.shell.keybindings show-screenshot-ui ['Print']\n"
            "org.gnome.settings-daemon.plugins.media-keys some-setting 'word'\n");
        QCOMPARE(binds.size(), 4);
        QCOMPARE(binds[2]["modmask"].toInt(), 12);
        QCOMPARE(binds[2]["key"].toString(), QString("Left"));
        QCOMPARE(binds[2]["description"].toString(), QString("switch to workspace left"));
        QCOMPARE(binds[3]["key"].toString(), QString("Print"));
    }

    void autostartIsAService() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/user/kvikk.service";
        const QString link = dir.path() + "/user/graphical-session.target.wants/kvikk.service";
        Autostart autostart(path);
        QVERIFY(!autostart.on());
        autostart.setOn(true);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("\" --background\n"));
        QCOMPARE(QFileInfo(link).canonicalFilePath(), QFileInfo(path).canonicalFilePath());
        QVERIFY(autostart.on());
        autostart.setOn(false);
        QVERIFY(!QFile::exists(path));
        QVERIFY(!QFileInfo(link).isSymLink());
    }

    void patternCountsOn() {
        auto next = [](const char *a, const char *b, int count = 2) { return Pattern::textAt(a, b, count); };
        QCOMPARE(next("Invoice 1", "Invoice 2"), QString("Invoice 3"));
        QCOMPARE(next("Invoice 1", "Invoice 2", 11), QString("Invoice 12"));
        QCOMPARE(next("IMG_008", "IMG_009"), QString("IMG_010"));
        QCOMPARE(next("10", "8", 6), QString("-2"));
        QCOMPARE(next("row 5, col A", "row 10, col B"), QString("row 15, col C"));
        QCOMPARE(next("Friday", "Saturday", 3), QString("Monday"));
        QCOMPARE(next("NOV", "DEC"), QString("JAN"));
        QCOMPARE(next("2026-12-30", "2026-12-31"), QString("2027-01-01"));
        QCOMPARE(next("31.01.2027", "28.02.2027", 0), QString("31.01.2027"));
        QCOMPARE(next("15.11.2026", "15.12.2026"), QString("15.01.2027"));
        QCOMPARE(next("same", "same", 9), QString("same"));
        QVERIFY(next("Anna", "Bob").isNull());
        QVERIFY(next("1", "one 2").isNull());
    }

    void patternReadsWhatWasDone() {
        const Keymap us("us");
        // Ctrl+A already held (ignored), "Hx", backspace, "i", Enter, a click, a drag and two
        // scrolls down.
        const auto actions = Pattern::read("0 u 29;5 d 42;5 d 35;5 u 35;5 u 42;5 d 45;5 u 45;5 d 14;5 u 14;5 d 23;5 u 23;50 d 28;5 u 28;"
                                           "9 m 10 20;0 d 272;9 m 11 20;0 u 272;9 m 10 20;0 d 272;9 m 90 20;0 u 272;5 w -1;5 w -1;5 d 29;5 d 46;5 u 46;5 u 29", us);
        QCOMPARE(actions.size(), 6);
        QCOMPARE(actions[0].text, QString("Hi"));
        QCOMPARE(actions[1].codes, QList<int>{KEY_ENTER});
        QCOMPARE(actions[2].kind, Pattern::Action::Click);
        QCOMPARE(actions[3].kind, Pattern::Action::Drag);
        QCOMPARE(actions[3].to, QPoint(90, 20));
        QCOMPARE(actions[4].amount, -2);
        QCOMPARE(actions[5].codes, (QList<int>{KEY_LEFTCTRL, KEY_C}));
    }

    void patternMovesOnAndStopsAtTheEdge() {
        const Keymap us("us");
        const QString first = "0 m 100 200;0 d 272;5 m 100 200;0 u 272;9 d 2;9 u 2", second = "0 m 103 240;0 d 272;5 m 103 240;0 u 272;9 d 3;9 u 3";
        const auto third = Pattern::at(first, second, 2, us);
        QCOMPARE(third.problem, Pattern::Result::None);
        // 3 px is ignored, 40 px is movement.
        QCOMPARE(third.actions[0].from, QPoint(100, 280));
        QCOMPARE(third.actions[1].text, QString("3"));
        QVERIFY(!Pattern::play(third.actions, 100, QRect(0, 0, 500, 300), us).empty());
        QVERIFY(Pattern::play(Pattern::at(first, second, 3, us).actions, 100, QRect(0, 0, 500, 300), us).empty());
        QCOMPARE(Pattern::at(first, "0 d 2;5 u 2", 2, us).problem, Pattern::Result::DifferentSteps);
        QCOMPARE(Pattern::at("", second, 2, us).problem, Pattern::Result::NotShown);
        QCOMPARE(Pattern::at("0 d 30;1 d 30", "0 d 48;1 d 18", 2, us).problem, Pattern::Result::UnclearText);
    }

    void playerCarriesOnUntilTheEnd() {
        const Keymap us("us");
        std::mutex mutex;
        QList<int> counts;
        Host host = sends([](const Step &) {});
        host.carryOn = [&](const QVariantMap &, int count) {
            std::lock_guard lock(mutex);
            counts << count;
            return count < 5 ? Script::parse("key a", us).steps : std::vector<Step>();
        };
        Player player(host);
        Macro macro;
        QVERIFY(Graph::compile({block(1, Block::Hotkey, 2, {{"times", 2}}), block(2, Block::Pattern, 0, {{"first", "0 d 2"}, {"second", "0 d 3"}})}, 1, us, &macro));
        player.setMacros({{"m", macro}});
        for (int i = 0; i < 2; ++i) {
            player.pressed("m");
            QTRY_VERIFY(!player.running("m"));
        }
        // Continues where it stopped, and ends at the edge.
        QCOMPARE(counts, (QList<int>{2, 3, 4, 5}));
    }

    void backendIsShownSomethingTwice() {
        QTemporaryDir dir;
        Backend backend(dir.path() + "/m.json", false);
        backend.add();
        backend.setValue(0, 1, "keys", "F6");
        const int id = backend.insertBlock(0, "pattern", 1);
        auto info = [&] { return backend.macros().value(0).toMap()["blocks"].toList().value(1).toMap(); };
        QVERIFY(!info()["problem"].toString().isEmpty());
        backend.startShowing(0, id);
        backend.recorded("d 30"); // before it begins, on the way to the app
        backend.showNext();
        QCOMPARE(backend.showing(), 2);
        backend.showNext(); // nothing done yet
        QCOMPARE(backend.showing(), 2);
        for (const char *event : {"d 2", "u 2", "d 29", "d 56", "d 28"})
            backend.recorded(event);
        backend.showNext();
        QCOMPARE(backend.showing(), 3);
        for (const char *event : {"u 28", "u 56", "u 29", "d 3", "u 3", "d 29", "d 56", "d 28"})
            backend.recorded(event);
        backend.showNext();
        QCOMPARE(backend.showing(), 0);
        QCOMPARE(backend.recordingBlock(), 0);
        QCOMPARE(info()["problem"].toString(), QString());
        QCOMPARE(info()["preview"].toString(), QString("type \"3\""));
        // The macro's hotkey ends the second time and isn't recorded.
        backend.startShowing(0, id);
        backend.tryShown(1);
        QCOMPARE(backend.showing(), 1);
        backend.showNext();
        for (const char *event : {"d 4", "u 4"})
            backend.recorded(event);
        backend.tryShown(1);
        QCOMPARE(backend.showing(), 2);
        backend.showNext();
        for (const char *event : {"d 5", "u 5", "d 64"})
            backend.recorded(event);
        backend.tryShown(1);
        QCOMPARE(backend.showing(), 0);
        QCOMPARE(info()["problem"].toString(), QString());
        QCOMPARE(info()["preview"].toString(), QString("type \"5\""));
        // Cancelling keeps the old recordings.
        backend.startShowing(0, id);
        backend.showNext();
        backend.stopRecording(true);
        QCOMPARE(backend.showing(), 0);
        QCOMPARE(info()["preview"].toString(), QString("type \"5\""));
    }

    void playerLoopsFromTheMiddle() {
        std::mutex mutex;
        QList<int> sent;
        Player player(sends([&](const Step &s) { std::lock_guard lock(mutex); if (s.value) sent << s.code; }));
        Macro macro = plays("key a");
        macro.nodes.push_back(plays("key b").nodes[0]);
        macro.nodes[0].next = 1;
        macro.nodes[1].next = 1;
        macro.nodes[1].block = 9;
        player.setMacros({{"m", macro}});
        player.pressed("m");
        QTest::qWait(60);
        QCOMPARE(player.activeBlock("m"), 9);
        player.pressed("m");
        QVERIFY(!player.running("m"));
        QCOMPARE(player.activeBlock("m"), 0);
        QVERIFY(sent.size() > 5);
        QCOMPARE(sent.count(KEY_A), 1);
    }

    void backendKeepsMacros() {
        QTemporaryDir dir;
        const QString file = dir.path() + "/sub/macros.json";
        {
            Backend backend(file, false);
            QCOMPARE(backend.add(), 0);
            backend.rename(0, "Clicker");
            backend.setValue(0, 1, "keys", "F6");
            backend.setValue(0, 1, "mode", 1);
            QCOMPARE(backend.insertBlock(0, "click", 1), 2);
            backend.moveBlock(0, 2, 300, -40);
        } // Closing writes what was still waiting.
        Backend backend(file, false);
        const QVariantMap macro = backend.macros().value(0).toMap();
        QCOMPARE(macro["name"].toString(), QString("Clicker"));
        QCOMPARE(macro["keys"].toString(), QString("F6"));
        QCOMPARE(macro["problem"].toString(), QString());
        const QVariantMap hotkey = macro["blocks"].toList().value(0).toMap(), click = macro["blocks"].toList().value(1).toMap();
        QCOMPARE(hotkey["mode"].toInt(), 1);
        QCOMPARE(hotkey["next"].toInt(), 2);
        QCOMPARE(click["button"].toString(), QString("left"));
        QCOMPARE(click["y"].toInt(), -40);
        backend.remove(0);
        QVERIFY(Backend(file, false).macros().isEmpty());
    }

    void backendWiresBlocks() {
        QTemporaryDir dir;
        Backend backend(dir.path() + "/m.json", false);
        backend.add();
        auto wires = [&] {
            QStringList all;
            for (const QVariant &block : backend.macros().value(0).toMap()["blocks"].toList())
                all << block.toMap()["id"].toString() + ">" + block.toMap()["next"].toString();
            return all.join(' ');
        };
        backend.insertBlock(0, "key", 1);
        backend.insertBlock(0, "wait", 1); // goes in between
        QCOMPARE(wires(), QString("1>3 2>0 3>2"));
        backend.connectBlocks(0, 2, 3); // a loop
        QCOMPARE(wires(), QString("1>3 2>3 3>2"));
        backend.connectBlocks(0, 2, 1); // into a hotkey
        backend.connectBlocks(0, 2, 2); // to itself
        backend.connectBlocks(0, 2, 77);
        QCOMPARE(wires(), QString("1>3 2>3 3>2"));
        backend.removeBlock(0, 3); // heals, and doesn't leave 2 wired to itself
        QCOMPARE(wires(), QString("1>2 2>0"));
        backend.undo(0);
        QCOMPARE(wires(), QString("1>3 2>3 3>2"));
        backend.redo(0);
        QCOMPARE(wires(), QString("1>2 2>0"));
        QCOMPARE(backend.dropBlock(0, "text", 10, 20, 2), 3);
        QCOMPARE(wires(), QString("1>2 2>3 3>0"));
        // Typing one value is one undo step.
        backend.setValue(0, 3, "text", "a");
        backend.setValue(0, 3, "text", "ab");
        backend.undo(0);
        QCOMPARE(backend.macros().value(0).toMap()["blocks"].toList().value(2).toMap()["text"].toString(), QString());
        // The second output has its own wire.
        QCOMPARE(backend.dropBlock(0, "if", 0, 0, 0), 4);
        backend.connectBlocks(0, 4, 2);
        backend.connectBlocks(0, 4, 3, true);
        QCOMPARE(backend.macros().value(0).toMap()["blocks"].toList().value(3).toMap()["other"].toInt(), 3);
        backend.removeBlock(0, 3);
        QCOMPARE(wires(), QString("1>2 2>0 4>2"));
        QCOMPARE(backend.macros().value(0).toMap()["blocks"].toList().value(2).toMap()["other"].toInt(), 0);
    }

    void backendSetsAnUnreadableFileAside() {
        QTemporaryDir dir;
        const QString file = dir.path() + "/macros.json";
        QVERIFY(write(file, "not json"));
        Backend backend(file, false);
        QVERIFY(!backend.problem().isEmpty());
        QCOMPARE(QDir(dir.path()).entryList({"macros.json.unreadable-*"}).size(), 1);
    }

    void backendChecksHotkeys() {
        QTemporaryDir dir;
        Backend backend(dir.path() + "/m.json", false);
        backend.add();
        backend.add();
        backend.setValue(0, 1, "keys", "F6");
        QCOMPARE(backend.hotkeyFor(Qt::Key_F6, Qt::ControlModifier, 0), QString("CTRL + F6"));
        QCOMPARE(backend.hotkeyFor(Qt::Key_Control, Qt::ControlModifier, 37), QString());
        QCOMPARE(backend.hotkeyFor(Qt::Key_A, Qt::ControlModifier, KEY_A + 8), QString("CTRL + A"));
        QVERIFY(backend.hotkeyProblem(0, 1, "F6").isEmpty());
        QVERIFY(!backend.hotkeyProblem(1, 1, "F6").isEmpty());
        QVERIFY(!backend.hotkeyProblem(1, 1, "A").isEmpty());
        QVERIFY(!backend.hotkeyProblem(1, 1, "SHIFT + A").isEmpty());
        QVERIFY(!backend.hotkeyProblem(1, 1, "space").isEmpty());
        QVERIFY(!backend.hotkeyProblem(1, 1, "comma").isEmpty());
        QVERIFY(backend.hotkeyProblem(1, 1, "CTRL + A").isEmpty());
        QVERIFY(!backend.hotkeyProblem(1, 1, Backend::stopKeys).isEmpty());
        QCOMPARE(backend.keysFor(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier, KEY_C + 8), QString("ctrl+shift+c"));
        QCOMPARE(backend.keysFor(Qt::Key_Return, 0, KEY_ENTER + 8), QString("enter"));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir;
        Backend backend(dir.path() + "/macros.json", false);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("backend", &backend);
        Autostart autostart(dir.path() + "/user/kvikk.service");
        engine.rootContext()->setContextProperty("autostart", &autostart);
        engine.rootContext()->setContextProperty("startHidden", false);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QVERIFY(backend.tutorial());
        backend.setTutorial(false);
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(backend.macros().size(), 1);
        auto middle = [&](const QString &name) {
            auto *target = item(window->contentItem(), name);
            if (!target)
                qWarning("no item %s", qPrintable(name));
            return target ? target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint() : QPoint();
        };
        auto click = [&](const QString &name) { QTest::mouseClick(window, Qt::LeftButton, {}, middle(name)); };
        auto drag = [&](QPoint from, QPoint to) {
            QTest::mousePress(window, Qt::LeftButton, {}, from);
            for (int i = 1; i <= 8; ++i)
                QTest::mouseMove(window, from + (to - from) * i / 8);
            QTest::mouseRelease(window, Qt::LeftButton, {}, to);
        };
        auto block = [&](int i) { return backend.macros().value(0).toMap()["blocks"].toList().value(i).toMap(); };

        // Every block button fits in a tiled window on a small screen.
        const QSize size = window->size();
        window->resize(616, 690);
        for (const char *type : {"recording", "pattern", "notify", "switch"}) {
            auto *button = item(window->contentItem(), QString("add ") + type);
            QVERIFY(button);
            QTRY_VERIFY(button->mapToScene(QPointF(button->width(), 0)).x() <= 616 - 14);
        }
        window->resize(size);
        QTRY_COMPARE(window->contentItem()->width(), size.width());

        // A letter alone isn't a valid hotkey.
        click("record 1");
        QTest::keyClick(window, Qt::Key_A);
        QVERIFY(item(window->contentItem(), "problem 1")->property("text").toString().contains("normal typing"));
        click("record 1");
        QTest::keyClick(window, Qt::Key_F6);
        QCOMPARE(block(0)["keys"].toString(), QString("F6"));

        click("add click");
        click("add wait");
        QCOMPARE(block(0)["next"].toInt(), 2);
        QCOMPARE(block(1)["next"].toInt(), 3);
        QCOMPARE(item(window->contentItem(), "status")->property("text").toString().left(5), QString("Ready"));

        // Typing in the middle of a field keeps the cursor.
        click("wait 3");
        QTest::keyClick(window, Qt::Key_4);
        QTest::keyClick(window, Qt::Key_6);
        QTest::keyClick(window, Qt::Key_Left);
        QTest::keyClick(window, Qt::Key_5);
        QTest::keyClick(window, Qt::Key_5);
        QCOMPARE(block(2)["ms"].toInt(), 4556);
        QTest::keyClick(window, Qt::Key_Return);

        click("add text");
        click("text 4");
        for (char c : {'a', 'c'})
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Left);
        QTest::keyClick(window, 'b');
        QTest::keyClick(window, 'b');
        QCOMPARE(block(3)["text"].toString(), QString("abbc"));
        QTest::keyClick(window, Qt::Key_Escape);

        // Connect to an earlier block, then remove the wire.
        const QPoint target = middle("block 2");
        drag(middle("out 4"), target);
        QCOMPARE(block(3)["next"].toInt(), 2);
        click("cut 4");
        QCOMPARE(block(3)["next"].toInt(), 0);

        // Drag a block by its header.
        const double before = block(3)["y"].toDouble();
        auto *text = item(window->contentItem(), "block 4");
        const QPoint grip = text->mapToScene(QPointF(60, 20)).toPoint();
        drag(grip, grip + QPoint(0, 80));
        QVERIFY(block(3)["y"].toDouble() > before + 40);
        QCOMPARE(text->y(), block(3)["y"].toDouble());

        // Dropping a wire on empty canvas opens the menu.
        auto *menu = window->findChild<QObject *>("addMenu");
        drag(middle("out 4"), middle("out 4") + QPoint(20, 160));
        QTRY_VERIFY(menu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("visible").toBool());

        // Themes
        click("look green");
        QCOMPARE(window->color(), QColor("#010a04"));
        click("look dark");
        QCOMPARE(window->color(), QColor("#000000"));

        click("loginSwitch");
        QVERIFY(autostart.on());
        click("loginSwitch");
        QVERIFY(!autostart.on());

        // Delete removes the selected block, but not while typing.
        click("text 4");
        QTest::keyClick(window, Qt::Key_Delete);
        QCOMPARE(block(3)["id"].toInt(), 4);
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::keyClick(window, Qt::Key_Delete);
        QVERIFY(block(3).isEmpty());
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(block(3)["text"].toString(), QString("abbc"));

        // Switching macros.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QVERIFY(!item(window->contentItem(), "block 4"));
        QTest::keyClick(window, Qt::Key_Up, Qt::ControlModifier);
        QVERIFY(item(window->contentItem(), "block 4"));
        QCOMPARE(block(3)["text"].toString(), QString("abbc"));

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        // Material popups animate out, so visible changes later than opened.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void tutorialMakesAMacro() {
        QTemporaryDir dir;
        const QString file = dir.path() + "/macros.json";
        Backend backend(file, false);
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        Autostart autostart(dir.path() + "/user/kvikk.service");
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("autostart", &autostart);
        engine.rootContext()->setContextProperty("startHidden", false);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto find = [&](const QString &name) { return item(window->contentItem(), name); };
        auto click = [&](const QString &name) {
            QTest::qWait(50); // the layout has to settle first
            auto *target = find(name);
            QVERIFY2(target && target->isVisible(), qPrintable(name));
            QTest::mouseClick(window, Qt::LeftButton, {}, target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint());
        };
        auto says = [&](const QString &text) { return find("tutorialText")->property("text").toString().contains(text); };

        QVERIFY(says("New to Kvikk"));
        click("tutorialNext");
        QVERIFY(says("New macro"));
        click("addButton");
        QVERIFY(says("Choose a hotkey"));
        click("record 1");
        QTest::keyClick(window, Qt::Key_A);
        QVERIFY(says("normal typing"));
        click("record 1");
        QTest::keyClick(window, Qt::Key_F6);
        QVERIFY(says("Click text"));
        click("add text");
        QVERIFY(says("write something"));
        QVERIFY(!find("tutorialNext")->isEnabled());
        click("text 2");
        QTest::keyClick(window, 'h');
        QTest::keyClick(window, 'i');
        click("tutorialNext");
        QVERIFY(says("Press F6"));
        QVERIFY(find("practice")->hasActiveFocus());
        QTest::keyClick(window, 'h');
        QTest::keyClick(window, 'i');
        QTRY_VERIFY(says("It works"));
        click("tutorialNext");
        QVERIFY(!backend.tutorial());
        QVERIFY(!find("tutorialText")->isVisible());

        // From the help it starts over, with a new macro.
        window->findChild<QObject *>("tutorialAgain")->metaObject()->invokeMethod(window->findChild<QObject *>("tutorialAgain"), "clicked");
        QVERIFY(says("New macro"));
        click("tutorialSkip");
        QVERIFY(!backend.tutorial());
        QCOMPARE(backend.macros().size(), 1);

        // Only shown to new users.
        QTRY_VERIFY(QFile::exists(file));
        QTest::qWait(500);
        QVERIFY(!Backend(file, false).tutorial());
        QVERIFY(write(dir.path() + "/old.json", R"({"macros": []})"));
        QVERIFY(!Backend(dir.path() + "/old.json", false).tutorial());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }
};

QTEST_MAIN(KvikkTests)
#include "kvikk_tests.moc"
