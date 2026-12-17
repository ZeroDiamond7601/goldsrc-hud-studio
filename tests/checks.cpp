#include "hud.h"
#include "window.h"
#include "version.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QtEndian>
#include <algorithm>
#include <bit>
#include <cmath>

namespace {

void require(bool condition, const QString &message)
{
    if (!condition)
        throw hud::Error(message);
}

template<class Callback> void rejected(Callback run, const QString &message)
{
    try {
        run();
    } catch (const std::exception &error) {
        require(QString::fromUtf8(error.what()).contains(message), error.what());
        return;
    }
    throw hud::Error("Expected rejection: " + message);
}

void put32(QByteArray &bytes, int at, int value) { qToLittleEndian<qint32>(value, bytes.data() + at); }
void put16(QByteArray &bytes, int at, int value) { qToLittleEndian<qint16>(value, bytes.data() + at); }
void putFloat(QByteArray &bytes, int at, float value) { put32(bytes, at, std::bit_cast<int>(value)); }
int read32(const QByteArray &bytes, int at) { return qFromLittleEndian<qint32>(bytes.constData() + at); }

QByteArray header(int size, const QByteArray &magic = "IDST")
{
    QByteArray bytes(size, 0);
    bytes.replace(0, 4, magic);
    put32(bytes, 4, 10);
    put32(bytes, 72, size);
    return bytes;
}

QByteArray textureFile()
{
    auto bytes = header(1095);
    put32(bytes, 180, 1);
    put32(bytes, 184, 244);
    put32(bytes, 192, 1);
    put32(bytes, 196, 1);
    put32(bytes, 200, 324);
    bytes.replace(244, 4, "tool");
    put32(bytes, 244 + 68, 1);
    put32(bytes, 244 + 72, 1);
    put32(bytes, 244 + 76, 326);
    bytes[327] = bytes[328] = bytes[329] = char(182);
    return bytes;
}

QByteArray sequenceFile()
{
    auto bytes = header(94, "IDSQ");
    put16(bytes, 76 + 10, 12); // Rotation around Z
    bytes[88] = bytes[89] = 2;
    put16(bytes, 92, 18);
    return bytes;
}

QByteArray modelFile()
{
    constexpr int bone = 244, sequence = 356, group = 532, part = 740, model = 816;
    constexpr int mesh = 928, vertices = 948, normal = 984, vertexBones = 996, normalBone = 999, commands = 1000;
    auto bytes = header(1028);
    put32(bytes, 140, 1);
    put32(bytes, 144, bone);
    put32(bytes, 164, 1);
    put32(bytes, 168, sequence);
    put32(bytes, 172, 2);
    put32(bytes, 176, group);
    put32(bytes, 204, 1);
    put32(bytes, 208, part);
    put32(bytes, bone + 32, -1);
    putFloat(bytes, bone + 108, 0.04f);
    bytes.replace(sequence, 5, "swing");
    put32(bytes, sequence + 56, 2);
    put32(bytes, sequence + 120, 1);
    put32(bytes, sequence + 124, 76);
    put32(bytes, sequence + 156, 1);
    bytes.replace(group + 104 + 32, 18, "models/synth01.mdl");
    bytes.replace(part, 4, "tool");
    put32(bytes, part + 64, 1);
    put32(bytes, part + 68, 1);
    put32(bytes, part + 72, model);
    put32(bytes, model + 72, 1);
    put32(bytes, model + 76, mesh);
    put32(bytes, model + 80, 3);
    put32(bytes, model + 84, vertexBones);
    put32(bytes, model + 88, vertices);
    put32(bytes, model + 92, 1);
    put32(bytes, model + 96, normalBone);
    put32(bytes, model + 100, normal);
    put32(bytes, mesh, 1);
    put32(bytes, mesh + 4, commands);
    putFloat(bytes, vertices + 12, 10);
    putFloat(bytes, vertices + 24 + 4, 3);
    putFloat(bytes, vertices + 24 + 8, 5);
    putFloat(bytes, normal + 4, 1);
    put16(bytes, commands, -3);
    put16(bytes, commands + 10, 1);
    put16(bytes, commands + 18, 2);
    return bytes;
}

void save(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(), "Could not save " + path);
}

QByteArray read(const QString &path)
{
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "Could not read " + path);
    return file.readAll();
}

QByteArray content(const hud::Bundle &bundle, const QString &extension)
{
    for (const auto &file : bundle)
        if (file.relativePath.endsWith(extension))
            return file.bytes;
    throw hud::Error("Missing bundle file " + extension);
}

QRect alphaBounds(const QImage &image)
{
    QRect result;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (qAlpha(image.pixel(x, y)))
                result |= QRect(x, y, 1, 1);
    return result;
}

