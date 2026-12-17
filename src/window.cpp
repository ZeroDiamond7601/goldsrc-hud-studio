#include "window.h"
#include "hud.h"
#include "version.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QtConcurrentRun>
#include <cmath>

namespace {

constexpr int recentLimit = 12;
constexpr auto recentKey = "recentModels";
// Keep the original settings namespace so the rename preserves Recents.
constexpr auto preferencesApp = "GoldSrc HUD Generator";
constexpr QRgb previewBackground = qRgb(22, 27, 27);
const QColor counterStrikeTint(233, 189, 82);
const QColor halfLifeTint(233, 144, 43);

bool isProject(const QString &path)
{
    return QFileInfo(path).suffix().compare("hudproj", Qt::CaseInsensitive) == 0;
}

QString droppedFile(const QMimeData *data)
{
    if (!data || !data->hasUrls())
        return {};
    const auto urls = data->urls();
    if (urls.size() != 1 || !urls.front().isLocalFile())
        return {};
    const QFileInfo info(urls.front().toLocalFile());
    if ((isProject(info.fileName()) || info.suffix().compare("mdl", Qt::CaseInsensitive) == 0) && info.isFile())
        return info.absoluteFilePath();
    return {};
}

class IconView : public QWidget {
public:
    explicit IconView(bool miniature = false) : limit(miniature ? 4 : 3)
    {
        setMinimumHeight(miniature ? 82 : 105);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setAccessibleName(miniature ? "Ammo preview" : "Weapon icon preview");
    }

    void setImage(const QImage &next, const QColor &tint = {}, bool nativeSize = true)
    {
        image = next;
        setAccessibleDescription(image.isNull() ? QString() : QString("%1 × %2 px").arg(image.width()).arg(image.height()));
        tinted = tint.isValid();
        actualSize = nativeSize;
        if (tinted && !image.isNull()) {
            image = image.convertToFormat(QImage::Format_ARGB32);
            for (int y = 0; y < image.height(); ++y) {
                auto *pixels = reinterpret_cast<QRgb *>(image.scanLine(y));
                for (int x = 0; x < image.width(); ++x) {
                    const int alpha = qAlpha(pixels[x]);
                    pixels[x] = qRgb(qRed(previewBackground) + tint.red() * alpha / 255,
                                     qGreen(previewBackground) + tint.green() * alpha / 255,
                                     qBlue(previewBackground) + tint.blue() * alpha / 255);
                }
            }
        }
        update();
    }

    void setPending(bool value)
    {
        pending = value;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor::fromRgb(previewBackground));
        if (image.isNull()) {
            painter.setPen(QColor("#a0aeab"));
            painter.drawText(rect(), Qt::AlignCenter, limit == 4 ? "No ammo icon" : "No preview yet");
            return;
        }
        const double density = devicePixelRatioF();
        const auto enlarged = image.size().scaled((this->size() - QSize(16, 16)).boundedTo(image.size() * limit),
                                                  Qt::KeepAspectRatio);
        const QSizeF size = actualSize ? QSizeF(image.size()) / density : QSizeF(enlarged);
        const QRectF destination(QPointF(std::floor((width() - size.width()) * density / 2) / density,
                                        std::floor((height() - size.height()) * density / 2) / density), size);
        if (!tinted) {
            painter.save();
            painter.setClipRect(destination);
            for (int y = 0; y < destination.height(); y += 10)
                for (int x = 0; x < destination.width(); x += 10)
                    painter.fillRect(QRectF(destination.x() + x, destination.y() + y, 10, 10),
                                     QColor((x / 10 + y / 10) % 2 ? "#303b3a" : "#26302f"));
            painter.restore();
        }
        painter.setOpacity(pending ? 0.42 : 1);
        painter.drawImage(destination, image);
    }

private:
    int limit;
    bool tinted = false, pending = false, actualSize = true;
    QImage image;
};

struct AngleControl {
    QDoubleSpinBox *value;
    QCheckBox *automatic;
    QSlider *slider;

    static constexpr int stepsPerDegree = 10;

    void showAutomaticValue(double degrees) const
    {
        const QSignalBlocker blockSpin(value), blockSlider(slider);
        value->setValue(degrees);
        slider->setValue(qRound(degrees * stepsPerDegree));
    }
};

AngleControl angle(QFormLayout *layout, const QString &name, bool autoAvailable, double initial = 0)
{
    auto *container = new QWidget;
    auto *row = new QHBoxLayout(container);
    row->setContentsMargins(0, 0, 0, 0);
    auto *value = new QDoubleSpinBox;
    value->setObjectName(name.toLower());
    value->setRange(-360, 360);
    value->setSuffix("°");
    value->setSingleStep(5);
    value->setValue(initial);
    value->setMaximumWidth(91);
    auto *slider = new QSlider(Qt::Horizontal);
    slider->setObjectName(name.toLower() + "Slider");
    slider->setAccessibleName(name + " angle");
    slider->setRange(-360 * AngleControl::stepsPerDegree, 360 * AngleControl::stepsPerDegree);
    slider->setSingleStep(AngleControl::stepsPerDegree);
    slider->setPageStep(15 * AngleControl::stepsPerDegree);
    slider->setValue(qRound(initial * AngleControl::stepsPerDegree));
    row->addWidget(slider, 1);
    row->addWidget(value);
    QCheckBox *automatic = nullptr;
    if (autoAvailable) {
        automatic = new QCheckBox("Auto");
        automatic->setObjectName(name.toLower() + "Auto");
        automatic->setChecked(true);
        value->setEnabled(false);
        QObject::connect(automatic, &QCheckBox::toggled, value, &QWidget::setDisabled);
        row->addWidget(automatic);
    }
    QObject::connect(value, &QDoubleSpinBox::valueChanged, slider, [slider](double degrees) {
        const QSignalBlocker blocker(slider);
        slider->setValue(qRound(degrees * AngleControl::stepsPerDegree));
    });
    QObject::connect(slider, &QSlider::valueChanged, value, [value, automatic](int step) {
        if (automatic)
            automatic->setChecked(false);
        value->setValue(double(step) / AngleControl::stepsPerDegree);
    });
    layout->addRow(name, container);
    return {value, automatic, slider};
}

