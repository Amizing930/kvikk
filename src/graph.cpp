#include "graph.h"

#include "hotkeys.h"
#include "pattern.h"

#include <QColor>
#include <QHash>
#include <QSet>

#include <linux/input-event-codes.h>

namespace {

const QStringList typeNames{"hotkey", "typed", "key", "text", "click", "move", "scroll", "wait",
                            "recording", "color", "words", "notify", "number", "if", "switch", "pattern"};

struct Range { int from, to; };

const QHash<QString, Range> &ranges() {
    static const QHash<QString, Range> all{
        {"mode", {0, 2}}, {"times", {1, 100000}}, {"action", {0, 2}}, {"gap", {0, 3600000}},
        {"amount", {1, 1000}}, {"ms", {1, 3600000}}, {"random", {0, 3600000}},
        {"x", {-32000, 32000}}, {"y", {-32000, 32000}}, {"w", {0, 32000}}, {"h", {0, 32000}},
        {"erase", {0, 1}}, {"found", {0, 1}}, {"wait", {0, 1}}, {"tolerance", {0, 255}}, {"speed", {10, 1000}},
        {"operation", {0, 5}}, {"compare", {0, 2}}};
    return all;
}

} // namespace

bool Block::branches() const {
    return type == If || type == Switch || ((type == Color || type == Words) && values.value("wait").toInt() == 1);
}

QString Block::typeName(Type type) { return typeNames.at(type); }

Block::Type Block::typeFrom(const QString &name, bool *ok) {
    const qsizetype index = typeNames.indexOf(name);
    *ok = index >= 0;
    return *ok ? Type(index) : Hotkey;
}

QVariantMap Block::defaults(Type type) {
    switch (type) {
    case Hotkey: return {{"keys", ""}, {"mode", 0}, {"times", 1}, {"app", ""}, {"appName", ""}};
    case Key: return {{"keys", ""}, {"action", 0}, {"times", 1}, {"gap", 50}};
    case Text: return {{"text", ""}};
    case Click: return {{"button", "left"}, {"action", 0}, {"times", 1}, {"gap", 50}};
    case Move: return {{"x", 0}, {"y", 0}, {"found", 0}};
    case Scroll: return {{"direction", "down"}, {"amount", 3}};
    case Wait: return {{"ms", 100}, {"random", 0}};
    case Typed: return {{"text", ""}, {"erase", 1}, {"app", ""}, {"appName", ""}};
    case Recording: return {{"events", ""}, {"speed", 100}};
    case Color: return {{"color", ""}, {"tolerance", 20}, {"x", 0}, {"y", 0}, {"w", 0}, {"h", 0}, {"wait", 0}};
    case Words: return {{"text", ""}, {"x", 0}, {"y", 0}, {"w", 0}, {"h", 0}, {"wait", 0}};
    case Notify: return {{"title", ""}, {"body", ""}};
    case Number: return {{"name", "n"}, {"operation", 0}, {"a", "0"}, {"b", "10"}};
    case If: return {{"a", "n"}, {"compare", 0}, {"b", "0"}};
    case Switch: return {};
    case Pattern: return {{"first", ""}, {"second", ""}, {"speed", 100}};
    }
    return {};
}

bool Block::set(const QString &field, const QVariant &value) {
    if (!values.contains(field))
        return false;
    if (const auto range = ranges().constFind(field); range != ranges().constEnd()) {
        // Clamp numbers that are too big for an int.
        const double number = value.toDouble();
        values[field] = int(qBound<double>(range->from, number, range->to));
    } else {
        values[field] = value.toString();
    }
    return true;
}

QJsonObject Block::toJson() const {
    return {{"id", id}, {"type", typeName(type)}, {"x", x}, {"y", y}, {"next", next}, {"other", other},
            {"values", QJsonObject::fromVariantMap(values)}};
}

bool Block::fromJson(const QJsonObject &object, Block *block) {
    bool ok = false;
    block->type = typeFrom(object.value("type").toString(), &ok);
    block->id = object.value("id").toInt();
    block->x = object.value("x").toDouble();
    block->y = object.value("y").toDouble();
    block->next = object.value("next").toInt();
    block->other = object.value("other").toInt();
    block->values = defaults(block->type);
    const QVariantMap values = object.value("values").toObject().toVariantMap();
    for (auto it = values.begin(); it != values.end(); ++it)
        block->set(it.key(), it.value());
    return ok && block->id > 0;
}

const Block *Graph::find(const QList<Block> &blocks, int id) {
    for (const Block &block : blocks)
        if (block.id == id)
            return &block;
    return nullptr;
}

