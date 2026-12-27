#include "screen.h"

#include <QBuffer>
#include <QFile>
#include <QMap>
#include <QProcess>
#include <QProcessEnvironment>

#include <cstdlib>

namespace {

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

QPoint onScreen(const QRect &area, const QSize &image, QPointF at) {
    return {area.x() + int(at.x() * area.width() / image.width()), area.y() + int(at.y() * area.height() / image.height())};
}

} // namespace

QImage Screen::grab(const QRect &area) {
    if (area.isEmpty())
        return {};
    const QString place = QString("%1,%2 %3x%4").arg(area.x()).arg(area.y()).arg(area.width()).arg(area.height());
    return QImage::fromData(run("grim", {"-g", place, "-t", "ppm", "-"}), "PPM").convertToFormat(QImage::Format_RGB32);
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
