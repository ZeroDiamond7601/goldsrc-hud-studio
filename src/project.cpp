#include "hud.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>
#include <limits>

namespace hud {
namespace {

constexpr int projectVersion = 1;

QString storedPath(const QDir &directory, const QString &path)
{
    return path.isEmpty() ? QString() : directory.relativeFilePath(QFileInfo(path).absoluteFilePath());
}

QString resolvedPath(const QDir &directory, const QString &path)
{
    return path.isEmpty() ? QString() : QDir::cleanPath(directory.absoluteFilePath(path));
}

[[noreturn]] void invalid(const QString &key)
{
    throw Error("Invalid HUD project field: " + key);
}

QString string(const QJsonObject &object, const QString &key)
{
    const auto value = object.value(key);
    if (!value.isString())
        invalid(key);
    return value.toString();
}

bool flag(const QJsonObject &object, const QString &key)
{
    const auto value = object.value(key);
    if (!value.isBool())
        invalid(key);
    return value.toBool();
}

int integer(const QJsonValue &value, const QString &key, int minimum = 0,
            int maximum = std::numeric_limits<int>::max())
{
    const int number = value.toInt(-1);
    if (number < minimum || number > maximum)
        invalid(key);
    return number;
}

std::optional<double> angle(const QJsonObject &object, const QString &key, bool nullable = true)
{
    const auto value = object.value(key);
    if (nullable && value.isNull())
        return {};
    if (!value.isDouble() || value.toDouble() < -360 || value.toDouble() > 360)
        invalid(key);
    return value.toDouble();
}

QJsonArray array(const QJsonObject &object, const QString &key)
{
    const auto value = object.value(key);
    if (!value.isArray())
        invalid(key);
    return value.toArray();
}

QList<int> indices(const QJsonObject &object, const QString &key)
{
    QList<int> result;
    for (const auto &value : array(object, key))
        result.append(integer(value, key));
    return result;
}

QStringList patterns(const QJsonObject &object, const QString &key)
{
    QStringList result;
    for (const auto &value : array(object, key)) {
        if (!value.isString())
            invalid(key);
        result.append(value.toString());
    }
    return result;
}

QJsonArray toArray(const QList<int> &indices)
{
    QJsonArray result;
    for (const int index : indices)
        result.append(index);
    return result;
}

QJsonValue nullableAngle(std::optional<double> degrees)
{
    return degrees ? QJsonValue(*degrees) : QJsonValue(QJsonValue::Null);
}

} // namespace

QString presetName(Preset preset)
{
    switch (preset) {
    case Preset::Transparent: return "transparent";
    case Preset::Classic: return "classic";
    case Preset::HalfLife: return "half-life";
    }
    return {};
}

std::optional<Preset> parsePreset(QStringView name)
{
    if (name == u"transparent")
        return Preset::Transparent;
    if (name == u"classic")
        return Preset::Classic;
    if (name == u"half-life")
        return Preset::HalfLife;
    return {};
}

void saveProject(const QString &path, const Project &project)
{
    const auto directory = QFileInfo(path).absoluteDir();
    const auto &settings = project.settings;
    QJsonArray variants;
    for (auto it = settings.variants.cbegin(); it != settings.variants.cend(); ++it)
        variants.append(QJsonArray{it.key(), it.value()});
    const QJsonObject modelSettings{
        {"yaw", nullableAngle(settings.yaw)}, {"pitch", nullableAngle(settings.pitch)}, {"roll", settings.roll},
        {"mirror", settings.mirror}, {"skin", settings.skin}, {"body", settings.body},
        {"sequence", settings.sequence}, {"frame", settings.frame}, {"variants", variants},
        {"hiddenParts", toArray(settings.hiddenParts)}, {"hiddenTextures", toArray(settings.hiddenTextures)},
        {"omitParts", QJsonArray::fromStringList(settings.omitParts)}, {"omitTextures", QJsonArray::fromStringList(settings.omitTextures)},
        {"label", settings.label}, {"cstrike", storedPath(directory, settings.cstrike)},
        {"preset", presetName(settings.preset)},
        {"artworkSize", settings.artworkSize}, {"axisScale", QJsonArray{settings.axisScale[0], settings.axisScale[1], settings.axisScale[2]}},
        {"ammo", settings.ammo}, {"ammoSource", settings.ammoSource},
    };
    const QJsonObject output{
        {"sprite", project.output.sprite}, {"weapon", project.output.weapon}, {"relativePath", project.output.relativePath},
        {"weaponList", project.output.weaponList}, {"directory", storedPath(directory, project.outputDirectory)},
    };
    const QJsonDocument document(QJsonObject{
        {"version", projectVersion}, {"model", storedPath(directory, project.modelPath)}, {"settings", modelSettings},
        {"export", output}, {"hudResolution", project.hudResolution}, {"actualSize", project.actualSize},
    });
    QSaveFile file(path);
    const auto bytes = document.toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        throw Error("Could not save HUD project: " + file.errorString());
}

Project loadProject(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw Error("Could not open HUD project: " + file.errorString());
    if (file.size() > 1024 * 1024)
        throw Error("The HUD project file is larger than 1 MB.");
    QJsonParseError parse;
    const auto document = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError)
        throw Error("Could not read HUD project JSON: " + parse.errorString());
    const auto root = document.object();
    if (root.value("version").toInt(-1) != projectVersion)
        throw Error("Unsupported HUD project version.");
    const auto directory = QFileInfo(path).absoluteDir();
    Project project;
    project.modelPath = resolvedPath(directory, string(root, "model"));
    if (project.modelPath.isEmpty())
        invalid("model");
    project.hudResolution = integer(root.value("hudResolution"), "hudResolution");
    if (project.hudResolution != 320 && project.hudResolution != 640)
        invalid("hudResolution");
    project.actualSize = flag(root, "actualSize");
    const auto input = root.value("settings").toObject();
    auto &settings = project.settings;
    settings.yaw = angle(input, "yaw");
    settings.pitch = angle(input, "pitch");
    settings.roll = *angle(input, "roll", false);
    settings.mirror = flag(input, "mirror");
    settings.skin = integer(input.value("skin"), "skin");
    settings.body = integer(input.value("body"), "body");
    settings.sequence = integer(input.value("sequence"), "sequence");
    settings.frame = integer(input.value("frame"), "frame");
    for (const auto &value : array(input, "variants")) {
        const auto pair = value.toArray();
        if (pair.size() != 2)
            invalid("variants");
        settings.variants.insert(integer(pair[0], "variants"), integer(pair[1], "variants"));
    }
    settings.hiddenParts = indices(input, "hiddenParts");
    settings.hiddenTextures = indices(input, "hiddenTextures");
    settings.omitParts = patterns(input, "omitParts");
    settings.omitTextures = patterns(input, "omitTextures");
    settings.label = string(input, "label");
    settings.cstrike = resolvedPath(directory, string(input, "cstrike"));
    const auto preset = parsePreset(string(input, "preset"));
    if (!preset)
        invalid("preset");
    settings.preset = *preset;
    settings.artworkSize = integer(input.value("artworkSize"), "artworkSize", minArtworkSize, maxArtworkSize);
    const auto axes = array(input, "axisScale");
    if (axes.size() != 3)
        invalid("axisScale");
    for (int i = 0; i < 3; ++i)
        settings.axisScale[i] = integer(axes[i], "axisScale", minAxisScale, maxAxisScale);
    settings.ammo = flag(input, "ammo");
    settings.ammoSource = string(input, "ammoSource");
    const auto choices = stockAmmoChoices();
    if (settings.ammoSource != "auto" && settings.ammoSource != "model" &&
        std::ranges::none_of(choices, [&](const auto &entry) { return entry.first == settings.ammoSource; }))
        invalid("ammoSource");

    const auto output = root.value("export").toObject();
    project.output = {string(output, "sprite"), string(output, "weapon"), string(output, "relativePath"),
                      flag(output, "weaponList")};
    project.outputDirectory = resolvedPath(directory, string(output, "directory"));
    return project;
}

} // namespace hud
