#include "hud.h"
#include "version.h"

#include <QCommandLineParser>
#include <QDir>
#include <QGuiApplication>
#include <QTextStream>

namespace {

int integer(const QString &input, const QString &option)
{
    bool ok = false;
    const int value = input.toInt(&ok);
    if (!ok || value < 0)
        throw hud::Error("Expected a nonnegative integer for " + option);
    return value;
}

double number(const QString &input, const QString &option)
{
    bool ok = false;
    const double value = input.toDouble(&ok);
    if (!ok)
        throw hud::Error("Expected a number of degrees for " + option);
    return value;
}

} // namespace

int main(int argc, char **argv)
{
    // Use the same font backend as the desktop app when a display is available.
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM") &&
        !qEnvironmentVariableIsSet("DISPLAY") && !qEnvironmentVariableIsSet("WAYLAND_DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    hud::prepareQtFonts();
    QGuiApplication app(argc, argv);
    app.setApplicationName("goldsrc-hud");
    app.setApplicationVersion(hud::productVersion);
    QCommandLineParser parser;
    parser.setApplicationDescription("Render a GoldSrc v10 model into a weapon HUD bundle.");
    const QCommandLineOption helpOption(QStringList{"h", "help"}, "Show help.");
    const QCommandLineOption versionOption(QStringList{"v", "version"}, "Show the version.");
    parser.addOption(helpOption);
    parser.addOption(versionOption);
    parser.addPositionalArgument("model", "Path to a GoldSrc v10 .mdl.");
    parser.addOptions({
        {{"o", "output"}, "Export folder (required for rendering).", "directory"},
        {"inspect", "Print model skins, sequences, body groups and textures."},
        {"preset", "transparent or classic.", "preset", "transparent"},
        {"size", "Overall artwork size as a percentage (25 to 150).", "percent", "100"},
        {"scale-x", "Model X scale as a percentage (25 to 200).", "percent", "100"},
        {"scale-y", "Model Y scale as a percentage (25 to 200).", "percent", "100"},
        {"scale-z", "Model Z scale as a percentage (25 to 200).", "percent", "100"},
        {"ammo-source", "Ammo source: auto, model, 9mm, 45acp, 50ae, 357sig, 57mm, 556, 762, 338, or buckshot.", "source", "auto"},
        {"cstrike", "Counter-Strike game, cstrike or sprites directory.", "directory"},
        {"label", "Panel label. Defaults to the model name.", "text"},
        {"sprite", "Sprite basename without extension.", "name"},
        {"weapon-list", "Weapon-list basename without extension.", "name"},
        {"sprite-path", "Relative directory under sprites/.", "path"},
        {"no-list", "Skip the weapon-list TXT."},
        {"no-ammo", "Skip the ammo image and atlas entry."},
        {"overwrite", "Explicitly approve replacing existing bundle files."},
        {"yaw", "Yaw in degrees, or auto.", "degrees", "auto"},
        {"pitch", "Pitch in degrees, or auto.", "degrees", "auto"},
        {"roll", "Roll in degrees.", "degrees", "8"},
        {"mirror", "Mirror the model horizontally."},
        {"skin", "Zero-based skin family.", "index", "0"},
        {"body", "GoldSrc packed body value.", "index", "0"},
        {"bodygroup", "Select a variant using part:variant indices. Repeat as needed.", "part:variant"},
        {"sequence", "Zero-based animation sequence.", "index", "0"},
        {"frame", "Zero-based animation frame.", "index", "0"},
        {"hide-part", "Hide a body part by index. Repeat as needed.", "index"},
        {"hide-texture", "Hide a texture by index. Repeat as needed.", "index"},
        {"omit-part", "Hide body parts matching a wildcard. Repeat as needed.", "pattern"},
        {"omit-texture", "Hide textures matching a wildcard. Repeat as needed.", "pattern"},
    });
    QTextStream output(stdout), errors(stderr);
    if (!parser.parse(app.arguments())) {
        errors << "Error: " << parser.errorText() << '\n';
        return 1;
    }
    if (parser.isSet(helpOption)) {
        output << parser.helpText();
        return 0;
    }
    if (parser.isSet(versionOption)) {
        output << app.applicationName() << ' ' << app.applicationVersion() << '\n';
        return 0;
    }
    try {
        const auto args = parser.positionalArguments();
        if (args.size() != 1)
            throw hud::Error("Pass one GoldSrc model path. Use --help to see options.");
        if (!parser.isSet("inspect") && parser.value("output").trimmed().isEmpty())
            throw hud::Error("Pass an export folder with --output.");
        const auto model = hud::loadModel(args.front());
        if (parser.isSet("inspect")) {
            const auto &info = hud::modelInfo(*model);
            output << "Skins: " << info.skins << "\nSequences\n";
            for (qsizetype i = 0; i < info.sequences.size(); ++i) {
                const auto &sequence = info.sequences[i];
                output << "  " << i << ": " << sequence.name << " (" << sequence.frames
                       << " frames, group " << sequence.group << ")\n";
            }
            output << "Body groups\n";
            for (qsizetype i = 0; i < info.parts.size(); ++i) {
                const auto &part = info.parts[i];
                output << "  " << i << ": " << part.name << " (base " << part.base << ")\n";
                for (qsizetype n = 0; n < part.variants.size(); ++n)
                    output << "    " << n << ": " << part.variants[n] << '\n';
            }
            output << "Textures\n";
            for (qsizetype i = 0; i < info.textures.size(); ++i)
                output << "  " << i << ": " << info.textures[i] << '\n';
            return 0;
        }

        const auto defaults = hud::defaultsFor(args.front());
        hud::Settings settings;
        const auto preset = parser.value("preset");
        if (preset != "transparent" && preset != "classic")
            throw hud::Error("Use transparent or classic for --preset.");
        settings.preset = preset == "classic" ? hud::Preset::Classic : hud::Preset::Transparent;
        settings.artworkSize = integer(parser.value("size"), "--size");
        settings.axisScale = {integer(parser.value("scale-x"), "--scale-x"),
                              integer(parser.value("scale-y"), "--scale-y"),
                              integer(parser.value("scale-z"), "--scale-z")};
        settings.cstrike = parser.value("cstrike");
        settings.label = parser.isSet("label") ? parser.value("label") : defaults.label;
        settings.ammo = !parser.isSet("no-ammo");
        settings.ammoSource = parser.value("ammo-source");
        settings.mirror = parser.isSet("mirror");
        if (parser.value("yaw") != "auto")
            settings.yaw = number(parser.value("yaw"), "--yaw");
        if (parser.value("pitch") != "auto")
            settings.pitch = number(parser.value("pitch"), "--pitch");
        settings.roll = number(parser.value("roll"), "--roll");
        settings.skin = integer(parser.value("skin"), "--skin");
        settings.sequence = integer(parser.value("sequence"), "--sequence");
        settings.frame = integer(parser.value("frame"), "--frame");
        settings.body = integer(parser.value("body"), "--body");
        for (const auto &choice : parser.values("bodygroup")) {
            const auto fields = choice.split(':');
            if (fields.size() != 2)
                throw hud::Error("Use part:variant for --bodygroup.");
            settings.variants.insert(integer(fields[0], "--bodygroup"), integer(fields[1], "--bodygroup"));
        }
        for (const auto &index : parser.values("hide-part"))
            settings.hiddenParts.append(integer(index, "--hide-part"));
        for (const auto &index : parser.values("hide-texture"))
            settings.hiddenTextures.append(integer(index, "--hide-texture"));
        settings.omitParts = parser.values("omit-part");
        settings.omitTextures = parser.values("omit-texture");

        const hud::ExportSettings names{
            parser.isSet("sprite") ? parser.value("sprite") : defaults.sprite,
            parser.isSet("weapon-list") ? parser.value("weapon-list") : defaults.weapon,
            parser.value("sprite-path"), !parser.isSet("no-list")};
        const auto tiles = hud::render(*model, settings);
        const auto bundle = hud::makeBundle(tiles, names);
        const auto directory = parser.value("output");
        const auto existing = hud::existingExports(bundle, directory);
        if (!existing.isEmpty() && !parser.isSet("overwrite"))
            throw hud::Error("Existing export files: " + existing.join(", ") + ". Pass --overwrite to replace them.");
        hud::writeBundle(bundle, directory, existing);
        if (!tiles.stockSprites.isEmpty())
            output << "Stock lettering source: " << QDir::toNativeSeparators(tiles.stockSprites) << '\n';
        if (!tiles.fallbackCharacters.isEmpty())
            output << "Fallback lettering: " << tiles.fallbackCharacters << '\n';
        if (!tiles.ammoSource.isEmpty())
            output << "Ammo: " << tiles.ammoSource << '\n';
        for (const auto &file : bundle)
            output << QDir::toNativeSeparators(QDir(directory).absoluteFilePath(file.relativePath)) << '\n';
        return 0;
    } catch (const std::exception &error) {
        errors << "Error: " << QString::fromUtf8(error.what()) << '\n';
        return 1;
    }
}