QSpinBox *percentControl(QFormLayout *form, const QString &title, const QString &name, int minimum, int maximum)
{
    auto *container = new QWidget;
    auto *row = new QHBoxLayout(container);
    row->setContentsMargins(0, 0, 0, 0);
    auto *slider = new QSlider(Qt::Horizontal);
    slider->setObjectName(name + "Slider");
    slider->setAccessibleName(title);
    slider->setRange(minimum, maximum);
    slider->setPageStep(10);
    slider->setValue(100);
    auto *value = new QSpinBox;
    value->setObjectName(name);
    value->setRange(minimum, maximum);
    value->setSuffix("%");
    value->setValue(slider->value());
    row->addWidget(slider, 1);
    row->addWidget(value);
    form->addRow(title, container);
    QObject::connect(slider, &QSlider::valueChanged, value, &QSpinBox::setValue);
    QObject::connect(value, &QSpinBox::valueChanged, slider, &QSlider::setValue);
    return value;
}

QLabel *label(const QString &text, const char *role = "")
{
    auto *widget = new QLabel(text);
    widget->setTextFormat(Qt::PlainText);
    widget->setWordWrap(true);
    widget->setProperty("role", role);
    return widget;
}

QFormLayout *section(QVBoxLayout *parent, const QString &title)
{
    auto *group = new QGroupBox(title);
    auto *form = new QFormLayout(group);
    form->setContentsMargins(12, 13, 12, 12);
    form->setVerticalSpacing(8);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    parent->addWidget(group);
    return form;
}

QLineEdit *pathRow(QFormLayout *form, const QString &caption, const QString &button,
                   const std::function<void(QLineEdit *)> &choose)
{
    auto *container = new QWidget;
    auto *row = new QHBoxLayout(container);
    row->setContentsMargins(0, 0, 0, 0);
    auto *field = new QLineEdit;
    auto *browse = new QPushButton(button);
    row->addWidget(field, 1);
    row->addWidget(browse);
    form->addRow(caption, container);
    QObject::connect(browse, &QPushButton::clicked, field, [field, choose] { choose(field); });
    return field;
}

struct RenderedPreview {
    hud::Tiles tiles;
    QByteArray sprite;
    std::array<hud::SpriteCrops, 2> crops;
    hud::Preset preset = hud::defaultPreset;
};

struct WorkResult {
    quint64 revision, context;
    std::shared_ptr<const hud::Model> model;
    RenderedPreview preview;
    QString error;
};

} // namespace

struct HudWindow::Ui {
    explicit Ui(HudWindow *window);
    void open(const QString &path);
    bool save(const QString &filename);
    bool saveAs();
    bool confirmClose();
    hud::Project project() const;
    void applyProjectControls(const hud::Project &project);
    void openRecent();
    void populateRecents();
    void rememberModel();
    void schedule(bool immediate = false);
    void begin();
    void done();
    void showPreview(bool pending = false);
    void populate();
    void showVariants();
    void updateFrame();
    void updateExport();
    void exportBundle();
    hud::Settings settings() const;

    HudWindow *window;
    QTimer debounce;
    QFutureWatcher<WorkResult> worker;
    bool busy = false, configuring = false, current = false;
    quint64 revision = 0, previewContext = 0;
    QString path, projectPath;
    std::optional<hud::Project> savedProject;
    hud::Settings modelSettings;
    std::shared_ptr<const hud::Model> model;
    RenderedPreview preview;
    QMap<int, int> choices;
    QLabel *modelName, *sourceDetails, *status, *lettering, *viewDetails, *recentEmpty, *scaleLimit;
    QTabWidget *tabs;
    QComboBox *skin, *sequence, *variant, *preset, *ammoSource, *resolution;
    QSpinBox *frame, *artworkSize;
    std::array<QSpinBox *, 3> axisScale;
    QCheckBox *mirror, *ammo, *weaponList, *actualSize;
    AngleControl yaw, pitch, roll;
    QListWidget *parts, *textures, *recentModels;
    QLineEdit *text, *sprite, *weapon, *spritePath, *cstrike, *output;
    QPushButton *exportButton, *openRecentButton;
    QAction *saveAction, *saveAsAction;
    QGroupBox *ammoCard;
    IconView *idleView, *selectedView, *ammoView;
};

