#include "hud.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QLockFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtEndian>
#include <array>
#include <bit>
#include <cmath>

namespace hud {
namespace {

constexpr int atlasWidth = 256, atlasHeight = 128;
struct Row {
    int resolution;
    QRect idle, selected;
};
constexpr std::array rows{
    Row{320, {0, 90, 80, 20}, {80, 90, 80, 20}},
    Row{640, {0, 0, 170, 45}, {0, 45, 170, 45}},
};
constexpr QRect ammoCrop{180, 0, 24, 24};

template<class T> void littleEndian(QByteArray &bytes, T value)
{
    char encoded[sizeof(T)];
    qToLittleEndian(value, encoded);
    bytes.append(encoded, sizeof(encoded));
}

QByteArray png(const QImage &image)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, "png");
    if (!writer.write(image))
        throw Error("Could not encode PNG: " + writer.errorString());
    return bytes;
}

void validateTiles(const Tiles &tiles)
{
    if (tiles.idle.size() != rows.back().idle.size() || tiles.selected.size() != rows.back().selected.size() ||
        (!tiles.ammo.isNull() && tiles.ammo.size() != ammoCrop.size()))
        throw Error("Export requires a current idle and selected preview with valid dimensions.");
}

} // namespace

QByteArray encodeSprite(const Tiles &tiles)
{
    validateTiles(tiles);
    QByteArray pixels(atlasWidth * atlasHeight, 0);
    const auto paste = [&](const QImage &image, QRect crop) {
        const auto resized = image.scaled(crop.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
            .convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < crop.height(); ++y) {
            const auto *line = reinterpret_cast<const QRgb *>(resized.constScanLine(y));
            for (int x = 0; x < crop.width(); ++x)
                pixels[(crop.y() + y) * atlasWidth + crop.x() + x] = char(qAlpha(line[x]));
        }
    };
    for (const auto &row : rows) {
        paste(tiles.idle, row.idle);
        paste(tiles.selected, row.selected);
    }
    if (!tiles.ammo.isNull())
        paste(tiles.ammo, ammoCrop);

    QByteArray bytes("IDSP");
    for (const qint32 field : {2, 2, 1}) // Version 2, view-parallel, additive
        littleEndian(bytes, field);
    littleEndian(bytes, std::bit_cast<quint32>(float(std::hypot(atlasWidth, atlasHeight) / 2)));
    for (const qint32 field : {atlasWidth, atlasHeight, 1, 0, 1})
        littleEndian(bytes, field);
    littleEndian<quint16>(bytes, 256);
    for (int i = 0; i < 256; ++i)
        bytes.append(3, char(i));
    for (const qint32 field : {0, -atlasWidth / 2, atlasHeight / 2, atlasWidth, atlasHeight})
        littleEndian(bytes, field);
    bytes.append(pixels);
    return bytes;
}

SpriteCrops decodeSpriteCrops(QByteArrayView bytes, int resolution, bool ammo)
{
    constexpr int headerSize = 42, frameSize = 20;
    const auto int32 = [&](int offset) { return qFromLittleEndian<qint32>(bytes.data() + offset); };
    if (bytes.size() < headerSize || bytes.first(4) != "IDSP" || int32(4) != 2 ||
        int32(12) != 1 || int32(28) != 1)
        throw Error("Expected a single-frame GoldSrc additive sprite.");
    const int colors = qFromLittleEndian<quint16>(bytes.data() + 40);
    const int frame = headerSize + colors * 3;
    const int pixels = frame + frameSize;
    if (colors != 256 || bytes.size() != pixels + atlasWidth * atlasHeight || int32(frame) != 0 ||
        int32(frame + 12) != atlasWidth || int32(frame + 16) != atlasHeight)
        throw Error("The sprite atlas has invalid palette or frame data.");
    const auto decode = [&](QRect crop) {
        QImage image(crop.size(), QImage::Format_ARGB32);
        for (int y = 0; y < crop.height(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < crop.width(); ++x) {
                const int index = uchar(bytes[pixels + (crop.y() + y) * atlasWidth + crop.x() + x]);
                const int color = headerSize + index * 3;
                const int level = qGray(uchar(bytes[color]), uchar(bytes[color + 1]), uchar(bytes[color + 2]));
                row[x] = level ? qRgba(255, 255, 255, level) : 0;
            }
        }
        return image;
    };
    for (const auto &row : rows)
        if (row.resolution == resolution)
            return {decode(row.idle), decode(row.selected), ammo ? decode(ammoCrop) : QImage()};
    throw Error("Choose the 320 or 640 HUD resolution.");
}