void checkCrops(const hud::Tiles &tiles, const hud::Bundle &bundle, const QByteArray &reference)
{
    const auto sprite = content(bundle, ".spr");
    const auto list = content(bundle, ".txt").simplified().split(' ');
    const bool ammo = !tiles.ammo.isNull();
    const int count = ammo ? 6 : 4;
    require(list.size() == 1 + count * 7 && list.front().toInt() == count, "Wrong weapon-list row count");
    require(sprite.size() == 830 + 256 * 128 && sprite.startsWith("IDSP") &&
            read32(sprite, 4) == 2 && read32(sprite, 12) == 1 && read32(sprite, 28) == 1 &&
            qFromLittleEndian<quint16>(sprite.constData() + 40) == 256 &&
            read32(sprite, 810) == 0 && read32(sprite, 814) == -128 && read32(sprite, 818) == 64 &&
            read32(sprite, 822) == 256 && read32(sprite, 826) == 128, "Invalid sprite v2 frame");
    QByteArray covered(256 * 128, 0);
    for (int row = 0; row < count; ++row) {
        const int at = 1 + row * 7;
        const int resolution = list[at + 1].toInt();
        const QByteArray name = list[at];
        const QRect crop(list[at + 3].toInt(), list[at + 4].toInt(), list[at + 5].toInt(), list[at + 6].toInt());
        const int expectedRes = row < count / 2 ? 320 : 640;
        const int role = row % (ammo ? 3 : 2);
        require(resolution == expectedRes && list[at + 2] == reference &&
                name == (role == 0 ? "weapon" : role == 1 ? "weapon_s" : "ammo") &&
                !crop.isEmpty() && QRect(0, 0, 256, 128).contains(crop), "Invalid crop metadata");
        const auto image = role == 0 ? tiles.idle : role == 1 ? tiles.selected : tiles.ammo;
        const auto preview = hud::decodeSpriteCrops(sprite, resolution, ammo);
        const auto &displayed = role == 0 ? preview.idle : role == 1 ? preview.selected : preview.ammo;
        require(displayed.size() == crop.size() && preview.ammo.isNull() == !ammo,
                "Preview crop dimensions or ammo differ from the sprite");
        const auto expected = image.scaled(crop.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        bool lit = false;
        for (int y = 0; y < crop.height(); ++y)
            for (int x = 0; x < crop.width(); ++x) {
                const int index = (crop.y() + y) * 256 + crop.x() + x;
                const int value = uchar(sprite[830 + index]);
                require(value == qAlpha(displayed.pixel(x, y)), "Displayed crop differs from the encoded sprite");
                require(value == qAlpha(expected.pixel(x, y)), "Sprite crop pixel differs from preview");
                require(!covered[index] || name == "ammo", "Sprite crops overlap");
                covered[index] = 1;
                lit |= value != 0;
            }
        require(lit, "Empty sprite crop");
    }
    for (int i = 0; i < covered.size(); ++i)
        require(covered[i] || sprite[830 + i] == 0, "Sprite pixels leak outside the listed crops");
}

template<class Widget> Widget *field(HudWindow &window, const char *name)
{
    auto *widget = window.findChild<Widget *>(name);
    require(widget, QString("Missing GUI field ") + name);
    return widget;
}

void selectTab(HudWindow &window, const QString &title)
{
    auto *tabs = field<QTabWidget>(window, "controlTabs");
    for (int i = 0; i < tabs->count(); ++i)
        if (tabs->tabText(i) == title) {
            tabs->setCurrentIndex(i);
            return;
        }
    throw hud::Error("Missing tab " + title);
}

void waitForPreview(HudWindow &window)
{
    auto *button = field<QPushButton>(window, "exportButton");
    QElapsedTimer elapsed;
    elapsed.start();
    while (!button->isEnabled() && elapsed.elapsed() < 7000) {
        QApplication::processEvents();
        QThread::msleep(10);
    }
    require(button->isEnabled(), "GUI preview unavailable: " + field<QLabel>(window, "status")->text());
}

void checkLiveSlider(HudWindow &window, QSlider &slider, int first, int step)
{
    auto *preview = field<QWidget>(window, "idlePreview");
    slider.setSliderDown(true);
    slider.setValue(first);
    const auto initial = preview->grab().toImage();
    bool refreshed = false;
    int changes = 0;
    QTimer edits;
    QObject::connect(&edits, &QTimer::timeout, &window, [&] {
        refreshed |= preview->grab().toImage() != initial;
        slider.setValue(first + step * (1 + changes++ % 16));
    });
    edits.start(12);
    QElapsedTimer elapsed;
    elapsed.start();
    while (elapsed.elapsed() < 450 && (!refreshed || changes < 4)) {
        QApplication::processEvents();
        QThread::msleep(2);
    }
    edits.stop();
    slider.setSliderDown(false);
    require(refreshed && changes >= 4, "The preview waited for slider movement to stop");
}

void checkRecentModels(const QString &first, const QDir &root)
{
    const auto second = root.filePath("second.MDL");
    const auto other = root.filePath("notes.txt");
    save(second, modelFile());
    save(root.filePath("secondT.MDL"), textureFile());
    save(other, "A non-model file");

    {
        HudWindow window;
        window.show();
        auto *recent = field<QListWidget>(window, "recentModels");
        auto *output = field<QLineEdit>(window, "output");
        output->setText(root.filePath("recents-export"));
        require(recent->count() == 0, "New recents should be empty");
        window.openModel(first);
        waitForPreview(window);
        require(recent->count() == 1 && recent->item(0)->data(Qt::UserRole).toString() == first,
                "Opened model was not recorded");

        QMimeData wrongFile;
        wrongFile.setUrls({QUrl::fromLocalFile(other)});
        QDragEnterEvent rejectedDrag(QPoint(20, 20), Qt::CopyAction, &wrongFile, Qt::LeftButton, {});
        QApplication::sendEvent(&window, &rejectedDrag);
        require(!rejectedDrag.isAccepted(), "The window accepted a non-model file");

        selectTab(window, "Export");
        QMimeData modelFile;
        modelFile.setUrls({QUrl::fromLocalFile(second)});
        QDragEnterEvent drag(QPoint(10, 10), Qt::CopyAction | Qt::MoveAction, &modelFile, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(output, &drag);
        require(drag.isAccepted() && drag.dropAction() == Qt::CopyAction, "A model drag was not accepted as a copy");
        QDropEvent drop(QPointF(10, 10), Qt::CopyAction | Qt::MoveAction, &modelFile, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(output, &drop);
        require(drop.isAccepted() && output->text() == root.filePath("recents-export"), "Dropping a model altered the output field");
        waitForPreview(window);
        require(recent->count() == 2 && recent->item(0)->data(Qt::UserRole).toString() == second,
                "Dropped model did not open or reach the top of Recents");
    }
    {
        HudWindow window;
        window.show();
        auto *tabs = field<QTabWidget>(window, "controlTabs");
        selectTab(window, "Recents");
        auto *recent = field<QListWidget>(window, "recentModels");
        require(recent->count() == 2 &&
                recent->item(0)->data(Qt::UserRole).toString() == second, "Recent order did not persist");
        field<QLineEdit>(window, "output")->setText(root.filePath("recents-export"));
        recent->setCurrentRow(1);
        field<QPushButton>(window, "openRecent")->click();
        waitForPreview(window);
        require(tabs->currentIndex() == 0 && recent->count() == 2 &&
                recent->item(0)->data(Qt::UserRole).toString() == first, "Reopening a recent model duplicated it or kept the old order");
        require(QFile::remove(second), "Could not remove the recent test model");
        selectTab(window, "Recents");
        require(!recent->item(1)->flags().testFlag(Qt::ItemIsEnabled), "A missing recent model could still be opened");
    }
}

void checkProjects(const QString &model, const QDir &root)
{
    hud::Project all;
    all.modelPath = model;
    all.settings.yaw = -82.35;
    all.settings.pitch.reset();
    all.settings.roll = 14.25;
    all.settings.mirror = true;
    all.settings.skin = 1;
    all.settings.body = 6;
    all.settings.sequence = 2;
    all.settings.frame = 7;
    all.settings.variants = {{0, 1}, {2, 4}};
    all.settings.hiddenParts = {1, 4};
    all.settings.hiddenTextures = {0, 3};
    all.settings.omitParts = {"*hand*"};
    all.settings.omitTextures = {"*glove*"};
    all.settings.label = "SAVED HUD";
    all.settings.cstrike = root.filePath("cstrike");
    all.settings.preset = hud::Preset::Classic;
    all.settings.artworkSize = 73;
    all.settings.axisScale = {62, 141, 112};
    all.settings.ammo = false;
    all.settings.ammoSource = "762";
    all.output = {"saved_sprite", "weapon_saved", "custom/layout", false};
    all.outputDirectory = root.filePath("saved-output");
    all.hudResolution = 320;
    all.actualSize = false;
    const auto allPath = root.filePath("all-fields.hudproj");
    hud::saveProject(allPath, all);
    require(hud::loadProject(allPath) == all, "A project option did not round trip");
    const auto name = QFileInfo(model).fileName();
    require(read(allPath).contains(QByteArray("\"model\": \"") + name.toUtf8() + '"'),
            "A model beside the project was not stored by relative path");
    const auto invalid = root.filePath("unsupported.hudproj");
    save(invalid, "{\"version\": 2}");
    rejected([&] { hud::loadProject(invalid); }, "Unsupported HUD project version");

    auto project = all;
    project.settings.skin = project.settings.body = project.settings.sequence = 0;
    project.settings.frame = 1;
    project.settings.variants = {{0, 0}};
    project.settings.hiddenParts.clear();
    project.settings.hiddenTextures.clear();
    project.settings.cstrike.clear();
    project.settings.preset = hud::Preset::HalfLife;
    project.settings.ammo = true;
    project.settings.ammoSource = "model";
    project.actualSize = true;
    const auto path = root.filePath("playable.hudproj");
    hud::saveProject(path, project);

    HudWindow window;
    window.show();
    window.openModel(path);
    waitForPreview(window);
    auto *resolution = field<QComboBox>(window, "hudResolution");
    auto *idle = field<QWidget>(window, "idlePreview");
    auto *selected = field<QWidget>(window, "selectedPreview");
    auto *ammo = field<QWidget>(window, "ammoPreview");
    require(resolution->currentData().toInt() == 320 &&
            field<QCheckBox>(window, "previewActualSize")->isChecked() &&
            idle->accessibleDescription() == "80 × 20 px" && selected->accessibleDescription() == "80 × 20 px" &&
            ammo->accessibleDescription() == "24 × 24 px", "The saved 320 HUD preview was not restored");
    resolution->setCurrentIndex(resolution->findData(640));
    require(idle->accessibleDescription() == "170 × 45 px" && selected->accessibleDescription() == "170 × 45 px" &&
            ammo->accessibleDescription() == "24 × 24 px", "The 640 HUD preview did not show its sprite crops");
    resolution->setCurrentIndex(resolution->findData(320));
    const auto reopened = root.filePath("restored.hudproj");
    require(window.saveProject(reopened) && hud::loadProject(reopened) == project,
            "The GUI did not restore all settings before saving a copy");
    require(field<QListWidget>(window, "recentModels")->item(0)->data(Qt::UserRole).toString() == reopened,
            "Saved project did not appear under Recents");

    field<QPushButton>(window, "exportButton")->click();
    const auto rendered = hud::render(*hud::loadModel(model), project.settings);
    const auto sprite = hud::encodeSprite(rendered);
    require(read(QDir(project.outputDirectory).filePath("sprites/custom/layout/saved_sprite.spr")) == sprite,
            "Project export does not match the sprite encoded for its previews");
}

QByteArray runCli(const QString &cli, const QStringList &args, int expectedExit = 0)
{
    QProcess process;
    process.start(cli, args);
    require(process.waitForFinished(10000), "CLI did not finish");
    const auto stderrText = process.readAllStandardError();
    require(process.exitStatus() == QProcess::NormalExit && process.exitCode() == expectedExit,
            "Unexpected CLI exit: " + QString::fromUtf8(stderrText));
    return expectedExit ? stderrText : process.readAllStandardOutput();
}

void checkParity(const QString &cli, const QString &model, const QDir &root, hud::Preset style, const QString &stock = {})
{
    HudWindow window;
    window.show();
    window.openModel(root.filePath("invalid.mdl"));
    window.openModel(model);
    const auto name = hud::presetName(style);
    const auto gui = root.filePath(name + "-gui"), command = root.filePath(name + "-cli");
    const bool classic = style == hud::Preset::Classic;
    auto *styles = field<QComboBox>(window, "preset");
    require(styles->currentText() == "Counter-Strike Panel" && field<QLineEdit>(window, "label")->isEnabled(),
            "Counter-Strike Panel was not the usable default style");
    styles->setCurrentIndex(styles->findData(int(style)));
    require(field<QLineEdit>(window, "label")->isEnabled() == (style != hud::Preset::Transparent),
            "Only panel styles should enable the label");
    auto *button = field<QPushButton>(window, "exportButton");
    field<QLineEdit>(window, "output")->setText(gui);
    field<QLineEdit>(window, "sprite")->setText("custom_icon");
    field<QLineEdit>(window, "weapon")->setText("weapon_custom");
    field<QLineEdit>(window, "spritePath")->setText("custom/ui");
    QStringList args{model, "--output", command, "--sprite", "custom_icon", "--weapon-list", "weapon_custom",
                     "--sprite-path", "custom/ui"};
    if (!classic)
        args << "--preset" << name;
    const bool stockAmmo = classic && !stock.isEmpty();
    if (classic) {
        field<QLineEdit>(window, "label")->setText("C4 ~");
        field<QLineEdit>(window, "cstrike")->setText(stock);
        args << "--label" << "C4 ~";
        if (stockAmmo) {
            auto *source = field<QComboBox>(window, "ammoSource");
            source->setCurrentIndex(source->findData("9mm"));
            args << "--cstrike" << stock << "--ammo-source" << "9mm";
        } else {
            field<QCheckBox>(window, "ammo")->setChecked(false);
            args << "--no-ammo";
        }
    }
    require(!button->isEnabled(), "Export became available before the preview");
    waitForPreview(window);
    auto *sizeSlider = field<QSlider>(window, "artworkSizeSlider");
    auto *artworkSize = field<QSpinBox>(window, "artworkSize");
    selectTab(window, "View");
    if (classic)
        checkLiveSlider(window, *field<QSlider>(window, "yawSlider"), 1200, 40);
    else
        checkLiveSlider(window, *sizeSlider, 25, 2);
    sizeSlider->setValue(65);
    require(artworkSize->value() == 65 && !button->isEnabled(),
            "Resizing did not update the size control or invalidate the preview");
    artworkSize->setValue(classic ? 125 : 70);
    require(sizeSlider->value() == artworkSize->value(), "Numeric size edit did not update the slider");
    field<QSlider>(window, "scaleXSlider")->setValue(140);
    field<QSpinBox>(window, "scaleY")->setValue(75);
    field<QSlider>(window, "scaleZSlider")->setValue(120);
    require(field<QSpinBox>(window, "scaleX")->value() == 140 &&
            field<QSlider>(window, "scaleYSlider")->value() == 75 &&
            field<QSpinBox>(window, "scaleZ")->value() == 120, "Axis controls did not synchronize");
    field<QPushButton>(window, "resetScale")->click();
    require(artworkSize->value() == 100 && field<QSpinBox>(window, "scaleX")->value() == 100 &&
            field<QSpinBox>(window, "scaleY")->value() == 100 && field<QSpinBox>(window, "scaleZ")->value() == 100,
            "Reset scaling did not restore the defaults");
    artworkSize->setValue(classic ? 125 : 70);
    field<QSpinBox>(window, "scaleX")->setValue(140);
    field<QSpinBox>(window, "scaleY")->setValue(75);
    field<QSpinBox>(window, "scaleZ")->setValue(120);
    args << "--size" << QString::number(artworkSize->value()) << "--scale-x" << "140"
         << "--scale-y" << "75" << "--scale-z" << "120";
    field<QSlider>(window, "yawSlider")->setValue(910);
    field<QSlider>(window, "pitchSlider")->setValue(190);
    field<QSlider>(window, "rollSlider")->setValue(-70);
    require(!field<QCheckBox>(window, "yawAuto")->isChecked() &&
            !field<QCheckBox>(window, "pitchAuto")->isChecked() &&
            field<QDoubleSpinBox>(window, "yaw")->value() == 91 &&
            field<QDoubleSpinBox>(window, "pitch")->value() == 19 &&
            field<QDoubleSpinBox>(window, "roll")->value() == -7, "Angle sliders did not update the numeric controls");
    field<QDoubleSpinBox>(window, "roll")->setValue(-8.5);
    require(field<QSlider>(window, "rollSlider")->value() == -85, "Numeric edit did not update the slider");
    field<QCheckBox>(window, "mirror")->setChecked(true);
    require(!button->isEnabled(), "Export remained available after a render edit");
    waitForPreview(window);
    args << "--mirror" << "--yaw" << "91" << "--pitch" << "19" << "--roll=-8.5";
    button->click();
    require(field<QLabel>(window, "status")->text().startsWith("Exported "), "GUI did not export");
    const auto messages = runCli(cli, args);
    if (stockAmmo)
        require(messages.contains("Ammo: 9 mm") && field<QGroupBox>(window, "ammoCard")->title().contains("9 mm"),
                "Manual stock ammo was not shown in the GUI and CLI");
    if (classic)
        require(messages.contains("Fallback lettering:") && messages.contains('~') &&
                field<QLabel>(window, "lettering")->text().contains('~'), "Fallback lettering was not reported");

    QStringList files{"custom_icon_idle.png", "custom_icon_selected.png", "sprites/custom/ui/custom_icon.spr",
                      "sprites/weapon_custom.txt"};
    if (!classic || stockAmmo)
        files << "custom_icon_ammo.png";
    for (const auto &file : files)
        require(read(QDir(gui).filePath(file)) == read(QDir(command).filePath(file)), "GUI/CLI byte mismatch: " + file);

    const auto first = QDir(gui).filePath(files.front());
    save(first, "preserve until explicitly approved");
    for (const bool replace : {false, true}) {
        const auto respond = [&] {
            for (auto *widget : QApplication::topLevelWidgets())
                if (auto *box = qobject_cast<QMessageBox *>(widget)) {
                    if (!replace) {
                        box->reject();
                    } else {
                        for (auto *candidate : box->buttons())
                            if (box->buttonRole(candidate) == QMessageBox::AcceptRole)
                                candidate->click();
                    }
                }
        };
        QTimer::singleShot(100, &window, respond);
        button->click();
        require(read(first) == (replace ? read(QDir(command).filePath(files.front())) : QByteArray("preserve until explicitly approved")),
                "GUI overwrite confirmation behaved incorrectly");
    }
    require(runCli(cli, args, 1).contains("--overwrite"), "CLI overwrote an existing export without approval");
    args << "--overwrite";
    runCli(cli, args);
    if (classic)
        if (const auto snapshot = qEnvironmentVariable("HUD_TEST_SCREENSHOT"); !snapshot.isEmpty())
            window.grab().save(snapshot);
}

void checkNativeLabel(const hud::Model &model, hud::Settings appearance)
{
    const hud::ExportSettings names{"adrenaline_panel_v3", "weapon_zr_adrenaline_panel_v3", "zombie_riot/hud", true};
    appearance.ammo = false;
    appearance.label = ".";
    const auto background = content(hud::makeBundle(hud::render(model, appearance), names), ".spr");
    appearance.label = "ADRENALINE SHOT";
    const auto wide = hud::render(model, appearance);
    require(wide.fallbackCharacters.isEmpty(), "ADRENALINE SHOT must use stock glyphs");
    const auto bundle = hud::makeBundle(wide, names);
    checkCrops(wide, bundle, "zombie_riot/hud/adrenaline_panel_v3");
    const auto atlas = content(bundle, ".spr");

    for (const bool highResolution : {false, true}) {
        const int width = highResolution ? 170 : 80;
        for (const bool selected : {false, true}) {
            const QPoint origin = highResolution ? QPoint(0, selected ? 45 : 0) : QPoint(selected ? 80 : 0, 90);
            const int top = highResolution ? 32 : 14, bottom = highResolution ? 41 : 18;
            QRect label;
            for (int y = top; y <= bottom; ++y)
                for (int x = 0; x < width; ++x) {
                    const int byte = 830 + 256 * (origin.y() + y) + origin.x() + x;
                    if (int(uchar(atlas[byte])) - int(uchar(background[byte])) > 2)
                        label |= QRect(x, y, 1, 1);
                }
            const int expected = highResolution ? 118 : 57;
            require(label.width() == expected, QString("ADRENALINE SHOT was %1 px at %2 (%3); expected %4 px")
                .arg(label.width()).arg(highResolution ? 640 : 320).arg(selected ? "selected" : "idle").arg(expected));
        }
    }
}

void checkRealModels(const QString &cli, const QDir &root, QTextStream &out)
{
    const auto gamePath = qEnvironmentVariable("HUD_TEST_GOLDSRC");
    if (gamePath.isEmpty())
        return;
    const QDir game(gamePath);
    const auto world = game.filePath("cstrike/models/w_ak47.mdl");
    const auto firstPerson = game.filePath("cstrike/models/v_ak47.mdl");
    const auto external = game.filePath("valve/models/hgrunt.mdl");
    hud::Settings appearance;
    require(!hud::render(*hud::loadModel(world), appearance).idle.isNull(), "World model did not render");
    out << "World model: " << world << Qt::endl;
    const auto held = hud::loadModel(firstPerson);
    const auto full = hud::render(*held, appearance);
    appearance.omitTextures = {"*hand*", "*finger*", "*glove*", "*skin*", "*thumb*"};
    const auto isolated = hud::render(*held, appearance);
    require(full.idle != isolated.idle, "First-person texture filters did not isolate the mesh");
    appearance.omitTextures.clear();
    appearance.sequence = int(hud::modelInfo(*held).sequences.size() - 1);
    appearance.frame = hud::modelInfo(*held).sequences[appearance.sequence].frames / 2;
    require(hud::render(*held, appearance).idle != full.idle, "First-person animation did not change the render");
    out << "First-person model with isolation and animation: " << firstPerson << Qt::endl;
    const auto companion = hud::loadModel(external);
    const auto &sequences = hud::modelInfo(*companion).sequences;
    const auto found = std::find_if(sequences.begin(), sequences.end(), [](const auto &seq) { return seq.group > 0; });
    require(found != sequences.end(), "Expected an external animation group");
    appearance.sequence = int(found - sequences.begin());
    appearance.frame = found->frames / 2;
    require(!hud::render(*companion, appearance).idle.isNull(), "Companion model did not render");
    out << "External texture and animation files: " << external << " (sequence " << found->name << ")" << Qt::endl;

    appearance = {};
    appearance.preset = hud::Preset::Classic;
    appearance.cstrike = game.filePath("cstrike");
    const auto worldModel = hud::loadModel(world);
    appearance.label = "C4";
    const auto stock = hud::render(*worldModel, appearance);
    require(!stock.stockSprites.isEmpty() && stock.fallbackCharacters.isEmpty(), "Stock C4 lettering was not extracted");
    require(stock.ammoSource.startsWith("7.62") && stock.ammo.size() == QSize(24, 24),
            "AK-47 automatic ammo did not select its stock icon");
    const auto ammoAtlas = read(QDir(stock.stockSprites).filePath("640hud7.spr"));
    const int frameOffset = 42 + qFromLittleEndian<quint16>(ammoAtlas.constData() + 40) * 3;
    const int atlasWidth = read32(ammoAtlas, frameOffset + 12);
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 24; ++x) {
            const int entry = 42 + uchar(ammoAtlas[frameOffset + 20 + (72 + y) * atlasWidth + 72 + x]) * 3;
            const int expected = qRound(0.299 * uchar(ammoAtlas[entry]) + 0.587 * uchar(ammoAtlas[entry + 1]) +
                                        0.114 * uchar(ammoAtlas[entry + 2]));
            require(qAlpha(stock.ammo.pixel(x, y)) == expected, "The exported AK-47 ammo differs from its stock crop");
        }
    auto scaled = appearance;
    scaled.artworkSize = 65;
    scaled.axisScale = {130, 80, 120};
    const auto shaped = hud::render(*worldModel, scaled);
    require(shaped.ammo == stock.ammo && shaped.selected != stock.selected,
            "Model scaling changed the stock ammo icon or failed to change the model");
    appearance.label = "E";
    const auto letter = hud::render(*worldModel, appearance);
    int stem = 0;
    for (int x = 8; x < 17; ++x)
        stem = std::max(stem, qAlpha(letter.selected.pixel(x, 35)));
    require(letter.fallbackCharacters.isEmpty() && stem > 140,
            "A faint row in a reused stock letter leaves a gap in the stem");
    const auto adrenaline = game.filePath("cstrike_downloads/models/zombie_riot/w_adrenaline.mdl");
    const auto labelModel = QFileInfo(adrenaline).isFile() ? hud::loadModel(adrenaline) : worldModel;
    checkNativeLabel(*labelModel, appearance);
    checkParity(cli, world, root, hud::Preset::Classic, appearance.cstrike);
    out << "Stock ammo, classic parity and stock lettering verified. ADRENALINE SHOT is 118 px at 640 and 57 px at 320 in both states." << Qt::endl;
}

} // namespace

int main(int argc, char **argv)
{
    hud::prepareQtFonts();
    QApplication app(argc, argv);
    app.setOrganizationName("GoldSrcHudTests");
    QTextStream out(stdout), errors(stderr);
    try {
        require(app.arguments().size() == 2, "Pass the CLI executable to the test");
        const auto cli = app.arguments().at(1);
        require(runCli(cli, {"--help"}).contains("--bodygroup"), "CLI help was not written to stdout");
        require(runCli(cli, {"--version"}).trimmed() == QByteArray("goldsrc-hud ") + hud::productVersion,
                "CLI version did not match the release version");
        require(runCli(cli, {"--invalid-option"}, 1).contains("invalid-option"), "CLI option error was not written to stderr");
        QTemporaryDir temporary;
        require(temporary.isValid(), "Could not create a test directory");
        const QDir root(temporary.path());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, root.filePath("preferences"));
        const auto filename = root.filePath("synth.mdl");
        const auto animfile = root.filePath("synth01.mdl");
        save(filename, modelFile());
        save(animfile, sequenceFile());
        const auto texture = root.filePath("synthT.mdl");
        rejected([&] { hud::loadModel(filename); }, "missing texture companion");
        save(texture, textureFile());

        const auto model = hud::loadModel(filename);
        hud::Settings settings;
        settings.preset = hud::Preset::Transparent;
        settings.yaw = 90;
        settings.pitch = 15;
        const auto tiles = hud::render(*model, settings);
        const hud::ExportSettings names{"check", "weapon_check", "nested/art", true};
        checkCrops(tiles, hud::makeBundle(tiles, names), "nested/art/check");
        auto halfLife = settings;
        halfLife.preset = hud::Preset::HalfLife;
        halfLife.label = "ADRENALINE SHOT";
        halfLife.ammoSource = "model";
        const auto halfLifeTiles = hud::render(*model, halfLife);
        require(halfLifeTiles.stockSprites.isEmpty() && halfLifeTiles.fallbackCharacters.isEmpty(),
                "Half-Life Panel unexpectedly used Counter-Strike lettering");
        require(qAlpha(halfLifeTiles.selected.pixel(2, 3)) > qAlpha(halfLifeTiles.idle.pixel(2, 3)) &&
                qAlpha(halfLifeTiles.selected.pixel(0, 0)) == 0 && halfLifeTiles.selected != tiles.selected,
                "Half-Life Panel is missing its selection contrast or has a clipped edge");
        checkCrops(halfLifeTiles, hud::makeBundle(halfLifeTiles, names), "nested/art/check");
        auto resized = settings;
        resized.artworkSize = 55;
        const auto smaller = hud::render(*model, resized);
        require(smaller.selected.size() == tiles.selected.size() && smaller.ammo.size() == tiles.ammo.size() &&
                alphaBounds(smaller.selected).width() < alphaBounds(tiles.selected).width() &&
                alphaBounds(smaller.ammo).width() < alphaBounds(tiles.ammo).width(),
                "Resizing did not change the artwork inside the original crops");
        checkCrops(smaller, hud::makeBundle(smaller, names), "nested/art/check");
        resized.artworkSize = 151;
        rejected([&] { hud::render(*model, resized); }, "Artwork size");
        require(tiles.ammoSource == "Model silhouette", "A custom model without a stock match did not use its silhouette");
        for (int axis = 0; axis < 3; ++axis) {
            auto scaled = settings;
            scaled.axisScale[axis] = 160;
            const auto shaped = hud::render(*model, scaled);
            require(shaped.selected != tiles.selected && shaped.selected.size() == tiles.selected.size(),
                    "An individual axis did not affect the model inside the existing crop");
        }
        auto invalidAxis = settings;
        invalidAxis.axisScale[0] = 0;
        rejected([&] { hud::render(*model, invalidAxis); }, "Model axis scale");
        auto sideView = settings;
        sideView.yaw = 90;
        sideView.pitch = 0;
        sideView.roll = 0;
        const auto original = hud::render(*model, sideView);
        const auto originalSize = alphaBounds(original.selected).size();
        const auto originalAmmo = alphaBounds(original.ammo).size();
        const auto withinRounding = [](int measured, double expected) { return std::abs(measured - expected) <= 2; };
        sideView.axisScale = {50, 50, 50};
        const auto half = hud::render(*model, sideView);
        const auto halfSize = alphaBounds(half.selected).size();
        const auto halfAmmo = alphaBounds(half.ammo).size();
        require(withinRounding(halfSize.width(), originalSize.width() / 2.0) &&
                withinRounding(halfSize.height(), originalSize.height() / 2.0) &&
                withinRounding(halfAmmo.width(), originalAmmo.width() / 2.0) &&
                withinRounding(halfAmmo.height(), originalAmmo.height() / 2.0),
                "Fitting cancelled uniform axis scaling on the model or its ammo silhouette");
        sideView.axisScale = {50, 100, 100};
        const auto narrow = alphaBounds(hud::render(*model, sideView).selected).size();
        require(withinRounding(narrow.width(), originalSize.width() / 2.0) &&
                withinRounding(narrow.height(), originalSize.height()), "X scaling changed the height in a side view");
        sideView.axisScale = {100, 100, 50};
        const auto low = alphaBounds(hud::render(*model, sideView).selected).size();
        require(withinRounding(low.width(), originalSize.width()) &&
                withinRounding(low.height(), originalSize.height() / 2.0), "Z scaling changed the width in a side view");
        sideView.artworkSize = 50;
        const auto combined = alphaBounds(hud::render(*model, sideView).selected).size();
        require(withinRounding(combined.width(), low.width() / 2.0) &&
                withinRounding(combined.height(), low.height() / 2.0), "Overall and axis scales did not combine");
        sideView.axisScale = {200, 200, 200};
        sideView.artworkSize = 150;
        const auto fitted = hud::render(*model, sideView);
        require(fitted.artworkLimited && fitted.selected.size() == tiles.selected.size(),
                "An oversized model did not report being fitted within the HUD crop");
        settings.ammo = false;
        const auto noAmmo = hud::render(*model, settings);
        checkCrops(noAmmo, hud::makeBundle(noAmmo, names), "nested/art/check");
        const auto noList = hud::makeBundle(noAmmo, {"check", {}, {}, false});
        require(noList.size() == 3, "Unexpected optional bundle artifacts");
        auto lettering = settings;
        lettering.preset = hud::Preset::Classic;
        lettering.label = "~";
        const auto punctuation = hud::render(*model, lettering);
        const int outside = qAlpha(punctuation.selected.pixel(1, 22));
        const int edge = qAlpha(punctuation.selected.pixel(2, 22));
        require(outside > qAlpha(punctuation.idle.pixel(1, 22)) && outside < edge,
                "The classic selection glow is missing or has no falloff");
        for (const auto &tile : {punctuation.idle, punctuation.selected}) {
            for (int x = 0; x < tile.width(); ++x)
                require(qAlpha(tile.pixel(x, 0)) == 0 && qAlpha(tile.pixel(x, tile.height() - 1)) == 0,
                        "The classic panel glow reaches a horizontal crop edge");
            for (int y = 0; y < tile.height(); ++y)
                require(qAlpha(tile.pixel(0, y)) == 0 && qAlpha(tile.pixel(tile.width() - 1, y)) == 0,
                        "The classic panel glow reaches a vertical crop edge");
        }
        int sampledEdges = 0;
        for (int y = 10; y < 25; ++y) {
            for (int x = 20; x < 155; ++x) {
                const int outline = qAlpha(punctuation.selected.pixel(x, y));
                if (outline < 145)
                    continue;
                const int adjacent = qAlpha(punctuation.selected.pixel(x + 1, y));
                const int inside = qAlpha(punctuation.selected.pixel(x + 2, y));
                if (inside >= 165) {
                    require(adjacent + 40 >= outline, "A dark gap separates the weapon outline from the model");
                    ++sampledEdges;
                }
                break;
            }
        }
        require(sampledEdges > 0, "The fixture did not expose a weapon edge");
        checkCrops(punctuation, hud::makeBundle(punctuation, names), "nested/art/check");
        int visibleRows = 0;
        for (int y = 33; y < 41; ++y) {
            bool lit = false;
            for (int x = 8; x < 28; ++x)
                lit |= qAlpha(punctuation.selected.pixel(x, y)) > 160;
            visibleRows += lit;
        }
        require(punctuation.fallbackCharacters == "~" && visibleRows > 0 && visibleRows <= 5,
                "Fallback punctuation is missing or stretched to letter height");
        lettering.artworkSize = 150;
        const auto shortLabel = hud::render(*model, lettering);
        lettering.label = QString(32, QChar('M'));
        const auto wideLabel = hud::render(*model, lettering);
        const QRect artworkBand(35, 3, 129, 26);
        require(shortLabel.selected.copy(artworkBand) != wideLabel.selected.copy(artworkBand),
                "An overlapping icon did not move or shrink to give the label room");
        rejected([&] { hud::makeBundle(tiles, {"check", "weapon_check", "../escape", true}); }, "relative sprite folders");
        settings.frame = 1;
        require(hud::render(*model, settings).idle != tiles.idle, "External animation frame did not change the pose");
        settings.hiddenTextures = {0};
        rejected([&] { hud::render(*model, settings); }, "No visible mesh");
        settings.hiddenTextures.clear();
        settings.hiddenParts = {0};
        rejected([&] { hud::render(*model, settings); }, "No visible mesh");
        settings.hiddenParts.clear();

        require(QFile::remove(animfile), "Could not remove test animation fixture");
        rejected([&] { hud::render(*model, settings); }, "missing animation companion");
        auto badAnimation = sequenceFile();
        badAnimation[89] = 0;
        save(animfile, badAnimation);
        rejected([&] { hud::render(*model, settings); }, "invalid animation run");
        save(animfile, sequenceFile());
        const auto invalid = root.filePath("invalid.mdl");
        save(invalid, "IDST");
        rejected([&] { hud::loadModel(invalid); }, "unsupported file size");
        auto broken = modelFile();
        put32(broken, 72, 2000000000);
        save(invalid, broken);
        rejected([&] { hud::loadModel(invalid); }, "invalid declared file length");
        broken = modelFile();
        put32(broken, 144, 2000000000);
        save(invalid, broken);
        rejected([&] { hud::loadModel(invalid); }, "bone table is outside the file");
        broken = modelFile();
        save(root.filePath("invalidT.mdl"), textureFile());
        put16(broken, 1018, 17);
        save(invalid, broken);
        rejected([&] { hud::loadModel(invalid); }, "invalid vertex or normal");
        require(runCli(cli, {invalid, "--inspect"}, 1).contains("invalid vertex"), "CLI malformed-file error missing");
        out << "Malformed input, companion handling, classic glow and resized atlas crops verified." << Qt::endl;
        checkRecentModels(filename, root);
        out << "Model drag-and-drop and persisted Recents verified." << Qt::endl;
        checkProjects(filename, root);
        out << "Saved project settings, both HUD preview resolutions and exact sprite exports verified." << Qt::endl;
        checkParity(cli, filename, root, hud::Preset::Transparent);
        checkParity(cli, filename, root, hud::Preset::HalfLife);
        out << "Transparent and Half-Life GUI/CLI byte parity, stale preview gating and overwrite confirmation verified." << Qt::endl;
        if (qEnvironmentVariableIsSet("HUD_TEST_GOLDSRC")) {
            checkRealModels(cli, root, out);
        } else {
            checkParity(cli, filename, root, hud::Preset::Classic);
            out << "Classic GUI/CLI byte parity verified." << Qt::endl;
        }
        return 0;
    } catch (const std::exception &error) {
        errors << error.what() << Qt::endl;
        return 1;
    }
}
