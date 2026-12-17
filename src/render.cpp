#include "studio.h"

#include <QFont>
#include <QPainter>
#include <QRegularExpression>
#include <QSettings>
#include <algorithm>
#include <limits>
#include <numbers>
#include <utility>

namespace hud {
namespace {

constexpr QSize panelSize{170, 45};
constexpr QSize ammoSize{24, 24};
constexpr int panelLabelMargin = 8;
constexpr int panelLabelTop = 33;
constexpr int labelGlyphHeight = 8;
constexpr int panelArtworkRight = 164;
constexpr int panelArtworkTop = 3;
constexpr QSize panelArtworkLimit{156, 36};
constexpr int letteringBackground = 49;

struct Sample {
    Vec position, normal;
    int u, v;
};

struct Triangle {
    const Texture *texture;
    std::array<Sample, 3> corners;
};

QList<QRegularExpression> filters(const QStringList &patterns)
{
    QList<QRegularExpression> result;
    for (const auto &pattern : patterns)
        result.append(QRegularExpression(QRegularExpression::wildcardToRegularExpression(
            pattern, QRegularExpression::NonPathWildcardConversion), QRegularExpression::CaseInsensitiveOption));
    return result;
}

bool matches(const QList<QRegularExpression> &patterns, const QString &name)
{
    return std::ranges::any_of(patterns, [&](const auto &pattern) { return pattern.match(name).hasMatch(); });
}

QList<Triangle> visibleTriangles(const Model &model, const Settings &settings)
{
    if (settings.skin < 0 || settings.skin >= model.info.skins || settings.body < 0)
        throw Error("Skin or body value is out of range.");
    const auto validId = [](int id, qsizetype count) { return id >= 0 && id < count; };
    for (auto it = settings.variants.cbegin(); it != settings.variants.cend(); ++it)
        if (!validId(it.key(), model.body.size()) || !validId(it.value(), model.body[it.key()].size()))
            throw Error("Body group choice is out of range.");
    for (const int id : settings.hiddenParts)
        if (!validId(id, model.body.size()))
            throw Error("Hidden body part index is out of range.");
    for (const int id : settings.hiddenTextures)
        if (!validId(id, model.textures.size()))
            throw Error("Hidden texture index is out of range.");

    const auto poses = model.pose(settings.sequence, settings.frame);
    const auto &skin = model.skins[settings.skin];
    const auto [scaleX, scaleY, scaleZ] = settings.axisScale;
    const bool scaleNormals = scaleX != scaleY || scaleY != scaleZ;
    const auto omitParts = filters(settings.omitParts), omitTextures = filters(settings.omitTextures);
    QList<Triangle> result;
    for (qsizetype part = 0; part < model.body.size(); ++part) {
        const auto &description = model.info.parts[part];
        if (settings.hiddenParts.contains(int(part)) || matches(omitParts, description.name))
            continue;
        const auto choice = settings.variants.value(int(part), settings.body / description.base % int(description.variants.size()));
        const auto &geometry = model.body[part][choice];
        QList<Vec> positions, normals;
        for (const auto &vertex : geometry.vertices)
            positions.append(poses[vertex.bone].rotate(vertex.vector) + poses[vertex.bone].position);
        for (const auto &normal : geometry.normals) {
            auto direction = poses[normal.bone].rotate(normal.vector);
            if (scaleNormals) {
                direction = {direction.x / scaleX, direction.y / scaleY, direction.z / scaleZ};
                const double length = std::sqrt(direction.dot(direction));
                if (length > 0)
                    direction = direction * (1.0 / length);
            }
            normals.append(direction);
        }
        for (const auto &mesh : geometry.meshes) {
            const int texture = skin[mesh.skinRef];
            if (settings.hiddenTextures.contains(texture) || matches(omitTextures, model.info.textures[texture]))
                continue;
            for (const auto &corners : mesh.triangles) {
                Triangle triangle{&model.textures[texture], {}};
                for (int i = 0; i < 3; ++i) {
                    const auto corner = corners[i];
                    triangle.corners[i] = {positions[corner.vertex], normals[corner.normal], corner.u, corner.v};
                }
                result.append(triangle);
            }
        }
    }
    if (result.isEmpty())
        throw Error("No visible mesh. Enable another body part or texture.");
    return result;
}

double radians(double degrees) { return degrees * std::numbers::pi / 180; }
double degrees(double radians) { return radians * 180 / std::numbers::pi; }

double autoYaw(const QList<Vec> &points)
{
    Vec center{};
    for (const auto point : points)
        center = center + point;
    center = center * (1.0 / points.size());
    double xx = 0, yy = 0, xy = 0;
    for (const auto point : points) {
        const auto delta = point - center;
        xx += delta.x * delta.x;
        yy += delta.y * delta.y;
        xy += delta.x * delta.y;
    }
    if (std::hypot(xx - yy, 2 * xy) <= (xx + yy) * 0.1)
        return 55;
    return 90 + degrees(std::atan2(2 * xy, xx - yy)) / 2;
}

Vec upVector(double yaw, double pitch)
{
    return {-std::cos(yaw) * std::sin(pitch), -std::sin(yaw) * std::sin(pitch), std::cos(pitch)};
}

double autoPitch(const QList<Vec> &points, double yaw)
{
    double best = -1;
    int chosen = 15;
    for (const int angle : {15, 0, -15, 32, -32, 52, -52, 72, -72}) {
        const auto up = upVector(yaw, radians(angle));
        double low = std::numeric_limits<double>::infinity(), high = -low;
        for (const auto point : points) {
            const double height = point.dot(up);
            low = std::min(low, height);
            high = std::max(high, height);
        }
        const double score = (high - low) * (1 - std::abs(angle - 15) / 360.0);
        if (score > best) {
            chosen = angle;
            best = score;
        }
    }
    return chosen;
}

QImage grayscale(QSize size)
{
    QImage image(size, QImage::Format_Grayscale8);
    image.fill(0);
    return image;
}

QRect bounds(const QImage &image)
{
    QRect rect;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (image.constScanLine(y)[x])
                rect |= QRect(x, y, 1, 1);
    return rect;
}

void paste(QImage &target, const QImage &source, QPoint at, double gain = 1)
{
    const auto area = target.rect().intersected(QRect(at, source.size()));
    for (int y = area.top(); y <= area.bottom(); ++y) {
        auto *destination = target.scanLine(y);
        const auto *sample = source.constScanLine(y - at.y());
        for (int x = area.left(); x <= area.right(); ++x)
            destination[x] = uchar(std::max<int>(destination[x], std::min(255, qRound(sample[x - at.x()] * gain))));
    }
}

QImage resizeArtwork(const QImage &icon, double multiplier, QSize limit, bool *limited = nullptr)
{
    const auto target = QSizeF(icon.size()) * multiplier;
    const double fit = std::min({1.0, limit.width() / target.width(), limit.height() / target.height()});
    if (limited)
        *limited = fit < 1.0;
    const auto fitted = (target * fit).toSize().expandedTo(QSize(1, 1));
    return icon.scaled(fitted, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
        .convertToFormat(QImage::Format_Grayscale8);
}

QImage blurGlow(const QImage &mask, QPoint axis)
{
    constexpr std::array weights{3, 7, 13, 21, 29, 32, 29, 21, 13, 7, 3};
    constexpr int radius = int(weights.size() / 2), sum = 178;
    auto glow = grayscale(mask.size());
    for (int y = 0; y < glow.height(); ++y) {
        auto *row = glow.scanLine(y);
        for (int x = 0; x < glow.width(); ++x) {
            int value = 0;
            for (int offset = -radius; offset <= radius; ++offset) {
                const auto sample = QPoint(x, y) + offset * axis;
                if (mask.rect().contains(sample))
                    value += weights[offset + radius] * mask.constScanLine(sample.y())[sample.x()];
            }
            row[x] = uchar((value + sum / 2) / sum);
        }
    }
    return glow;
}

int wrapped(double value, int modulus)
{
    const int index = int(std::floor(value)) % modulus;
    return index < 0 ? index + modulus : index;
}

void rasterizeTriangle(QImage &canvas, std::vector<double> &depths, const Triangle &triangle,
                       const std::array<Vec, 3> &screen, Vec light)
{
    const auto [a, b, c] = screen;
    const double edgeX = b.y - c.y, edgeY = c.x - b.x;
    const double otherX = c.y - a.y, otherY = a.x - c.x;
    const double area = edgeX * (a.x - c.x) + edgeY * (a.y - c.y);
    if (std::abs(area) < 1e-9)
        return;
    const int width = canvas.width(), height = canvas.height();
    const int left = std::max(0, int(std::floor(std::min({a.x, b.x, c.x}))));
    const int right = std::min(width - 1, int(std::floor(std::max({a.x, b.x, c.x}))));
    const int top = std::max(0, int(std::floor(std::min({a.y, b.y, c.y}))));
    const int bottom = std::min(height - 1, int(std::floor(std::max({a.y, b.y, c.y}))));
    const auto &texture = *triangle.texture;
    const auto &[sa, sb, sc] = triangle.corners;
    const auto lighting = [&](Vec normal) {
        constexpr int fullbright = 0x0004;
        return texture.flags & fullbright ? 1.0 : 0.72 + 0.36 * std::clamp(normal.dot(light), 0.0, 1.0);
    };
    const double shadeA = lighting(sa.normal), shadeB = lighting(sb.normal), shadeC = lighting(sc.normal);
    for (int y = top; y <= bottom; ++y) {
        auto *row = canvas.scanLine(y);
        for (int x = left; x <= right; ++x) {
            const double dx = x + 0.5 - c.x, dy = y + 0.5 - c.y;
            const double p = (edgeX * dx + edgeY * dy) / area;
            const double q = (otherX * dx + otherY * dy) / area;
            const double r = 1 - p - q;
            if (std::min({p, q, r}) < -1e-10)
                continue;
            const double depth = p * a.z + q * b.z + r * c.z;
            auto &previous = depths[y * width + x];
            if (depth <= previous)
                continue;
            const int u = wrapped(p * sa.u + q * sb.u + r * sc.u, texture.width);
            const int v = wrapped(p * sa.v + q * sb.v + r * sc.v, texture.height);
            const int index = uchar(texture.pixels.constData()[qint64(v) * texture.width + u]);
            constexpr int masked = 0x0040;
            if (index == 255 && (texture.flags & masked))
                continue;
            row[x] = uchar(std::min(255, qRound(texture.shades[index] * (p * shadeA + q * shadeB + r * shadeC))));
            previous = depth;
        }
    }
}

struct ModelArtwork {
    QImage image;
    QSizeF referenceSize;
    double rasterRatio;
};

struct ProjectedBounds {
    double left, top, right, bottom;

    double width() const { return right - left; }
    double height() const { return bottom - top; }
    double fit(QSize size) const
    {
        return std::min((size.width() - 6) / std::max(width(), 1e-8),
                        (size.height() - 6) / std::max(height(), 1e-8));
    }
};

ModelArtwork modelIcon(const Model &model, const Settings &settings, QSize size, double &usedYaw, double &usedPitch)
{
    const auto triangles = visibleTriangles(model, settings);
    QList<Vec> points;
    points.reserve(triangles.size() * 3);
    for (const auto &triangle : triangles)
        for (const auto &corner : triangle.corners)
            points.append(corner.position);
    const auto order = [](Vec a, Vec b) { return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z); };
    std::sort(points.begin(), points.end(), order);
    points.erase(std::unique(points.begin(), points.end(),
                              [](Vec a, Vec b) { return a.x == b.x && a.y == b.y && a.z == b.z; }), points.end());
    usedYaw = settings.yaw ? *settings.yaw : autoYaw(points);
    const double yaw = radians(usedYaw);
    usedPitch = settings.pitch ? *settings.pitch : autoPitch(points, yaw);
    const double pitch = radians(usedPitch), roll = radians(settings.roll);
    const Vec right{-std::sin(yaw), std::cos(yaw), 0};
    const Vec up = upVector(yaw, pitch);
    const Vec toward{std::cos(yaw) * std::cos(pitch), std::sin(yaw) * std::cos(pitch), std::sin(pitch)};
    const double cr = std::cos(roll), sr = std::sin(roll);
    const auto [axisX, axisY, axisZ] = settings.axisScale;
    const Vec axis{axisX / 100.0, axisY / 100.0, axisZ / 100.0};
    const auto projectUnscaled = [&](Vec point) {
        const double x = point.dot(right), y = -point.dot(up);
        return Vec{x * cr - y * sr, x * sr + y * cr, point.dot(toward)};
    };
    const auto project = [&](Vec point) {
        return projectUnscaled({point.x * axis.x, point.y * axis.y, point.z * axis.z});
    };
    const double inf = std::numeric_limits<double>::infinity();
    const auto projectedBounds = [&](const auto &projection) {
        ProjectedBounds box{inf, inf, -inf, -inf};
        for (const auto point : points) {
            const auto p = projection(point);
            box.left = std::min(box.left, p.x);
            box.top = std::min(box.top, p.y);
            box.right = std::max(box.right, p.x);
            box.bottom = std::max(box.bottom, p.y);
        }
        return box;
    };
    const auto box = projectedBounds(project);
    if (std::max(box.width(), box.height()) <= 1e-8)
        throw Error("The visible mesh has no size from this angle.");
    const bool axesChanged = settings.axisScale != std::array{100, 100, 100};
    auto referenceBox = axesChanged ? projectedBounds(projectUnscaled) : box;
    if (std::max(referenceBox.width(), referenceBox.height()) <= 1e-8)
        referenceBox = box;
    // Keep the unscaled camera magnification. A second auto-fit would undo the axes sliders.
    const double referenceScale = referenceBox.fit(size * 3);
    const auto rasterLimit = panelSize * (100.0 / std::min(settings.artworkSize, 100));
    const double scale = std::min(referenceScale, box.fit(rasterLimit * 3));
    const auto canvasSize = size.expandedTo({
        int(std::ceil(box.width() * scale / 3 - 1e-8)) + 2,
        int(std::ceil(box.height() * scale / 3 - 1e-8)) + 2
    });
    auto canvas = grayscale(canvasSize * 3);
    const int width = canvas.width(), height = canvas.height();
    const Vec light = toward * 0.7 + up * 0.5 - right * 0.3;
    std::vector<double> depths(width * height, -inf);
    for (const auto &triangle : triangles) {
        std::array<Vec, 3> screen;
        for (int i = 0; i < 3; ++i) {
            const auto p = project(triangle.corners[i].position);
            screen[i] = {width / 2.0 + (p.x - (box.left + box.right) / 2) * scale,
                         height / 2.0 + (p.y - (box.top + box.bottom) / 2) * scale, p.z};
        }
        rasterizeTriangle(canvas, depths, triangle, screen, light);
    }
    std::array<int, 256> histogram{};
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            ++histogram[canvas.constScanLine(y)[x]];
    const int covered = width * height - histogram[0];
    if (!covered)
        throw Error("No triangles are visible. Try another angle or include more meshes.");
    int reference = 1, accumulated = histogram[1];
    while (accumulated < covered * 0.85)
        accumulated += histogram[++reference];
    const double gain = std::max(1.0, 183.0 / reference);
    if (gain > 1)
        for (int y = 0; y < height; ++y) {
            auto *row = canvas.scanLine(y);
            for (int x = 0; x < width; ++x)
                row[x] = uchar(std::min(255, qRound(row[x] * gain)));
        }
    auto icon = canvas.scaled(canvasSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
        .convertToFormat(QImage::Format_Grayscale8);
    if (settings.mirror)
        icon = icon.mirrored(true, false);
    icon = icon.copy(bounds(icon));
    const QSizeF referenceSize = axesChanged
        ? QSizeF(referenceBox.width() * referenceScale / 3, referenceBox.height() * referenceScale / 3)
            .expandedTo(QSizeF(1, 1))
        : QSizeF(icon.size());
    return {std::move(icon), referenceSize, scale / referenceScale};
}

QString stockDirectory(const QString &requested)
{
    const auto find = [](const QString &candidate) -> QString {
        const QDir root(candidate);
        for (const auto &path : {root.filePath("sprites"), root.filePath("cstrike/sprites"), root.absolutePath()}) {
            const QDir sprites(path);
            if (QFileInfo(sprites.filePath("640hud4.spr")).isFile() || QFileInfo(sprites.filePath("640hud7.spr")).isFile())
                return sprites.absolutePath();
        }
        return {};
    };
    if (!requested.trimmed().isEmpty()) {
        const auto result = find(requested.trimmed());
        if (result.isEmpty())
            throw Error("The selected Counter-Strike folder is missing its stock 640hud sprites.");
        return result;
    }
    QStringList roots;
#ifdef Q_OS_WIN
    QSettings steam("HKEY_CURRENT_USER\\Software\\Valve\\Steam", QSettings::NativeFormat);
    roots.append(steam.value("SteamPath").toString());
    for (const auto *variable : {"ProgramFiles(x86)", "ProgramFiles"})
        if (const auto folder = qEnvironmentVariable(variable); !folder.isEmpty())
            roots.append(QDir(folder).filePath("Steam"));
#endif
    roots.append(QDir::home().filePath(".local/share/Steam"));
    roots.append(QDir::home().filePath("Library/Application Support/Steam"));
    QStringList libraries = roots;
    const QRegularExpression pathPattern(R"re("path"\s+"([^"]+)")re");
    for (const auto &root : std::as_const(roots)) {
        if (root.isEmpty())
            continue;
        QFile folders(QDir(root).filePath("steamapps/libraryfolders.vdf"));
        if (!folders.open(QIODevice::ReadOnly))
            continue;
        const auto content = QString::fromUtf8(folders.read(1024 * 1024));
        auto paths = pathPattern.globalMatch(content);
        while (paths.hasNext())
            libraries.append(paths.next().captured(1).replace("\\\\", "\\"));
    }
    for (const auto &root : std::as_const(libraries)) {
        if (!root.isEmpty())
            if (const auto result = find(QDir(root).filePath("steamapps/common/Half-Life")); !result.isEmpty())
                return result;
    }
    return {};
}

QImage readSprite(const QString &path, std::optional<QRect> crop = {})
{
    const Bytes bytes(path, 42, "IDSP", 2);
    const int entries = bytes.u16(40);
    if (entries <= 0 || entries > 256 || bytes.i32(28) <= 0)
        bytes.fail("invalid stock sprite palette or frame count");
    bytes.check(42, entries, 3, "stock sprite palette");
    const int frame = 42 + entries * 3;
    bytes.check(frame, 1, 20, "stock sprite frame");
    const int width = bytes.i32(frame + 12), height = bytes.i32(frame + 16);
    if (bytes.i32(frame) != 0 || width <= 0 || height <= 0 || width > 4096 || height > 4096)
        bytes.fail("invalid stock sprite frame");
    bytes.check(frame + 20, qint64(width) * height, 1, "stock sprite pixels");
    const QRect frameRect(0, 0, width, height);
    const auto area = crop.value_or(frameRect);
    if (area.isEmpty() || !frameRect.contains(area))
        bytes.fail("crop lies outside the stock sprite frame");
    auto image = grayscale(area.size());
    for (int y = 0; y < area.height(); ++y) {
        auto *row = image.scanLine(y);
        for (int x = 0; x < area.width(); ++x) {
            const int index = bytes.u8(frame + 20 + (area.y() + y) * width + area.x() + x);
            if (index >= entries)
                bytes.fail("stock sprite pixel references a missing palette entry");
            if (bytes.i32(12) == 3 && index == 255)
                continue;
            const int color = 42 + index * 3;
            row[x] = uchar(qRound(0.299 * bytes.u8(color) + 0.587 * bytes.u8(color + 1) + 0.114 * bytes.u8(color + 2)));
        }
    }
    return image;
}

struct StockAmmo {
    const char *id, *name, *weapon, *models;
};

// Read each shared ammo icon through an original CS weapon descriptor.
constexpr StockAmmo stockAmmo[]{
    {"9mm", "9 mm · Glock / MP5", "glock18", "glock18 glock elite mp5navy mp5 tmp"},
    {"45acp", ".45 ACP · USP / UMP45", "usp", "usp ump45 mac10"},
    {"50ae", ".50 AE · Desert Eagle", "deagle", "deagle deserteagle"},
    {"357sig", ".357 SIG · P228", "p228", "p228"},
    {"57mm", "5.7 mm · Five-SeveN / P90", "fiveseven", "fiveseven p90"},
    {"556", "5.56 mm · M4A1 / AUG", "m4a1", "m4a1 m4 aug famas galil m249 sg550 sg552"},
    {"762", "7.62 mm · AK-47 / Scout", "ak47", "ak47 scout g3sg1"},
    {"338", ".338 Lapua · AWP", "awp", "awp"},
    {"buckshot", "Buckshot · M3 / XM1014", "m3", "m3 xm1014"},
};

const StockAmmo *findAmmo(const QString &source, const QString &modelPath)
{
    if (source == "model")
        return nullptr;
    if (source != "auto") {
        for (const auto &type : stockAmmo)
            if (source == QLatin1StringView(type.id))
                return &type;
        throw Error("Unknown ammo source: " + source);
    }

    const auto parts = defaultsFor(modelPath).sprite.split('_');
    const StockAmmo *match = nullptr;
    qsizetype matchLength = 0;
    for (const auto &type : stockAmmo) {
        const auto aliases = QString::fromLatin1(type.models).split(' ');
        for (const auto &alias : aliases)
            for (const auto &part : parts)
                if (alias.size() > matchLength && (part == alias || (alias.size() >= 3 && part.startsWith(alias)))) {
                    match = &type;
                    matchLength = alias.size();
                }
    }
    return match;
}

QImage stockAmmoIcon(const QString &sprites, const StockAmmo &type)
{
    const QDir directory(sprites);
    const auto descriptor = QString("weapon_%1.txt").arg(QString::fromLatin1(type.weapon));
    QFile file(directory.filePath(descriptor));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024)
        throw Error("Could not read stock ammo from " + descriptor + '.');
    static const QRegularExpression relativeSprite("^[A-Za-z0-9_-]+(?:/[A-Za-z0-9_-]+)*$");
    QRect crop;
    QString atlas;
    for (const auto &line : file.readAll().split('\n')) {
        const auto columns = line.mid(0, line.indexOf("//")).simplified().split(' ');
        if (columns.size() != 7 || columns[0] != "ammo" || (columns[1] != "640" && columns[1] != "320"))
            continue;
        const auto reference = QString::fromLatin1(columns[2]);
        if (!relativeSprite.match(reference).hasMatch())
            throw Error("Invalid stock sprite path in " + descriptor + '.');
        std::array<int, 4> rect;
        for (int i = 0; i < 4; ++i) {
            bool ok = false;
            rect[i] = columns[i + 3].toInt(&ok);
            if (!ok || rect[i] < 0 || rect[i] > 4096)
                throw Error("Invalid stock ammo crop in " + descriptor + '.');
        }
        crop = {rect[0], rect[1], rect[2], rect[3]};
        atlas = reference;
        if (columns[1] == "640")
            break;
    }
    if (atlas.isEmpty())
        throw Error("No stock ammo entry was found in " + descriptor + '.');
    const auto icon = readSprite(directory.filePath(atlas + ".spr"), crop);
    if (bounds(icon).isEmpty())
        throw Error("The stock ammo icon in " + descriptor + " is empty.");
    return icon;
}

QImage shear(const QImage &image, double slant)
{
    const int padding = qRound((image.height() - 1) * std::abs(slant));
    auto result = grayscale({image.width() + padding, image.height()});
    for (int y = 0; y < image.height(); ++y) {
        const int shift = qRound((image.height() - 1 - y) * slant) + (slant < 0 ? padding : 0);
        std::copy_n(image.constScanLine(y), image.width(), result.scanLine(y) + shift);
    }
    return result;
}

QImage balanceGlyphRows(QImage glyph)
{
    int peak = letteringBackground;
    for (int y = 0; y < glyph.height(); ++y) {
        const auto *row = glyph.constScanLine(y);
        peak = std::max<int>(peak, *std::max_element(row, row + glyph.width()));
    }
    const double minimumRange = std::max(1.0, (peak - letteringBackground) / 3.0);
    for (int y = 0; y < glyph.height(); ++y) {
        auto *row = glyph.scanLine(y);
        const int rowPeak = *std::max_element(row, row + glyph.width());
        const double range = std::max(minimumRange, double(rowPeak - letteringBackground));
        for (int x = 0; x < glyph.width(); ++x) {
            const double coverage = std::max(0, row[x] - letteringBackground) / range;
            row[x] = uchar(qRound(255 * std::sqrt(coverage)));
        }
    }
    return glyph;
}

struct LabelSource {
    const char *word;
    int atlas;
    QRect rect;
    int threshold;
    double slant;
};

// Crop only the lettering from the installed Counter-Strike HUD atlases.
constexpr LabelSource sources[]{
    {"SECONDARY", 4, {6, 123, 85, 8}, 120, 0.15},
    {"PRIMARY", 5, {8, 35, 64, 8}, 120, 0.15},
    {"C4", 4, {9, 33, 23, 8}, 100, 0.15},
    {"HE GRENADE", 6, {8, 77, 90, 9}, 100, 0.15},
    {"FLASHBANG", 6, {9, 123, 81, 8}, 100, 0.15},
    {"SG GRENADE", 6, {9, 168, 87, 8}, 100, 0.15},
    {"MELEE", 11, {9, 167, 49, 8}, 120, 0.15},
    {"MOLOTOV", 18, {11, 34, 62, 8}, 120, 0.15},
    {"FLARE", 20, {6, 27, 48, 11}, 100, 0.15},
    {"LAW GRENADE", 20, {5, 167, 96, 10}, 100, 0.25},
    {"GAS MASK", 20, {4, 213, 70, 8}, 120, 0.15},
};

struct Glyph {
    QImage bitmap;
    int advance;
};

Glyph stockGlyph(const QImage &straight, QRect span, double slant)
{
    // Deskew only for finding column breaks. Put each row back in its original slant.
    const auto mask = balanceGlyphRows(straight.copy(span));
    const int padding = qRound((straight.height() - 1) * slant);
    auto bitmap = grayscale({span.width() + padding, span.height()});
    for (int y = 0; y < bitmap.height(); ++y) {
        const int shift = -qRound((straight.height() - 1 - span.y() - y) * -slant);
        std::copy_n(mask.constScanLine(y), span.width(), bitmap.scanLine(y) + shift);
    }
    return {std::move(bitmap), span.width() + 1};
}

struct Lettering {
    QMap<QString, QImage> words;
    QMap<QString, Glyph> glyphs;

    void read(const LabelSource &source, QImage image)
    {
        if (!image.rect().contains(source.rect))
            return;
        image = image.copy(source.rect);
        auto signal = grayscale(image.size());
        int peak = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const int value = image.constScanLine(y)[x];
                signal.scanLine(y)[x] = value >= source.threshold ? 255 : 0;
                peak = std::max(peak, value);
            }
        const auto extent = bounds(signal);
        if (extent.isEmpty())
            return;
        const auto straight = shear(image, -source.slant);
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                auto &value = image.scanLine(y)[x];
                value = uchar(std::max(0, qRound((value - letteringBackground) * 255.0 / (peak - letteringBackground))));
            }
        const QString word = QString::fromLatin1(source.word);
        words.insert(word, image.copy(extent));
        const auto straightSignal = shear(signal, -source.slant);
        QList<QRect> spans;
        int start = -1;
        for (int x = 0; x <= straight.width(); ++x) {
            bool lit = false;
            if (x < straight.width())
                for (int y = 0; y < straight.height(); ++y)
                    lit |= straightSignal.constScanLine(y)[x] != 0;
            if (lit && start < 0)
                start = x;
            if (!lit && start >= 0) {
                spans.append({start, extent.y(), x - start, extent.height()});
                start = -1;
            }
        }
        auto characters = word;
        characters.remove(' ');
        if (spans.size() != characters.size())
            return;
        for (int i = 0; i < spans.size(); ++i) {
            const QString key(characters[i]);
            if (!glyphs.contains(key))
                glyphs.insert(key, stockGlyph(straight, spans[i], source.slant));
        }
    }
};

QImage fallbackGlyph(const QString &character)
{
    QFont font("Arial");
    font.setStyleHint(QFont::SansSerif);
    font.setPixelSize(32);
    font.setBold(true);
    const QFontMetrics metrics(font);
    const auto box = metrics.boundingRect(character).adjusted(-3, -3, 3, 3);
    QImage painted(box.size(), QImage::Format_RGB32);
    painted.fill(Qt::black);
    QPainter painter(&painted);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.drawText(-box.topLeft(), character);
    painter.end();
    auto gray = painted.convertToFormat(QImage::Format_Grayscale8);
    const auto crop = bounds(gray);
    if (crop.isEmpty())
        return grayscale({3, labelGlyphHeight});
    const double scale = double(labelGlyphHeight) / std::max(metrics.capHeight(), crop.height());
    const int height = std::clamp(qRound(crop.height() * scale), 1, labelGlyphHeight);
    const int width = std::clamp(qRound(crop.width() * scale), 2, 16);
    // Keep punctuation aligned to the letter baseline at the original bitmap size.
    const int top = std::clamp(labelGlyphHeight + qRound((crop.top() + box.top()) * scale), 0, labelGlyphHeight - height);
    const auto scaled = gray.copy(crop).scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
        .convertToFormat(QImage::Format_Grayscale8);
    auto glyph = grayscale({width, labelGlyphHeight});
    paste(glyph, scaled, {0, top});
    return glyph;
}

struct PanelLabel {
    QImage bitmap;
    int top;

