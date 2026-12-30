#include "screen.h"

#include <atomic>
#include <QBuffer>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusUnixFileDescriptor>
#include <QEventLoop>
#include <QFile>
#include <QGuiApplication>
#include <QMap>
#include <QProcess>
#include <QProcessEnvironment>
#include <QScreen>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUuid>

#include <chrono>
#include <cstdlib>

#include <fcntl.h>
#include <unistd.h>

namespace {

std::atomic<bool> portalRefused{false};
// When the portal got a question it hasn't answered yet, or 0.
std::atomic<qint64> askedPortal{0};

QByteArray run(const QString &program, const QStringList &arguments, const QByteArray &input = {}) {
    QProcess process;
    // tesseract is faster with one thread on small images.
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert("OMP_THREAD_LIMIT", "1");
    process.setProcessEnvironment(environment);
    process.start(program, arguments);
    if (!process.waitForStarted(1000))
        return {};
    process.write(input);
    process.closeWriteChannel();
    if (!process.waitForFinished(5000)) {
        process.kill();
        process.waitForFinished(500);
        return {};
    }
    return process.readAllStandardOutput();
}

// KWin sends the pixels through a pipe. It only does this for apps that ask for it in their desktop
// file.
QImage fromKWin(const QRect &area) {
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) != 0)
        return {};
    auto call = QDBusMessage::createMethodCall("org.kde.KWin", "/org/kde/KWin/ScreenShot2", "org.kde.KWin.ScreenShot2", "CaptureArea");
    call << area.x() << area.y() << uint(area.width()) << uint(area.height()) << QVariantMap{{"native-resolution", true}}
         << QVariant::fromValue(QDBusUnixFileDescriptor(ends[1]));
    close(ends[1]);
    const QDBusMessage answer = QDBusConnection::sessionBus().call(call, QDBus::Block, 3000);
    call = {};
    QImage image;
    if (answer.type() == QDBusMessage::ReplyMessage) {
        const auto about = qdbus_cast<QVariantMap>(answer.arguments().value(0));
        const int stride = about.value("stride").toInt(), height = about.value("height").toInt();
        QByteArray pixels;
        char buffer[65536];
        for (ssize_t n; pixels.size() < qsizetype(stride) * height && (n = read(ends[0], buffer, sizeof buffer)) > 0;)
            pixels.append(buffer, n);
        if (stride > 0 && pixels.size() == qsizetype(stride) * height)
            image = QImage(reinterpret_cast<const uchar *>(pixels.constData()), about.value("width").toInt(), height, stride,
                           QImage::Format(about.value("format").toInt())).convertToFormat(QImage::Format_RGB32);
    }
    close(ends[0]);
    return image;
}

QPoint onScreen(const QRect &area, const QSize &image, QPointF at) {
    return {area.x() + int(at.x() * area.width() / image.width()), area.y() + int(at.y() * area.height() / image.height())};
}

} // namespace

QImage Screen::grab(const QRect &area) {
    if (area.isEmpty())
        return {};
    if (!qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE")) {
        if (qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper().contains("KDE"))
            return fromKWin(area);
        const QRect all = desktop();
        const QImage image = fromPortal(3000);
        const double scale = double(image.width()) / qMax(1, all.width());
        const QRectF part((area.x() - all.x()) * scale, (area.y() - all.y()) * scale, area.width() * scale, area.height() * scale);
        return image.isNull() ? image : image.copy(part.toAlignedRect());
    }
    const QString place = QString("%1,%2 %3x%4").arg(area.x()).arg(area.y()).arg(area.width()).arg(area.height());
    return QImage::fromData(run("grim", {"-g", place, "-t", "ppm", "-"}), "PPM").convertToFormat(QImage::Format_RGB32);
}

QRect Screen::desktop() {
    const QScreen *screen = QGuiApplication::primaryScreen();
    return screen ? screen->virtualGeometry() : QRect();
}

bool Screen::refused() { return portalRefused; }

bool Screen::asks() {
    return !qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE") && !qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper().contains("KDE");
}

QImage Screen::everything() {
    if (asks())
        return fromPortal(60000); // time to answer the question GNOME asks the first time
    return grab(desktop());
}