HudWindow::Ui::Ui(HudWindow *window) : window(window)
{
    auto *root = new QWidget;
    auto *outer = new QVBoxLayout(root);
    outer->setContentsMargins(18, 15, 18, 14);
    outer->setSpacing(13);
    auto *header = new QHBoxLayout;
    header->addWidget(label(hud::productName, "title"), 1);
    auto *openButton = new QPushButton("Open…");
    openButton->setShortcut(QKeySequence::Open);
    header->addWidget(openButton);
    auto *projectButton = new QPushButton("Project");
    auto *projectMenu = new QMenu(projectButton);
    saveAction = projectMenu->addAction("Save project", QKeySequence::Save, window, [this] {
        if (projectPath.isEmpty())
            saveAs();
        else
            save(projectPath);
    });
    saveAsAction = projectMenu->addAction("Save project as…", QKeySequence::SaveAs, window, [this] { saveAs(); });
    window->addActions({saveAction, saveAsAction});
    saveAction->setEnabled(false);
    saveAsAction->setEnabled(false);
    projectButton->setMenu(projectMenu);
    header->addWidget(projectButton);
    outer->addLayout(header);

    auto *splitter = new QSplitter;
    splitter->setChildrenCollapsible(false);
    tabs = new QTabWidget;
    tabs->setObjectName("controlTabs");
    tabs->setMinimumWidth(325);
    const auto addTab = [&](const QString &title) {
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto *content = new QWidget;
        auto *layout = new QVBoxLayout(content);
        layout->setContentsMargins(0, 6, 9, 2);
        layout->setSpacing(11);
        scroll->setWidget(content);
        tabs->addTab(scroll, title);
        return layout;
    };
    auto *controlLayout = addTab("Model");
    auto *viewLayout = addTab("View");
    auto *hudLayout = addTab("HUD");
    auto *outputLayout = addTab("Export");
    auto *recentLayout = addTab("Recents");
    splitter->addWidget(tabs);

    recentEmpty = label("Recent models and projects will appear here.", "muted");
    recentModels = new QListWidget;
    recentModels->setObjectName("recentModels");
    recentModels->setAccessibleName("Recently opened models and projects");
    recentModels->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    recentModels->setTextElideMode(Qt::ElideMiddle);
    openRecentButton = new QPushButton("Open selected");
    openRecentButton->setObjectName("openRecent");
    recentLayout->addWidget(recentEmpty);
    recentLayout->addWidget(recentModels, 1);
    recentLayout->addWidget(openRecentButton);
    recentLayout->addStretch();

    auto *modelForm = section(controlLayout, "Model");
    modelName = label("Open or drop a GoldSrc model or HUD project.", "muted");
    modelForm->addRow(modelName);
    sourceDetails = label({}, "muted");
    sourceDetails->hide();
    modelForm->addRow(sourceDetails);
    skin = new QComboBox;
    skin->setObjectName("skin");
    sequence = new QComboBox;
    sequence->setObjectName("sequence");
    sequence->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    frame = new QSpinBox;
    frame->setObjectName("frame");
    frame->setRange(0, 0);
    modelForm->addRow("Skin", skin);
    modelForm->addRow("Sequence", sequence);
    modelForm->addRow("Frame", frame);

    auto *viewForm = section(viewLayout, "Orientation");
    yaw = angle(viewForm, "Yaw", true);
    pitch = angle(viewForm, "Pitch", true);
    roll = angle(viewForm, "Roll", false, 8);
    mirror = new QCheckBox("Mirror horizontally");
    mirror->setObjectName("mirror");
    auto *reset = new QPushButton("Reset angles");
    auto *viewActions = new QWidget;
    auto *viewActionLayout = new QHBoxLayout(viewActions);
    viewActionLayout->setContentsMargins(0, 0, 0, 0);
    viewActionLayout->addWidget(mirror, 1);
    viewActionLayout->addWidget(reset);
    viewForm->addRow(viewActions);
    auto *scaleForm = section(viewLayout, "Scaling");
    scaleForm->addRow(label("Overall controls the icon size. X, Y, and Z change the model’s proportions.", "muted"));
    artworkSize = percentControl(scaleForm, "Overall", "artworkSize", hud::minArtworkSize, hud::maxArtworkSize);
    axisScale = {
        percentControl(scaleForm, "X axis", "scaleX", hud::minAxisScale, hud::maxAxisScale),
        percentControl(scaleForm, "Y axis", "scaleY", hud::minAxisScale, hud::maxAxisScale),
        percentControl(scaleForm, "Z axis", "scaleZ", hud::minAxisScale, hud::maxAxisScale),
    };
    auto *resetScale = new QPushButton("Reset scaling");
    resetScale->setObjectName("resetScale");
    scaleForm->addRow(resetScale);
    scaleLimit = label("Artwork fitted to the available HUD space.", "muted");
    scaleLimit->hide();
    scaleForm->addRow(scaleLimit);
    viewLayout->addStretch();

    auto *meshForm = section(controlLayout, "Mesh isolation");
    parts = new QListWidget;
    parts->setObjectName("parts");
    parts->setAccessibleName("Visible body parts");
    parts->setMaximumHeight(82);
    variant = new QComboBox;
    variant->setObjectName("variant");
    variant->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    textures = new QListWidget;
    textures->setObjectName("textures");
    textures->setAccessibleName("Visible textures");
    textures->setMaximumHeight(111);
    meshForm->addRow("Body parts", parts);
    meshForm->addRow("Variant", variant);
    meshForm->addRow("Textures", textures);

    controlLayout->addStretch();
    auto *tileForm = section(hudLayout, "Icon style");
    preset = new QComboBox;
    preset->setObjectName("preset");
    preset->addItem("Counter-Strike Panel", int(hud::Preset::Classic));
    preset->addItem("Half-Life Panel", int(hud::Preset::HalfLife));
    preset->addItem("Transparent Icon", int(hud::Preset::Transparent));
    preset->setCurrentIndex(preset->findData(int(modelSettings.preset)));
    text = new QLineEdit;
    text->setObjectName("label");
    text->setToolTip("Label for the weapon panel. Leave blank to use the model name.");
    tileForm->addRow("Preset", preset);
    tileForm->addRow("Label", text);
    auto *ammoForm = section(hudLayout, "Ammo");
    ammo = new QCheckBox("Include ammo icon");
    ammo->setObjectName("ammo");
    ammo->setChecked(true);
    ammoSource = new QComboBox;
    ammoSource->setObjectName("ammoSource");
    ammoSource->addItem("Auto · Match weapon model", "auto");
    ammoSource->addItem("Model silhouette", "model");
    for (const auto &[id, title] : hud::stockAmmoChoices())
        ammoSource->addItem(title, id);
    ammoSource->setToolTip("Auto uses stock CS 1.6 ammo for recognized guns. Choose a stock type for custom models.");
    ammoForm->addRow(ammo);
    ammoForm->addRow("Source", ammoSource);
    auto *assetForm = section(hudLayout, "Counter-Strike assets");
    cstrike = pathRow(assetForm, "CS install", "Browse…", [window](QLineEdit *field) {
        const auto directory = QFileDialog::getExistingDirectory(window, "Locate Counter-Strike", field->text());
        if (!directory.isEmpty())
            field->setText(QDir::toNativeSeparators(directory));
    });
    cstrike->setObjectName("cstrike");
    cstrike->setPlaceholderText("Detect from Steam");
    cstrike->setToolTip("Select the Half-Life, cstrike, or sprites folder.");
    hudLayout->addStretch();

    auto *exportForm = section(outputLayout, "Export bundle");
    sprite = new QLineEdit;
    sprite->setObjectName("sprite");
    spritePath = new QLineEdit;
    spritePath->setObjectName("spritePath");
    spritePath->setPlaceholderText("e.g. custom/weapons");
    spritePath->setToolTip("Optional subfolder under sprites/.");
    weapon = new QLineEdit;
    weapon->setObjectName("weapon");
    weaponList = new QCheckBox("Include weapon-list TXT");
    weaponList->setObjectName("weaponList");
    weaponList->setChecked(true);
    exportForm->addRow("Sprite name", sprite);
    exportForm->addRow("Sprite folder", spritePath);
    exportForm->addRow("Weapon-list name", weapon);
    exportForm->addRow(weaponList);
    output = pathRow(exportForm, "Save to", "Browse…", [window](QLineEdit *field) {
        const auto initial = field->text().isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                                                     : field->text();
        const auto directory = QFileDialog::getExistingDirectory(window, "Choose export folder", initial);
        if (!directory.isEmpty())
            field->setText(QDir::toNativeSeparators(directory));
    });
    output->setObjectName("output");
    output->setPlaceholderText("Choose an export folder");
    outputLayout->addStretch();

    auto *preview = new QWidget;
    auto *previewLayout = new QVBoxLayout(preview);
    previewLayout->setContentsMargins(9, 1, 0, 0);
    previewLayout->setSpacing(11);
    auto *previewToolbar = new QHBoxLayout;
    previewToolbar->addWidget(label("Sprite preview", "heading"), 1);
    resolution = new QComboBox;
    resolution->setObjectName("hudResolution");
    resolution->setAccessibleName("HUD resolution");
    resolution->addItem("320 HUD", 320);
    resolution->addItem("640 HUD", 640);
    resolution->setCurrentIndex(1);
    actualSize = new QCheckBox("Actual size");
    actualSize->setObjectName("previewActualSize");
    actualSize->setChecked(true);
    previewToolbar->addWidget(resolution);
    previewToolbar->addWidget(actualSize);
    previewLayout->addLayout(previewToolbar);
    viewDetails = label({}, "muted");
    viewDetails->hide();
    previewLayout->addWidget(viewDetails);
    auto card = [&](const QString &title, IconView *&view, bool small = false) {
        auto *group = new QGroupBox(title);
        auto *layout = new QVBoxLayout(group);
        layout->setContentsMargins(10, 10, 10, 10);
        view = new IconView(small);
        view->setObjectName(title.toLower() + "Preview");
        view->setAccessibleName(title + " icon preview");
        layout->addWidget(view);
        previewLayout->addWidget(group, small ? 1 : 2);
        return group;
    };
    card("Idle", idleView);
    card("Selected", selectedView);
    ammoCard = card("Ammo", ammoView, true);
    ammoCard->setObjectName("ammoCard");
    lettering = label({}, "muted");
    lettering->setObjectName("lettering");
    lettering->hide();
    previewLayout->addWidget(lettering);
    splitter->addWidget(preview);
    splitter->setSizes({389, 590});
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    outer->addWidget(splitter, 1);

    auto *footer = new QHBoxLayout;
    status = label("Open a model to generate a preview.", "muted");
    status->setObjectName("status");
    footer->addWidget(status, 1);
    exportButton = new QPushButton("Export bundle");
    exportButton->setObjectName("exportButton");
    exportButton->setProperty("primary", true);
    exportButton->setEnabled(false);
    footer->addWidget(exportButton);
    outer->addLayout(footer);
    window->setCentralWidget(root);
    window->resize(1040, 825);
    window->setMinimumSize(740, 660);
    window->setWindowTitle(hud::productName);
    window->setStyleSheet(R"(
        QMainWindow, QDialog, QScrollArea, QScrollArea > QWidget > QWidget { background: #202626; }
        QWidget { color: #ecf0ed; font-family: 'Segoe UI'; font-size: 13px; }
        QToolTip { color: #ecf0ed; background: #293232; border: 1px solid #526360; padding: 3px; }
        QLabel[role="title"] { font-size: 25px; font-weight: 650; }
        QLabel[role="heading"] { font-size: 19px; font-weight: 600; }
        QLabel[role="muted"] { color: #aebebb; }
        QTabWidget::pane { border: 0; border-top: 1px solid #3c4948; }
        QTabBar::tab { background: #293232; padding: 6px 11px; margin-right: 3px;
                       border: 1px solid #3c4948; border-bottom: 0; }
        QTabBar::tab:selected { background: #364241; border-top: 2px solid #efb783; }
        QGroupBox { background: #293232; border: 1px solid #3c4948; border-radius: 7px;
                    margin-top: 12px; padding-top: 6px; font-weight: 600; }
        QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 5px; color: #ecf0ed; }
        QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QListWidget {
            background: #1c2222; border: 1px solid #485756; border-radius: 4px; padding: 4px;
            selection-background-color: #536963; }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QListWidget:focus {
            border-color: #efb783; }
        QAbstractItemView { background: #232a2a; selection-background-color: #536963; }
        QListWidget::item { padding: 2px 3px; }
        QSlider::groove:horizontal { background: #485756; height: 4px; border-radius: 2px; }
        QSlider::handle:horizontal { background: #efb783; width: 12px; margin: -4px 0; border-radius: 6px; }
        QSlider::handle:horizontal:hover, QSlider::handle:horizontal:focus { background: #ffce9d; }
        QPushButton { background: #364241; border: 1px solid #526360; border-radius: 5px; padding: 6px 12px; }
        QPushButton:hover { background: #435452; }
        QPushButton:focus { border-color: #efb783; }
        QPushButton[primary="true"] { background: #efb783; border-color: #efb783; color: #241c16;
                                      font-weight: 650; padding: 8px 17px; }
        QPushButton[primary="true"]:hover { background: #ffce9d; }
        QPushButton:disabled, QPushButton[primary="true"]:disabled, QLineEdit:disabled,
        QComboBox:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled { background: #29302f; color: #899693;
                                                                      border-color: #3b4846; }
        QSplitter::handle { background: #394644; width: 3px; }
    )");

    debounce.setSingleShot(true);
    QObject::connect(&debounce, &QTimer::timeout, window, [this] { begin(); });
    QObject::connect(&worker, &QFutureWatcher<WorkResult>::finished, window, [this] { done(); });
    QObject::connect(openButton, &QPushButton::clicked, window, [this] {
        const auto selected = QFileDialog::getOpenFileName(this->window, "Open model or project",
            path.isEmpty() ? QString() : QFileInfo(projectPath.isEmpty() ? path : projectPath).absolutePath(),
            "Models and projects (*.mdl *.hudproj);;HUD projects (*.hudproj);;Studio models (*.mdl)");
        if (!selected.isEmpty())
            open(selected);
    });
    QObject::connect(resolution, &QComboBox::currentIndexChanged, window, [this] { showPreview(!current); });
    QObject::connect(actualSize, &QCheckBox::toggled, window, [this] { showPreview(!current); });
    QObject::connect(recentModels, &QListWidget::currentItemChanged, window, [this](QListWidgetItem *item) {
        openRecentButton->setEnabled(item && item->flags().testFlag(Qt::ItemIsEnabled));
    });
    QObject::connect(recentModels, &QListWidget::itemActivated, window, [this] { openRecent(); });
    QObject::connect(openRecentButton, &QPushButton::clicked, window, [this] { openRecent(); });
    QObject::connect(tabs, &QTabWidget::currentChanged, window, [this](int index) {
        if (const auto *page = tabs->widget(index); page && page->isAncestorOf(recentModels))
            populateRecents();
    });
    for (const auto control : {yaw, pitch, roll}) {
        QObject::connect(control.value, &QDoubleSpinBox::valueChanged, window, [this] { schedule(true); });
        if (control.automatic)
            QObject::connect(control.automatic, &QCheckBox::toggled, window, [this] { schedule(true); });
    }
    QObject::connect(reset, &QPushButton::clicked, window, [this] {
        yaw.automatic->setChecked(true);
        pitch.automatic->setChecked(true);
        roll.value->setValue(8);
        mirror->setChecked(false);
    });
    QObject::connect(artworkSize, &QSpinBox::valueChanged, window, [this] { schedule(true); });
    for (auto *scale : axisScale)
        QObject::connect(scale, &QSpinBox::valueChanged, window, [this] { schedule(true); });
    QObject::connect(resetScale, &QPushButton::clicked, window, [this] {
        artworkSize->setValue(100);
        for (auto *scale : axisScale)
            scale->setValue(100);
    });
    QObject::connect(mirror, &QCheckBox::toggled, window, [this] { schedule(); });
    QObject::connect(ammo, &QCheckBox::toggled, window, [this](bool enabled) {
        ammoCard->setVisible(enabled);
        ammoSource->setEnabled(enabled);
        schedule();
    });
    QObject::connect(ammoSource, &QComboBox::currentIndexChanged, window, [this] { schedule(); });
    QObject::connect(skin, &QComboBox::currentIndexChanged, window, [this] { schedule(); });
    QObject::connect(sequence, &QComboBox::currentIndexChanged, window, [this] { updateFrame(); schedule(); });
    QObject::connect(frame, &QSpinBox::valueChanged, window, [this] { schedule(); });
    QObject::connect(parts, &QListWidget::currentRowChanged, window, [this] { showVariants(); });
    for (auto *list : {parts, textures})
        QObject::connect(list, &QListWidget::itemChanged, window, [this] { schedule(); });
    QObject::connect(variant, &QComboBox::currentIndexChanged, window, [this](int index) {
        if (parts->currentRow() >= 0 && index >= 0) {
            choices.insert(parts->currentRow(), index);
            schedule();
        }
    });
    QObject::connect(preset, &QComboBox::currentIndexChanged, window, [this] {
        text->setEnabled(preset->currentData().toInt() != int(hud::Preset::Transparent));
        schedule();
    });
    for (auto *field : {text, cstrike})
        QObject::connect(field, &QLineEdit::textChanged, window, [this] { schedule(); });
    QObject::connect(output, &QLineEdit::textChanged, window, [this] { updateExport(); });
    QObject::connect(weaponList, &QCheckBox::toggled, weapon, &QWidget::setEnabled);
    QObject::connect(exportButton, &QPushButton::clicked, window, [this] { exportBundle(); });
    populate();
    populateRecents();
}

void HudWindow::Ui::open(const QString &filename)
{
    const auto document = QFileInfo(filename).absoluteFilePath();
    std::optional<hud::Project> loaded;
    if (isProject(document)) {
        try {
            loaded = hud::loadProject(document);
        } catch (const std::exception &error) {
            status->setText(QString::fromUtf8(error.what()));
            return;
        }
    }
    if (!confirmClose())
        return;
    path = loaded ? loaded->modelPath : document;
    projectPath = loaded ? document : QString();
    savedProject.reset();
    window->setWindowTitle(loaded ? QFileInfo(document).fileName() + " — " + hud::productName : QString(hud::productName));
    if (tabs->currentWidget()->isAncestorOf(recentModels))
        tabs->setCurrentIndex(0);
    model.reset();
    preview = {};
    saveAction->setEnabled(false);
    saveAsAction->setEnabled(false);
    modelSettings = loaded ? loaded->settings : hud::Settings{};
    choices = modelSettings.variants;
    const auto names = hud::defaultsFor(path);
    configuring = true;
    if (loaded) {
        applyProjectControls(*loaded);
    } else {
        text->setText(names.label);
        sprite->setText(names.sprite);
        weapon->setText(names.weapon);
    }
    configuring = false;
    populate();
    if (loaded)
        savedProject = project();
    modelName->setText(QFileInfo(path).fileName());
    modelName->setToolTip(QDir::toNativeSeparators(path));
    sourceDetails->hide();
    viewDetails->hide();
    lettering->hide();
    scaleLimit->hide();
    for (auto *view : {idleView, selectedView, ammoView})
        view->setImage({});
    ammoCard->setTitle("Ammo");
    schedule();
}

hud::Project HudWindow::Ui::project() const
{
    const auto absolute = [](const QString &path) {
        return path.trimmed().isEmpty() ? QString() : QFileInfo(path.trimmed()).absoluteFilePath();
    };
    auto options = settings();
    options.cstrike = absolute(options.cstrike);
    return {path, std::move(options), {sprite->text(), weapon->text(), spritePath->text(), weaponList->isChecked()},
            absolute(output->text()), resolution->currentData().toInt(), actualSize->isChecked()};
}

void HudWindow::Ui::applyProjectControls(const hud::Project &project)
{
    const auto &options = project.settings;
    yaw.automatic->setChecked(!options.yaw.has_value());
    pitch.automatic->setChecked(!options.pitch.has_value());
    yaw.value->setValue(options.yaw.value_or(0));
    pitch.value->setValue(options.pitch.value_or(0));
    roll.value->setValue(options.roll);
    mirror->setChecked(options.mirror);
    text->setText(options.label);
    preset->setCurrentIndex(preset->findData(int(options.preset)));
    cstrike->setText(QDir::toNativeSeparators(options.cstrike));
    artworkSize->setValue(options.artworkSize);
    for (size_t i = 0; i < axisScale.size(); ++i)
        axisScale[i]->setValue(options.axisScale[i]);
    ammo->setChecked(options.ammo);
    ammoSource->setCurrentIndex(ammoSource->findData(options.ammoSource));
    sprite->setText(project.output.sprite);
    weapon->setText(project.output.weapon);
    spritePath->setText(project.output.relativePath);
    weaponList->setChecked(project.output.weaponList);
    output->setText(QDir::toNativeSeparators(project.outputDirectory));
    resolution->setCurrentIndex(resolution->findData(project.hudResolution));
    actualSize->setChecked(project.actualSize);
}

bool HudWindow::Ui::save(const QString &filename)
{
    if (!model || !isProject(filename))
        return false;
    try {
        auto snapshot = project();
        hud::saveProject(filename, snapshot);
        savedProject = std::move(snapshot);
        projectPath = QFileInfo(filename).absoluteFilePath();
        window->setWindowTitle(QFileInfo(projectPath).fileName() + " — " + hud::productName);
        rememberModel();
        status->setText("Saved " + QFileInfo(projectPath).fileName());
        return true;
    } catch (const std::exception &error) {
        QMessageBox::warning(window, "Save project failed", QString::fromUtf8(error.what()));
        return false;
    }
}

bool HudWindow::Ui::saveAs()
{
    QFileDialog dialog(window, "Save HUD project", QFileInfo(projectPath.isEmpty() ? path : projectPath).absolutePath(),
                       "HUD projects (*.hudproj)");
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix("hudproj");
    dialog.selectFile(projectPath.isEmpty() ? QFileInfo(path).completeBaseName() + ".hudproj" : projectPath);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    const auto filename = dialog.selectedFiles().front();
    if (!isProject(filename)) {
        status->setText("Use the .hudproj extension to save a HUD project.");
        return false;
    }
    return save(filename);
}

bool HudWindow::Ui::confirmClose()
{
    if (!savedProject || *savedProject == project())
        return true;
    const auto answer = QMessageBox::question(window, "Unsaved project changes",
        "Save your changes to " + QFileInfo(projectPath).fileName() + '?',
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    return answer == QMessageBox::Discard || (answer == QMessageBox::Save && save(projectPath));
}

void HudWindow::Ui::openRecent()
{
    const auto *item = recentModels->currentItem();
    if (!item || !item->flags().testFlag(Qt::ItemIsEnabled))
        return;
    const auto filename = item->data(Qt::UserRole).toString();
    if (QFileInfo(filename).isFile()) {
        open(filename);
    } else {
        status->setText("This recent file is unavailable: " + QDir::toNativeSeparators(filename));
        populateRecents();
    }
}

void HudWindow::Ui::populateRecents()
{
    const QSettings preferences(QSettings::defaultFormat(), QSettings::UserScope,
                                QCoreApplication::organizationName(), preferencesApp);
    const auto files = preferences.value(recentKey).toStringList().mid(0, recentLimit);
    recentModels->clear();
    for (const auto &filename : files) {
        const QFileInfo info(filename);
        const bool available = info.isFile();
        const auto directory = info.absoluteDir().dirName();
        auto title = directory.isEmpty() ? info.fileName() : info.fileName() + "  ·  " + directory;
        if (!available)
            title += " (unavailable)";
        auto *item = new QListWidgetItem(title, recentModels);
        item->setToolTip(QDir::toNativeSeparators(filename));
        item->setData(Qt::UserRole, filename);
        if (!available)
            item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
    }
    recentEmpty->setVisible(files.isEmpty());
    recentModels->setVisible(!files.isEmpty());
    openRecentButton->setVisible(!files.isEmpty());
    openRecentButton->setEnabled(false);
    for (int row = 0; row < recentModels->count(); ++row) {
        if (recentModels->item(row)->flags().testFlag(Qt::ItemIsEnabled)) {
            recentModels->setCurrentRow(row);
            break;
        }
    }
}

void HudWindow::Ui::rememberModel()
{
    QSettings preferences(QSettings::defaultFormat(), QSettings::UserScope,
                          QCoreApplication::organizationName(), preferencesApp);
    auto files = preferences.value(recentKey).toStringList();
#ifdef Q_OS_WIN
    constexpr auto caseSensitivity = Qt::CaseInsensitive;
#else
    constexpr auto caseSensitivity = Qt::CaseSensitive;
#endif
    const auto document = projectPath.isEmpty() ? path : projectPath;
    files.removeIf([&](const QString &file) { return file.compare(document, caseSensitivity) == 0; });
    files.prepend(document);
    preferences.setValue(recentKey, files.mid(0, recentLimit));
    populateRecents();
}

void HudWindow::Ui::populate()
{
    configuring = true;
    skin->clear();
    sequence->clear();
    parts->clear();
    textures->clear();
    if (model) {
        const auto &info = hud::modelInfo(*model);
        for (int index = 0; index < info.skins; ++index)
            skin->addItem(QString::number(index));
        for (qsizetype index = 0; index < info.sequences.size(); ++index)
            sequence->addItem(QString("%1  %2").arg(index).arg(info.sequences[index].name));
        skin->setCurrentIndex(std::min(modelSettings.skin, skin->count() - 1));
        sequence->setCurrentIndex(std::min(modelSettings.sequence, sequence->count() - 1));
        for (const auto &part : info.parts) {
            auto *item = new QListWidgetItem(part.name, parts);
            item->setCheckState(modelSettings.hiddenParts.contains(parts->count() - 1) ? Qt::Unchecked : Qt::Checked);
        }
        for (const auto &name : info.textures) {
            auto *item = new QListWidgetItem(name, textures);
            item->setCheckState(modelSettings.hiddenTextures.contains(textures->count() - 1) ? Qt::Unchecked : Qt::Checked);
        }
        parts->setCurrentRow(0);
        sourceDetails->setText(QString("Body parts: %1   ·   Textures: %2").arg(info.parts.size()).arg(info.textures.size()));
        sourceDetails->show();
    }
    skin->setEnabled(skin->count() > 1);
    sequence->setEnabled(sequence->count() > 1);
    parts->setEnabled(parts->count() > 0);
    textures->setEnabled(textures->count() > 0);
    showVariants();
    updateFrame();
    frame->setValue(modelSettings.frame);
    configuring = false;
}

void HudWindow::Ui::showVariants()
{
    const QSignalBlocker blocker(variant);
    variant->clear();
    const int row = parts->currentRow();
    if (model && row >= 0) {
        const auto &part = hud::modelInfo(*model).parts[row];
        const auto &variants = part.variants;
        for (qsizetype i = 0; i < variants.size(); ++i)
            variant->addItem(QString("%1  %2").arg(i).arg(variants[i]));
        if (!variants.isEmpty())
            variant->setCurrentIndex(choices.value(row, modelSettings.body / part.base % int(variants.size())));
    }
    variant->setEnabled(variant->count() > 1);
}

void HudWindow::Ui::updateFrame()
{
    const QSignalBlocker blocker(frame);
    const int index = sequence->currentIndex();
    const int last = model && index >= 0 ? hud::modelInfo(*model).sequences[index].frames - 1 : 0;
    frame->setRange(0, last);
    frame->setValue(0);
    frame->setEnabled(last > 0);
}

hud::Settings HudWindow::Ui::settings() const
{
    hud::Settings options = modelSettings;
    options.yaw = yaw.automatic->isChecked() ? std::optional<double>{} : yaw.value->value();
    options.pitch = pitch.automatic->isChecked() ? std::optional<double>{} : pitch.value->value();
    options.roll = roll.value->value();
    options.mirror = mirror->isChecked();
    if (model) {
        options.skin = std::max(0, skin->currentIndex());
        options.sequence = std::max(0, sequence->currentIndex());
        options.frame = frame->value();
        options.variants = choices;
        options.hiddenParts.clear();
        options.hiddenTextures.clear();
        for (int i = 0; i < parts->count(); ++i)
            if (parts->item(i)->checkState() == Qt::Unchecked)
                options.hiddenParts.append(i);
        for (int i = 0; i < textures->count(); ++i)
            if (textures->item(i)->checkState() == Qt::Unchecked)
                options.hiddenTextures.append(i);
    }
    options.label = text->text();
    options.cstrike = cstrike->text();
    options.preset = hud::Preset(preset->currentData().toInt());
    options.artworkSize = artworkSize->value();
    for (qsizetype i = 0; i < qsizetype(axisScale.size()); ++i)
        options.axisScale[i] = axisScale[i]->value();
    options.ammo = ammo->isChecked();
    options.ammoSource = ammoSource->currentData().toString();
    return options;
}

void HudWindow::Ui::schedule(bool immediate)
{
    if (configuring || path.isEmpty())
        return;
    ++revision;
    current = false;
    updateExport();
    if (!immediate) {
        ++previewContext;
        for (auto *view : {idleView, selectedView, ammoView})
            view->setPending(true);
    }
    status->setText(model ? "Updating preview…" : "Reading model…");
    debounce.start(immediate ? 0 : 160);
}

void HudWindow::Ui::begin()
{
    if (busy)
        return;
    busy = true;
    worker.setFuture(QtConcurrent::run([revision = revision, context = previewContext, path = path,
                                        model = model, options = settings()] {
        WorkResult result{revision, context, model, {}, {}};
        try {
            if (!result.model)
                result.model = hud::loadModel(path);
            auto &preview = result.preview;
            preview.preset = options.preset;
            preview.tiles = hud::render(*result.model, options);
            preview.sprite = hud::encodeSprite(preview.tiles);
            const bool ammo = !preview.tiles.ammo.isNull();
            preview.crops = {hud::decodeSpriteCrops(preview.sprite, 320, ammo),
                             hud::decodeSpriteCrops(preview.sprite, 640, ammo)};
        } catch (const std::exception &error) {
            result.error = QString::fromUtf8(error.what());
        }
        return result;
    }));
}

void HudWindow::Ui::done()
{
    busy = false;
    auto result = worker.result();
    const bool sameContext = result.context == previewContext;
    if (sameContext && !model && result.model) {
        model = std::move(result.model);
        populate();
        saveAction->setEnabled(true);
        saveAsAction->setEnabled(true);
        rememberModel();
    }
    if (result.revision != revision) {
        // Slider edits can show an intermediate frame. Export waits for the exact revision.
        if (sameContext && result.error.isEmpty() && !result.preview.sprite.isEmpty()) {
            preview = std::move(result.preview);
            showPreview();
        }
        if (!debounce.isActive())
            begin();
        return;
    }
    if (!result.error.isEmpty()) {
        status->setText(result.error);
        viewDetails->hide();
        lettering->hide();
        return;
    }
    preview = std::move(result.preview);
    const auto &tiles = preview.tiles;
    showPreview();
    if (yaw.automatic->isChecked())
        yaw.showAutomaticValue(tiles.yaw);
    if (pitch.automatic->isChecked())
        pitch.showAutomaticValue(tiles.pitch);
    viewDetails->setText(QString("Yaw %1°   ·   Pitch %2°   ·   Roll %3°").arg(tiles.yaw, 0, 'f', 1)
        .arg(tiles.pitch, 0, 'f', 1).arg(roll.value->value(), 0, 'f', 1));
    viewDetails->show();
    QStringList notes;
    if (preview.preset == hud::Preset::Classic)
        notes.append(tiles.stockSprites.isEmpty() ? "Counter-Strike lettering source unavailable"
                                                : "Lettering source: " + QDir::toNativeSeparators(tiles.stockSprites));
    if (!tiles.fallbackCharacters.isEmpty())
        notes.append("Fallback characters: " + tiles.fallbackCharacters);
    lettering->setText(notes.join('\n'));
    lettering->setVisible(!notes.isEmpty());
    status->setText("Preview up to date.");
    current = true;
    updateExport();
}

void HudWindow::Ui::showPreview(bool pending)
{
    if (preview.sprite.isEmpty())
        return;
    const auto &tiles = preview.tiles;
    const auto &crops = preview.crops[resolution->currentIndex()];
    const bool nativeSize = actualSize->isChecked();
    const bool stock = !tiles.ammoSource.isEmpty() && tiles.ammoSource != "Model silhouette";
    QColor tint;
    if (preview.preset == hud::Preset::Classic)
        tint = counterStrikeTint;
    else if (preview.preset == hud::Preset::HalfLife)
        tint = halfLifeTint;
    idleView->setImage(crops.idle, tint, nativeSize);
    selectedView->setImage(crops.selected, tint, nativeSize);
    ammoView->setImage(crops.ammo, stock ? counterStrikeTint : tint, nativeSize);
    ammoCard->setTitle(stock ? "Ammo · CS 1.6 · " + tiles.ammoSource
                             : tiles.ammoSource.isEmpty() ? QString("Ammo") : "Ammo · " + tiles.ammoSource);
    scaleLimit->setVisible(tiles.artworkLimited);
    for (auto *view : {idleView, selectedView, ammoView})
        view->setPending(pending);
}

void HudWindow::Ui::updateExport()
{
    exportButton->setEnabled(current && !output->text().trimmed().isEmpty());
}

void HudWindow::Ui::exportBundle()
{
    if (!current)
        return;
    try {
        const hud::ExportSettings names{sprite->text().trimmed(), weapon->text().trimmed(),
                                        spritePath->text(), weaponList->isChecked()};
        const auto bundle = hud::makeBundle(preview.tiles, names, preview.sprite);
        const auto directory = output->text().trimmed();
        const auto existing = hud::existingExports(bundle, directory);
        if (!existing.isEmpty()) {
            QMessageBox box(QMessageBox::Question, "Replace existing export?",
                "The following files already exist:\n\n" + existing.join('\n'), QMessageBox::No, window);
            auto *replace = box.addButton("Replace files", QMessageBox::AcceptRole);
            box.setDefaultButton(QMessageBox::No);
            box.exec();
            if (box.clickedButton() != replace)
                return;
        }
        hud::writeBundle(bundle, directory, existing);
        status->setText(QString("Exported %1 files to %2.").arg(bundle.size())
            .arg(QDir::toNativeSeparators(QDir(directory).absolutePath())));
    } catch (const std::exception &error) {
        QMessageBox::warning(window, "Export failed", QString::fromUtf8(error.what()));
    }
}

HudWindow::HudWindow(QWidget *parent) : QMainWindow(parent), ui(std::make_unique<Ui>(this))
{
    setAcceptDrops(true);
    qApp->installEventFilter(this);
}

HudWindow::~HudWindow() { qApp->removeEventFilter(this); }

void HudWindow::closeEvent(QCloseEvent *event)
{
    if (ui->confirmClose())
        QMainWindow::closeEvent(event);
    else
        event->ignore();
}

bool HudWindow::eventFilter(QObject *receiver, QEvent *event)
{
    const auto type = event->type();
    if (type == QEvent::DragEnter || type == QEvent::DragMove || type == QEvent::Drop) {
        const auto *target = qobject_cast<QWidget *>(receiver);
        if (target && target->window() == this) {
            auto *drop = static_cast<QDropEvent *>(event);
            if (drop->possibleActions().testFlag(Qt::CopyAction)) {
                const auto filename = droppedFile(drop->mimeData());
                if (!filename.isEmpty()) {
                    drop->setDropAction(Qt::CopyAction);
                    drop->accept();
                    if (type == QEvent::Drop)
                        openModel(filename);
                    return true;
                }
            }
        }
    }
    return QMainWindow::eventFilter(receiver, event);
}

void HudWindow::openModel(const QString &path) { ui->open(path); }
bool HudWindow::saveProject(const QString &path) { return ui->save(path); }