Script Graph::typing(const QString &text, const Keymap &keymap) {
    QStringList steps;
    const QStringList lines = text.split('\n');
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (i > 0)
            steps << "key enter";
        if (!lines[i].isEmpty())
            steps << "type " + lines[i];
    }
    if (text.isEmpty())
        steps << "type";
    return Script::parse(steps.join('\n'), keymap);
}

std::vector<Step> Graph::recorded(const QString &events, int speed) {
    std::vector<Step> steps;
    QSet<int> down;
    for (const QString &event : events.split(';', Qt::SkipEmptyParts)) {
        const QStringList parts = event.split(' ');
        if (parts.size() < 3)
            continue;
        Step step;
        step.waitMs = 1;
        const int number = parts[2].toInt();
        if (parts[1] == "d" || parts[1] == "u") {
            // Skip keys that were already held when the recording began.
            if (number <= 0 || number > KEY_MAX || (parts[1] == "u" && !down.remove(number)))
                continue;
            if (parts[1] == "d")
                down.insert(number);
            step.type = EV_KEY;
            step.code = static_cast<unsigned short>(number);
            step.value = parts[1] == "d";
        } else if (parts[1] == "w") {
            step.type = EV_REL;
            step.code = REL_WHEEL;
            step.value = number > 0 ? 1 : -1;
        } else if (parts[1] == "m" && parts.size() == 4) {
            step.type = Step::MoveTo;
            step.x = number;
            step.y = parts[3].toInt();
        } else {
            continue;
        }
        // Every step takes 1 ms itself.
        const int wait = int(qBound(qint64(0), qint64(parts[0].toInt()) * 100 / qMax(1, speed), qint64(3600000))) - 1;
        if (wait > 0) {
            Step pause;
            pause.waitMs = wait;
            steps.push_back(pause);
        }
        steps.push_back(step);
    }
    return steps;
}

int Graph::recordedMs(const QString &events) {
    qint64 total = 0;
    for (const QString &event : events.split(';', Qt::SkipEmptyParts))
        total += event.section(' ', 0, 0).toInt();
    return int(qMin<qint64>(total, 1 << 30));
}

Script Graph::compile(const Block &block, const Keymap &keymap) {
    auto text = [&](const char *field) { return block.values.value(field).toString(); };
    auto number = [&](const char *field) { return block.values.value(field).toInt(); };
    // A newline in a field must not start a new step.
    auto line = [&](const char *field) { return text(field).simplified(); };
    static const QStringList verbs{"key ", "down ", "up "};

    auto bad = [](Script::Problem problem, const QString &detail = {}) {
        Script script;
        script.problem = problem;
        script.detail = detail;
        return script;
    };
    const bool noArea = number("w") < 1 || number("h") < 1;

    QString once;
    int times = 1, gap = 0;
    switch (block.type) {
    case Block::Hotkey:
        return bad(Script::Empty);
    case Block::Typed: {
        const Script script = typing(text("text"), keymap);
        // The word is matched per key press, so each letter must be one key, with or without
        // Shift.
        for (const Step &step : script.steps)
            if (step.code == KEY_RIGHTALT || step.code == KEY_ENTER)
                return bad(Script::CannotType, text("text").simplified());
        return script;
    }
    case Block::Recording: {
        Script script;
        script.steps = recorded(text("events"), number("speed"));
        return script.steps.empty() ? bad(Script::NothingRecorded) : script;
    }
    case Block::Color:
        if (!QColor::isValidColorName(text("color")))
            return bad(Script::MissingColor);
        return noArea ? bad(Script::MissingArea) : Script();
    case Block::Words:
        if (line("text").isEmpty())
            return bad(Script::MissingText);
        return noArea ? bad(Script::MissingArea) : Script();
    case Block::Notify:
        return line("title").isEmpty() ? bad(Script::MissingText) : Script();
    case Block::Number:
        return line("name").isEmpty() ? bad(Script::MissingName) : Script();
    case Block::If:
        return line("a").isEmpty() || line("b").isEmpty() ? bad(Script::MissingName) : Script();
    case Block::Switch:
        return {};
    case Block::Pattern: {
        const ::Pattern::Result next = ::Pattern::at(text("first"), text("second"), 2, keymap);
        if (next.problem == ::Pattern::Result::NotShown)
            return bad(Script::NotShown);
        if (next.problem == ::Pattern::Result::DifferentSteps)
            return bad(Script::DifferentSteps);
        if (next.problem == ::Pattern::Result::UnclearText)
            return bad(Script::UnclearText, next.first + "\n" + next.second);
        return {};
    }
    case Block::Key:
        once = verbs.value(number("action")) + line("keys");
        break;
    case Block::Click:
        once = (number("action") == 0 ? "click " : verbs.value(number("action"))) + line("button");
        // "down left" would mean the arrow key.
        if (number("action") != 0)
            once.replace(line("button"), "mouse" + line("button"));
        break;
    case Block::Text:
        return typing(text("text"), keymap);
    case Block::Scroll:
        once = "scroll " + line("direction") + " " + QString::number(number("amount"));
        break;
    case Block::Move: {
        if (number("found") == 1)
            return {};
        Script script;
        Step step;
        step.type = Step::MoveTo;
        step.x = number("x");
        step.y = number("y");
        step.waitMs = 1;
        script.steps.push_back(step);
        return script;
    }
    case Block::Wait:
        once = "wait " + QString::number(number("ms"));
        break;
    }
    if ((block.type == Block::Key || block.type == Block::Click) && number("action") == 0) {
        times = number("times");
        gap = number("gap");
    }

    const Script single = Script::parse(once, keymap);
    if (single.problem != Script::None)
        return single;
    Script script;
    for (int i = 0; i < times; ++i) {
        if (i > 0 && gap > 0) {
            Step wait;
            wait.waitMs = gap;
            script.steps.push_back(wait);
        }
        script.steps.insert(script.steps.end(), single.steps.begin(), single.steps.end());
    }
    if (block.type == Block::Wait)
        script.steps.front().randomMs = number("random");
    return script;
}