    QRect rect() const { return {{panelLabelMargin, top}, bitmap.size()}; }
};

PanelLabel panelLabel(const QString &text, Tiles &tiles, bool useStockLettering)
{
    Lettering lettering;
    QMap<int, QImage> atlases;
    for (const auto &source : sources) {
        if (!useStockLettering || tiles.stockSprites.isEmpty())
            break;
        if (!atlases.contains(source.atlas)) {
            const auto path = QDir(tiles.stockSprites).filePath(QString("640hud%1.spr").arg(source.atlas));
            atlases.insert(source.atlas, QFileInfo(path).isFile() ? readSprite(path) : QImage());
        }
        const auto &atlas = atlases[source.atlas];
        if (!atlas.isNull())
            lettering.read(source, atlas);
    }
    if (lettering.words.contains(text))
        return {lettering.words.value(text), panelLabelTop};

    QList<Glyph> run;
    int cursor = 0, width = 0, height = labelGlyphHeight;
    QStringList missing;
    for (const auto code : text.toUcs4()) {
        if (code == ' ') {
            run.append({{}, 5});
            cursor += 5;
            continue;
        }
        const auto key = QString::fromUcs4(&code, 1);
        if (!lettering.glyphs.contains(key)) {
            auto glyph = fallbackGlyph(key);
            const int advance = glyph.width() + 1;
            if (useStockLettering) {
                missing.append(key);
                glyph = shear(glyph, 0.2);
            }
            lettering.glyphs.insert(key, {std::move(glyph), advance});
        }
        const auto &glyph = lettering.glyphs.constFind(key).value();
        width = std::max(width, cursor + glyph.bitmap.width());
        height = std::max(height, glyph.bitmap.height());
        run.append(glyph);
        cursor += glyph.advance;
    }
    tiles.fallbackCharacters = missing.join(' ');
    auto label = grayscale({width, height});
    cursor = 0;
    for (const auto &glyph : run) {
        if (!glyph.bitmap.isNull())
            paste(label, glyph.bitmap, {cursor, height - glyph.bitmap.height()});
        cursor += glyph.advance;
    }
    const auto crop = bounds(label);
    if (crop.isEmpty())
        throw Error("The label has no visible lettering.");
    return {label.copy(crop.x(), 0, crop.width(), height), panelLabelTop + labelGlyphHeight - height};
}

QImage classicPanel(const QImage &icon, QPoint iconPosition, const PanelLabel &label, bool selected)
{
    constexpr QRectF frame{2.5, 2.5, 165, 40};
    QImage painted(panelSize, QImage::Format_RGB32);
    painted.fill(Qt::black);
    QPainter painter(&painted);
    painter.setRenderHint(QPainter::Antialiasing);
    QLinearGradient gradient(0, 0, 0, panelSize.height());
    gradient.setColorAt(0, selected ? QColor(62, 62, 62) : QColor(36, 36, 36));
    gradient.setColorAt(1, selected ? QColor(33, 33, 33) : QColor(19, 19, 19));
    painter.setBrush(gradient);
    const int edge = selected ? 231 : 103;
    painter.setPen(QColor(edge, edge, edge));
    painter.drawRoundedRect(frame, 3, 3);
    painter.end();
    auto panel = painted.convertToFormat(QImage::Format_Grayscale8);

    painted.fill(Qt::black);
    painter.begin(&painted);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(Qt::white, 2));
    painter.drawRoundedRect(frame, 3, 3);
    painter.end();
    auto emission = painted.convertToFormat(QImage::Format_Grayscale8);
    auto art = grayscale(panelSize);
    paste(art, icon, iconPosition);
    for (int y = 0; y < panel.height(); ++y) {
        auto *row = panel.scanLine(y);
        auto *light = emission.scanLine(y);
        const auto *levels = art.constScanLine(y);
        for (int x = 0; x < panel.width(); ++x) {
            const int model = qRound(levels[x] * (selected ? 1.0 : 0.72));
            row[x] = std::max(row[x], uchar(model));
            light[x] = std::max(light[x], uchar(std::min(112, qRound(levels[x] * (112.0 / 72)))));
        }
    }
    const auto glow = blurGlow(blurGlow(emission, {1, 0}), {0, 1});
    const double strength = selected ? 0.73 : 0.26;
    for (int y = 0; y < panel.height(); ++y) {
        auto *row = panel.scanLine(y);
        const auto *halo = glow.constScanLine(y);
        for (int x = 0; x < panel.width(); ++x) {
            const int outsideMargin = std::min({x, y, panel.width() - 1 - x, panel.height() - 1 - y});
            const double feather = std::min(1.0, outsideMargin / 2.0);
            row[x] = uchar(std::min(255, row[x] + qRound(halo[x] * strength * feather)));
        }
    }
    paste(panel, label.bitmap, label.rect().topLeft(), selected ? 1.0 : 0.64);
    return panel;
}

QImage halfLifePanel(const QImage &icon, QPoint iconPosition, const PanelLabel &label, bool selected)
{
    QImage painted(panelSize, QImage::Format_RGB32);
    painted.fill(Qt::black);
    QPainter painter(&painted);
    const int brightness = selected ? 210 : 91;
    painter.setPen(QColor(brightness, brightness, brightness));
    for (const int x : {2, panelSize.width() - 3}) {
        const int inward = x == 2 ? 5 : -3;
        painter.drawLine(x, 3, x + inward, 3);
        painter.drawLine(x, 3, x, 10);
        painter.drawLine(x, 29, x + inward, 29);
        painter.drawLine(x, 29, x, 22);
    }
    painter.drawLine(panelLabelMargin, 42, panelSize.width() - panelLabelMargin - 1, 42);
    painter.end();

    auto panel = painted.convertToFormat(QImage::Format_Grayscale8);
    paste(panel, icon, iconPosition, selected ? 1.12 : 0.69);
    paste(panel, label.bitmap, label.rect().topLeft(), selected ? 1.0 : 0.67);
    return panel;
}

QImage alphaImage(const QImage &levels)
{
    QImage result(levels.size(), QImage::Format_ARGB32);
    for (int y = 0; y < levels.height(); ++y) {
        auto *row = reinterpret_cast<QRgb *>(result.scanLine(y));
        for (int x = 0; x < levels.width(); ++x) {
            const int level = levels.constScanLine(y)[x];
            row[x] = level ? qRgba(255, 255, 255, level) : 0;
        }
    }
    return result;
}

} // namespace