namespace {

QByteArray weaponList(const QString &spritePath, bool ammo)
{
    QByteArray text = QByteArray::number(rows.size() * (ammo ? 3 : 2)) + '\n';
    const auto append = [&](const char *key, int resolution, QRect crop) {
        text += QString("%1 %2 %3 %4 %5 %6 %7\n").arg(QString::fromLatin1(key)).arg(resolution).arg(spritePath)
            .arg(crop.x()).arg(crop.y()).arg(crop.width()).arg(crop.height()).toLatin1();
    };
    for (const auto &row : rows) {
        append("weapon", row.resolution, row.idle);
        append("weapon_s", row.resolution, row.selected);
        if (ammo)
            append("ammo", row.resolution, ammoCrop);
    }
    return text;
}

bool validComponent(const QString &component)
{
    static const QRegularExpression name("^[A-Za-z0-9_-]{1,63}$");
    static const QRegularExpression reserved("^(CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9])$",
                                             QRegularExpression::CaseInsensitiveOption);
    return name.match(component).hasMatch() && !reserved.match(component).hasMatch();
}

QFileInfo destination(const QDir &root, const QString &relative)
{
    const auto parts = relative.split('/');
    for (qsizetype i = 0; i < parts.size(); ++i) {
        const auto &part = parts[i];
        if (part.isEmpty() || part == "." || part == ".." || part.contains(':') || part.contains('\\'))
            throw Error("Invalid export path: " + relative);
    }
    auto path = root.absolutePath();
    for (qsizetype i = 0; i < parts.size(); ++i) {
        path = QDir(path).filePath(parts[i]);
        const QFileInfo entry(path);
        const bool last = i + 1 == parts.size();
        if (entry.isSymLink() || entry.isJunction() || (entry.exists() && (last ? !entry.isFile() : !entry.isDir())))
            throw Error("Export path conflicts with " + path);
    }
    return QFileInfo(path);
}

} // namespace

Bundle makeBundle(const Tiles &tiles, const ExportSettings &settings, const QByteArray &encodedSprite)
{
    validateTiles(tiles);
    if (!validComponent(settings.sprite))
        throw Error("Use letters, digits, underscores or hyphens for the sprite name.");
    if (settings.weaponList && (!validComponent(settings.weapon) || settings.weapon.size() > 31))
        throw Error("Use up to 31 letters, digits, underscores or hyphens for the weapon-list name.");
    const auto path = QString(settings.relativePath).trimmed().replace('\\', '/');
    if (!path.isEmpty())
        for (const auto &component : path.split('/'))
            if (!validComponent(component))
                throw Error("Use relative sprite folders with letters, digits, underscores or hyphens.");
    const auto stem = path.isEmpty() ? settings.sprite : path + '/' + settings.sprite;
    if (stem.size() > 63)
        throw Error("The relative sprite path and name must fit in 63 characters.");

    Bundle bundle{{settings.sprite + "_idle.png", png(tiles.idle)},
                  {settings.sprite + "_selected.png", png(tiles.selected)},
                  {"sprites/" + stem + ".spr", encodedSprite.isEmpty() ? encodeSprite(tiles) : encodedSprite}};
    if (!tiles.ammo.isNull())
        bundle.append({settings.sprite + "_ammo.png", png(tiles.ammo)});
    if (settings.weaponList)
        bundle.append({"sprites/" + settings.weapon + ".txt", weaponList(stem, !tiles.ammo.isNull())});
    return bundle;
}

QStringList existingExports(const Bundle &bundle, const QString &directory)
{
    if (directory.trimmed().isEmpty())
        throw Error("Choose an output folder.");
    const QDir root(directory);
    QStringList result;
    for (const auto &file : bundle)
        if (destination(root, file.relativePath).exists())
            result.append(file.relativePath);
    return result;
}

void writeBundle(const Bundle &bundle, const QString &directory, const QStringList &approved)
{
    if (directory.trimmed().isEmpty())
        throw Error("Choose an output folder.");
    const QDir root(directory);
    if (!QDir().mkpath(root.absolutePath()))
        throw Error("Could not create output folder: " + root.absolutePath());
    QLockFile lock(root.filePath(".goldsrc-hud.lock"));
    if (!lock.tryLock(0))
        throw Error("Could not acquire the export lock in " + root.absolutePath());
    const auto existing = existingExports(bundle, directory);
    for (const auto &path : existing)
        if (!approved.contains(path))
            throw Error("Overwrite was not approved for " + path);

    QTemporaryDir stage(root.filePath(".goldsrc-hud-XXXXXX"));
    if (!stage.isValid())
        throw Error("Could not stage the export in " + root.absolutePath());

    struct Entry {
        QString target, staged, backup;
        bool backedUp = false, published = false;
    };
    QList<Entry> entries;
    for (const auto &file : bundle) {
        const auto target = destination(root, file.relativePath);
        if (!QDir().mkpath(target.absolutePath()))
            throw Error("Could not create " + target.absolutePath());
        const auto index = QString::number(entries.size());
        Entry entry{target.absoluteFilePath(), stage.filePath(index + ".new"), stage.filePath(index + ".old")};
        QFile output(entry.staged);
        if (!output.open(QIODevice::WriteOnly) || output.write(file.bytes) != file.bytes.size() || !output.flush())
            throw Error("Could not stage " + file.relativePath + ": " + output.errorString());
        entries.append(std::move(entry));
    }

    try {
        for (qsizetype i = 0; i < entries.size(); ++i) {
            auto &entry = entries[i];
            const auto &relative = bundle[i].relativePath;
            if (destination(root, relative).exists()) {
                if (!approved.contains(relative))
                    throw Error("Overwrite was not approved for " + relative);
                if (!QFile::rename(entry.target, entry.backup))
                    throw Error("Could not back up " + relative);
                entry.backedUp = true;
            }
            if (!QFile::rename(entry.staged, entry.target))
                throw Error("Could not publish " + relative);
            entry.published = true;
        }
    } catch (...) {
        bool recovered = true;
        for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
            if (it->published && !QFile::remove(it->target))
                recovered = false;
            if (it->backedUp && !QFile::rename(it->backup, it->target))
                recovered = false;
        }
        if (!recovered) {
            stage.setAutoRemove(false);
            throw Error("Could not restore the previous export. Backups are in " + stage.path());
        }
        throw;
    }
}

} // namespace hud