bool Graph::compile(const QList<Block> &blocks, int start, const Keymap &keymap, Macro *macro) {
    const Block *first = find(blocks, start);
    if (!first || !first->starts())
        return false;
    *macro = Macro();
    macro->mode = Macro::Mode(first->values.value("mode").toInt());
    macro->times = first->values.value("times", 1).toInt();

    // In hold mode the keys stay down, so don't wait for them.
    if (macro->mode != Macro::Hold)
        macro->waitFor = Hotkeys::modifiersIn(first->values.value("keys").toString());
    if (first->type == Block::Typed) {
        macro->waitFor = Macro::Letter;
        // The last letter may have used Shift.
        const auto word = first->values.value("text").toString().toStdU32String();
        if (!word.empty() && keymap.keysFor(word.back()).value(0) == KEY_LEFTSHIFT)
            macro->waitFor |= Macro::Shift;
    }

    // Collect every connected block once. A loop just points back to an earlier index.
    QList<const Block *> reached;
    QHash<int, int> places;
    // Typed words get an extra first step that erases the word.
    const int offset = first->type == Block::Typed && first->values.value("erase").toInt() == 1 ? 1 : 0;
    auto reach = [&](int id) {
        const Block *block = find(blocks, id);
        if (!block || block->starts())
            return -1;
        if (!places.contains(id)) {
            places.insert(id, int(reached.size()) + offset);
            reached << block;
        }
        return places.value(id);
    };
    if (reach(first->next) < 0)
        return false;
    if (offset) {
        Node erase;
        erase.block = start;
        erase.next = offset;
        for (qsizetype i = first->values.value("text").toString().toUcs4().size(); i > 0; --i) {
            const Script script = Script::parse("key backspace", keymap);
            erase.steps.insert(erase.steps.end(), script.steps.begin(), script.steps.end());
        }
        macro->nodes.push_back(erase);
    }
    for (qsizetype i = 0; i < reached.size(); ++i) {
        const Block &block = *reached[i];
        const Script script = compile(block, keymap);
        if (script.problem != Script::None)
            return false;
        Node node;
        node.block = block.id;
        node.steps = script.steps;
        node.values = block.values;
        node.next = reach(block.next);
        node.other = block.branches() ? reach(block.other) : -1;
        switch (block.type) {
        case Block::Text: node.kind = Node::Text; break;
        case Block::Move: node.kind = block.values.value("found").toInt() == 1 ? Node::MoveFound : Node::Steps; break;
        case Block::Color:
        case Block::Words: node.kind = Node::Look; break;
        case Block::Notify: node.kind = Node::Notify; break;
        case Block::Number: node.kind = Node::Number; break;
        case Block::If: node.kind = Node::If; break;
        case Block::Switch: node.kind = Node::Switch; break;
        case Block::Pattern: node.kind = Node::Pattern; break;
        default: break;
        }
        macro->nodes.push_back(node);
    }
    return true;
}