QList<std::pair<QString, QString>> stockAmmoChoices()
{
    QList<std::pair<QString, QString>> choices;
    for (const auto &type : stockAmmo)
        choices.append({QString::fromLatin1(type.id), QString::fromUtf8(type.name)});
    return choices;
}

void prepareQtFonts()
{
#ifdef Q_OS_WIN
    // The offscreen Qt plugin needs an explicit font directory on Windows.
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) {
        const auto systemRoot = qEnvironmentVariable("SystemRoot");
        const auto fonts = QDir(systemRoot).filePath("Fonts");
        if (!systemRoot.isEmpty() && QDir(fonts).exists())
            qputenv("QT_QPA_FONTDIR", QFile::encodeName(fonts));
    }
#endif
}

Tiles render(const Model &model, const Settings &settings)
{
    for (const double angle : {settings.yaw.value_or(0), settings.pitch.value_or(0), settings.roll})
        if (!std::isfinite(angle) || std::abs(angle) > 360)
            throw Error("Angles must be between -360 and 360 degrees.");
    if (settings.artworkSize < minArtworkSize || settings.artworkSize > maxArtworkSize)
        throw Error(QString("Artwork size must be between %1% and %2%.").arg(minArtworkSize).arg(maxArtworkSize));
    for (const int scale : settings.axisScale)
        if (scale < minAxisScale || scale > maxAxisScale)
            throw Error(QString("Model axis scale must be between %1% and %2%.").arg(minAxisScale).arg(maxAxisScale));
    Tiles tiles;
    const bool panel = settings.preset != Preset::Transparent;
    const bool classic = settings.preset == Preset::Classic;
    auto label = settings.label.simplified().toUpper();
    if (panel && label.isEmpty())
        label = defaultsFor(model.path).label;
    if (label.toUcs4().size() > 32)
        throw Error("Use up to 32 characters for the label.");

    const auto modelArt = modelIcon(model, settings, panel ? QSize{108, 29} : QSize{164, 41}, tiles.yaw, tiles.pitch);
    const auto &icon = modelArt.image;
    const double multiplier = settings.artworkSize / (100.0 * modelArt.rasterRatio);
    if (panel) {
        if (classic)
            tiles.stockSprites = stockDirectory(settings.cstrike);
        auto lettering = panelLabel(label, tiles, classic);
        const int availableWidth = panelSize.width() - 2 * panelLabelMargin;
        if (lettering.bitmap.width() > availableWidth) {
            const int bottom = lettering.top + lettering.bitmap.height();
            lettering.bitmap = lettering.bitmap.scaledToWidth(availableWidth, Qt::SmoothTransformation)
                .convertToFormat(QImage::Format_Grayscale8);
            lettering.top = bottom - lettering.bitmap.height();
        }

        auto art = resizeArtwork(icon, multiplier, panelArtworkLimit, &tiles.artworkLimited);
        QPoint artPosition{panelArtworkRight - art.width(),
                           panelArtworkTop + std::max(0, (29 - art.height()) / 2)};
        const QRect labelArea = lettering.rect().adjusted(-4, -1, 4, 0);
        if (QRect(artPosition, art.size()).intersects(labelArea)) {
            const int availableHeight = labelArea.top() - panelArtworkTop;
            if (art.height() > availableHeight)
                art = resizeArtwork(icon, multiplier, {panelArtworkLimit.width(), availableHeight}, &tiles.artworkLimited);
            artPosition = {panelArtworkRight - art.width(), labelArea.top() - art.height()};
        }
        const auto paintPanel = classic ? classicPanel : halfLifePanel;
        tiles.idle = alphaImage(paintPanel(art, artPosition, lettering, false));
        tiles.selected = alphaImage(paintPanel(art, artPosition, lettering, true));
    } else {
        auto idle = grayscale(panelSize);
        auto selected = grayscale(panelSize);
        const auto art = resizeArtwork(icon, multiplier, panelSize - QSize(2, 2), &tiles.artworkLimited);
        const QPoint position{(panelSize.width() - art.width()) / 2, (panelSize.height() - art.height()) / 2};
        paste(idle, art, position, 0.72);
        paste(selected, art, position, 1.12);
        tiles.idle = alphaImage(idle);
        tiles.selected = alphaImage(selected);
    }
    if (settings.ammo) {
        auto ammo = grayscale(ammoSize);
        QImage miniature;
        const auto source = settings.ammoSource.trimmed().toLower();
        if (const auto *type = findAmmo(source, model.path)) {
            try {
                const auto directory = tiles.stockSprites.isEmpty() ? stockDirectory(settings.cstrike) : tiles.stockSprites;
                if (directory.isEmpty())
                    throw Error("Locate your Counter-Strike 1.6 install to use its ammo icons.");
                miniature = stockAmmoIcon(directory, *type);
                if (miniature.width() > ammoSize.width() || miniature.height() > ammoSize.height())
                    miniature = miniature.scaled(ammoSize, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                        .convertToFormat(QImage::Format_Grayscale8);
                tiles.ammoSource = QString::fromUtf8(type->name);
            } catch (const Error &) {
                if (source != "auto")
                    throw;
            }
        }
        if (miniature.isNull()) {
            const auto limit = ammoSize - QSize(2, 2);
            const double ammoFit = std::min(limit.width() / modelArt.referenceSize.width(),
                                            limit.height() / modelArt.referenceSize.height());
            miniature = resizeArtwork(icon, multiplier * ammoFit, limit);
            tiles.ammoSource = "Model silhouette";
        }
        paste(ammo, miniature, {(ammo.width() - miniature.width()) / 2, (ammo.height() - miniature.height()) / 2});
        tiles.ammo = alphaImage(ammo);
    }
    return tiles;
}

} // namespace hud