QImage Screen::fromPortal(int timeout) {
    using Clock = std::chrono::steady_clock;
    const auto until = Clock::now() + std::chrono::milliseconds(timeout);
    const bool main = QThread::currentThread() == qApp->thread();
    auto waitFor = [&](auto done) {
        while (!done()) {
            if (Clock::now() >= until)
                return false;
            if (main) {
                // Keeps the window alive.
                QEventLoop loop;
                QTimer::singleShot(15, &loop, &QEventLoop::quit);
                loop.exec();
            } else {
                QThread::msleep(5);
            }
        }
        return true;
    };
    // One question at a time, or GNOME stacks them on top of each other. After a minute without an
    // answer we may ask again.
    auto free = [] {
        const qint64 now = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
        qint64 since = askedPortal;
        return (since == 0 || now - since > 60000) && askedPortal.compare_exchange_strong(since, now);
    };
    if (!waitFor(free))
        return {};
    // Lives on the main thread until the answer comes, also when we stop waiting for it.
    auto *answer = new PortalAnswer;
    answer->moveToThread(qApp->thread());
    auto bus = QDBusConnection::sessionBus();
    const QString token = "kvikk" + QUuid::createUuid().toString(QUuid::Id128);
    const QString path = "/org/freedesktop/portal/desktop/request/" + bus.baseService().mid(1).replace('.', '_') + "/" + token;
    // Listen first, because the answer can come before the call returns.
    bus.connect("org.freedesktop.portal.Desktop", path, "org.freedesktop.portal.Request", "Response", answer, SLOT(response(uint,QVariantMap)));
    auto call = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                               "org.freedesktop.portal.Screenshot", "Screenshot");
    call << QString() << QVariantMap{{"handle_token", token}, {"interactive", false}};
    if (!bus.send(call)) {
        askedPortal = 0;
        answer->deleteLater();
        return {};
    }
    waitFor([&] { return answer->arrived(); });
    // The portal saves a file every time, so remove it again.
    const QString file = answer->take();
    if (file.isEmpty())
        return {};
    const QImage image = QImage(file).convertToFormat(QImage::Format_RGB32);
    QFile::remove(file);
    return image;
}

bool PortalAnswer::arrived() {
    std::lock_guard lock(m_mutex);
    return m_arrived;
}

QString PortalAnswer::take() {
    std::lock_guard lock(m_mutex);
    m_left = true;
    if (m_arrived)
        deleteLater();
    return m_file;
}

void PortalAnswer::response(uint result, const QVariantMap &results) {
    askedPortal = 0;
    portalRefused = result != 0;
    std::lock_guard lock(m_mutex);
    m_arrived = true;
    if (result == 0)
        m_file = QUrl(results.value("uri").toString()).toLocalFile();
    if (!m_left)
        return;
    // Too late, nobody needs the picture anymore.
    if (!m_file.isEmpty())
        QFile::remove(m_file);
    deleteLater();
}

std::optional<QPointF> Screen::colorIn(const QImage &image, const QColor &color, int tolerance) {
    const int red = color.red(), green = color.green(), blue = color.blue();
    auto matches = [&](QRgb pixel) {
        return std::abs(qRed(pixel) - red) <= tolerance && std::abs(qGreen(pixel) - green) <= tolerance
               && std::abs(qBlue(pixel) - blue) <= tolerance;
    };
    double sumX = 0, sumY = 0, count = 0;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            if (matches(line[x])) {
                sumX += x;
                sumY += y;
                ++count;
            }
    }
    if (count == 0)
        return {};
    // The middle can be outside the shape, like in a ring, so use the closest match.
    QPointF best;
    double nearest = -1;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const double dx = x - sumX / count, dy = y - sumY / count, distance = dx * dx + dy * dy;
            if (matches(line[x]) && (nearest < 0 || distance < nearest)) {
                nearest = distance;
                best = QPointF(x + 0.5, y + 0.5);
            }
        }
    }
    return best;
}

std::optional<QPointF> Screen::textIn(const QByteArray &table, const QString &text) {
    struct Word { qsizetype from, to; QRectF box; };
    struct Line { QString text; QList<Word> words; };
    QMap<QString, Line> lines;
    for (const QByteArray &row : table.split('\n')) {
        // Columns: level page block paragraph line word left top width height confidence text
        const QList<QByteArray> cells = row.split('\t');
        if (cells.size() < 12 || cells[0] != "5")
            continue;
        const QString word = QString::fromUtf8(cells[11]).trimmed();
        if (word.isEmpty())
            continue;
        Line &line = lines[QString::fromLatin1(cells[2] + '.' + cells[3] + '.' + cells[4])];
        if (!line.text.isEmpty())
            line.text += ' ';
        const qsizetype from = line.text.size();
        line.text += word;
        line.words << Word{from, line.text.size(), QRectF(cells[6].toDouble(), cells[7].toDouble(), cells[8].toDouble(), cells[9].toDouble())};
    }
    const QString wanted = text.simplified();
    for (const Line &line : std::as_const(lines)) {
        const qsizetype at = wanted.isEmpty() ? -1 : line.text.indexOf(wanted, 0, Qt::CaseInsensitive);
        if (at < 0)
            continue;
        QRectF box;
        for (const Word &word : line.words)
            if (word.to > at && word.from < at + wanted.size())
                box |= word.box;
        return box.center();
    }
    return {};
}

std::optional<QPoint> Screen::findColor(const QRect &area, const QColor &color, int tolerance) {
    const QImage image = grab(area);
    const auto at = colorIn(image, color, tolerance);
    return at ? std::optional(onScreen(area, image.size(), *at)) : std::nullopt;
}

std::optional<QPoint> Screen::findText(const QRect &area, const QString &text) {
    QImage image = grab(area);
    if (image.isNull())
        return {};
    // tesseract works better with bigger text.
    image = image.convertToFormat(QImage::Format_Grayscale8).scaled(image.size() * 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG", 100);
    QString languages = "eng";
    if (QFile::exists("/usr/share/tessdata/nor.traineddata"))
        languages += "+nor";
    const auto at = textIn(run("tesseract", {"stdin", "stdout", "-l", languages, "--psm", "11", "tsv"}, png), text);
    return at ? std::optional(onScreen(area, image.size(), *at)) : std::nullopt;
}
