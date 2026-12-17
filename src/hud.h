#pragma once

#include <QImage>
#include <QMap>
#include <QStringList>
#include <QStringView>
#include <QVector>
#include <array>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

namespace hud {

class Error : public std::runtime_error {
public:
    explicit Error(const QString &message) : std::runtime_error(message.toUtf8().constData()) {}
};

struct BodyPart {
    QString name;
    QStringList variants;
    int base;
};

struct Sequence {
    QString name;
    int frames;
    int group;
};

struct ModelInfo {
    int skins;
    QList<BodyPart> parts;
    QList<Sequence> sequences;
    QStringList textures;
};

enum class Preset { Transparent, Classic, HalfLife };
inline constexpr Preset defaultPreset = Preset::Classic;

QString presetName(Preset preset);
std::optional<Preset> parsePreset(QStringView name);

inline constexpr int minArtworkSize = 25;
inline constexpr int maxArtworkSize = 150;
inline constexpr int minAxisScale = 25;
inline constexpr int maxAxisScale = 200;

struct Settings {
    std::optional<double> yaw, pitch;
    double roll = 8;
    bool mirror = false;
    int skin = 0, body = 0, sequence = 0, frame = 0;
    QMap<int, int> variants;
    QList<int> hiddenParts, hiddenTextures;
    QStringList omitParts, omitTextures;
    QString label;
    QString cstrike;
    Preset preset = defaultPreset;
    int artworkSize = 100;
    std::array<int, 3> axisScale{100, 100, 100};
    bool ammo = true;
    QString ammoSource = "auto";
    bool operator==(const Settings &) const = default;
};

struct Tiles {
    QImage idle, selected, ammo;
    QString fallbackCharacters;
    QString stockSprites;
    QString ammoSource;
    double yaw = 0, pitch = 0;
    bool artworkLimited = false;
};

struct Defaults {
    QString sprite, weapon, label;
};

class Model;
void prepareQtFonts();
std::shared_ptr<const Model> loadModel(const QString &path);
const ModelInfo &modelInfo(const Model &model);
Defaults defaultsFor(const QString &path);
QList<std::pair<QString, QString>> stockAmmoChoices();
Tiles render(const Model &model, const Settings &settings);

struct ExportSettings {
    QString sprite;
    QString weapon;
    QString relativePath;
    bool weaponList = true;
    bool operator==(const ExportSettings &) const = default;
};

struct Project {
    QString modelPath;
    Settings settings;
    ExportSettings output;
    QString outputDirectory;
    int hudResolution = 640;
    bool actualSize = true;
    bool operator==(const Project &) const = default;
};

void saveProject(const QString &path, const Project &project);
Project loadProject(const QString &path);

struct SpriteCrops {
    QImage idle, selected, ammo;
};

QByteArray encodeSprite(const Tiles &tiles);
SpriteCrops decodeSpriteCrops(QByteArrayView bytes, int resolution, bool ammo);

struct BundleFile {
    QString relativePath;
    QByteArray bytes;
};

using Bundle = QList<BundleFile>;
Bundle makeBundle(const Tiles &tiles, const ExportSettings &settings, const QByteArray &encodedSprite = {});
QStringList existingExports(const Bundle &bundle, const QString &directory);
void writeBundle(const Bundle &bundle, const QString &directory, const QStringList &approved = {});

} // namespace hud
