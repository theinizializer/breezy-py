#include "shortcuts.h"
#include "breezydesktopeffectkcm.h"
#include "breezydesktopconfig.h"
#include "labeledslider.h"
#include "xrdriveripc.h"
#include "customresolutiondialog.h"
#include "virtualdisplayrow.h"

#include <kwineffects_interface.h>

#include <KActionCollection>
#include <KGlobalAccel>
#include <KLocalizedString>
#include <KConfigWatcher>
#include <KSharedConfig>
#include <KConfigGroup>
#include <KPluginFactory>

#include <QAction>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLabel>
#include <QJsonValue>
#include <QJsonArray>
#include <QDesktopServices>
#include <QUrl>
#include <QProcess>
#include <QComboBox>
#include <QDBusInterface>
#include <QDBusConnection>
#include <QDBusReply>
#include <QDBusVariant>
#include <QDBusArgument>
#include <QVariant>
#include <QVariantList>
#include <QHBoxLayout>
#include <QPushButton>
#include <QIcon>
#include <QCheckBox>
#include <QTabWidget>
#include <QInputDialog>
#include <QSize>
#include <QDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QSlider>
#include <QFile>
#include <QSaveFile>
#include <QDateTime>
#include <unistd.h>
#include <signal.h>
#include <sys/stat.h>
#include <time.h>
#include <QDir>
#include <QJsonDocument>
#include <QDebug>
#include <QLocale>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QGroupBox>

#include <QMap>
#include <cmath>
#include <algorithm>

Q_LOGGING_CATEGORY(KWIN_XR, "kwin.xr")

static const char EFFECT_GROUP[] = "Effect-breezy_desktop";

namespace {
// Roles for QComboBox items
constexpr int ROLE_SIZE = Qt::UserRole + 1;             // QVariant::fromValue(QSize)
constexpr int ROLE_IS_CUSTOM = Qt::UserRole + 2;        // bool
constexpr int ROLE_IS_ADD_CUSTOM = Qt::UserRole + 3;    // bool

QString stateDirPath()
{
    const QString fallback = QDir::homePath() + QStringLiteral("/.local/state");
    const QString base = qEnvironmentVariable("XDG_STATE_HOME", fallback);
    return QDir::cleanPath(base + QStringLiteral("/breezy_kwin"));
}

QString customResolutionsFilePath()
{
    return stateDirPath() + QStringLiteral("/custom_resolutions.json");
}

QStringList loadCustomResolutions()
{
    QFile f(customResolutionsFilePath());
    if (!f.exists()) return {};
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    const QByteArray data = f.readAll();
    f.close();
    const QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isArray()) return {};
    QStringList out;
    const QJsonArray arr = doc.array();
    for (const QJsonValue &v : arr) {
        if (!v.isString()) continue;
        const QString s = v.toString().trimmed();
        if (s.isEmpty()) continue;
        if (!out.contains(s)) out << s; // dedupe while reading to keep UI clean
    }
    return out;
}

void saveCustomResolutions(const QStringList &list)
{
    QDir().mkpath(stateDirPath());
    QFile f(customResolutionsFilePath());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return;
    QJsonArray arr;
    for (const QString &s : list) arr.push_back(s);
    const QJsonDocument doc(arr);
    f.write(doc.toJson(QJsonDocument::Compact));
    f.close();
}

bool parseResString(const QString &text, int &w, int &h)
{
    const QString t = text.trimmed().toLower();
    const QString xChar = QString::fromUtf8("x");
    const QString multChar = QString::fromUtf8("×");
    QString s = t;
    s.replace(multChar, xChar);
    const QStringList parts = s.split(QLatin1Char('x'), Qt::SkipEmptyParts);
    if (parts.size() != 2) return false;
    bool okW=false, okH=false;
    int ww = parts[0].toInt(&okW);
    int hh = parts[1].toInt(&okH);
    if (!okW || !okH) return false;
    if (ww < 320 || hh < 200) return false;
    if (ww > 32768 || hh > 32768) return false;
    w = ww; h = hh; return true;
}

void addResolutionItem(QComboBox *combo, QString label, QSize resolution, bool isCustom, bool isAddCustom) {
    combo->addItem(label);
    combo->setItemData(combo->count()-1, QVariant::fromValue(resolution), ROLE_SIZE);
    combo->setItemData(combo->count()-1, isCustom, ROLE_IS_CUSTOM);
    combo->setItemData(combo->count()-1, isAddCustom, ROLE_IS_ADD_CUSTOM);
}

void populateResolutionCombo(QComboBox *combo, const QStringList &custom)
{
    if (!combo) return;
    combo->clear();

    addResolutionItem(combo, QStringLiteral("1080p"), QSize(1920,1080), false, false);
    addResolutionItem(combo, QStringLiteral("1440p"), QSize(2560,1440), false, false);

    for (const QString &res : custom) {
        int w=0,h=0;
        if (!parseResString(res, w, h)) continue;
        const QString label = QStringLiteral("%1x%2").arg(w).arg(h);
        addResolutionItem(combo, label, QSize(w,h), true, false);
    }

    addResolutionItem(combo, QObject::tr("Add custom…"), QSize(), false, true);

    combo->setCurrentIndex(0);
}

bool isCustomIndex(const QComboBox *combo, int index)
{
    if (!combo || index < 0 || index >= combo->count()) return false;
    return combo->itemData(index, ROLE_IS_CUSTOM).toBool();
}

bool isAddCustomIndex(const QComboBox *combo, int index)
{
    if (!combo || index < 0 || index >= combo->count()) return false;
    return combo->itemData(index, ROLE_IS_ADD_CUSTOM).toBool();
}

QSize sizeForIndex(const QComboBox *combo, int index)
{
    if (!combo || index < 0 || index >= combo->count()) return {};
    QVariant v = combo->itemData(index, ROLE_SIZE);
    if (!v.isValid()) return {};
    return v.toSize();
}

bool showCustomResolutionDialog(QWidget *parent, int &outW, int &outH)
{
    CustomResolutionDialog dlg(parent);
    const int res = dlg.exec();
    if (res == QDialog::Accepted) {
        outW = dlg.widthValue();
        outH = dlg.heightValue();
        return true;
    }
    return false;
}

}

void addShortcutAction(KActionCollection *collection, const BreezyShortcuts::Shortcut &shortcut)
{
    QAction *action = collection->addAction(shortcut.actionName);
    action->setText(shortcut.actionText);
    action->setProperty("isConfigurationAction", true);
    KGlobalAccel::self()->setDefaultShortcut(action, {shortcut.shortcut});
    KGlobalAccel::self()->setShortcut(action, {shortcut.shortcut});
}

K_PLUGIN_CLASS_WITH_JSON(BreezyDesktopEffectConfig, "kcm_metadata.json")

BreezyDesktopEffectConfig::BreezyDesktopEffectConfig(QObject *parent, const KPluginMetaData &data)
    : KCModule(parent, data)
{
    ui.setupUi(widget());
    ui.buttonResetDriver->setText(QStringLiteral("Riavvia sensore RayNeo"));
    addConfig(BreezyDesktopConfig::self(), widget());

    // RayNeo Desktop is started through the per-user Unix socket.
    QProcess::startDetached(QStringLiteral("/usr/bin/systemctl"),{QStringLiteral("--user"),QStringLiteral("start"),QStringLiteral("rayneo-desktop.socket")});
    auto page = new QWidget(ui.tabWidget);
    auto layout = new QVBoxLayout(page);
    layout->setContentsMargins(14,14,14,14);
    layout->setSpacing(14);
    auto sensor = new QGroupBox(QStringLiteral("Sensore RayNeo · 3DoF"),page);
    auto form = new QFormLayout(sensor);
    auto info = new QLabel(QStringLiteral("Connessione…"),sensor);
    info->setObjectName(QStringLiteral("rayneoRate"));
    form->addRow(QStringLiteral("Lettura"),info);
    auto button = new QPushButton(QStringLiteral("Ricentra adesso"),sensor);
    button->setObjectName(QStringLiteral("rayneoCenter"));
    connect(button,&QPushButton::clicked,this,[](){
        XRDriverIPC::instance().writeControlFlags({{QStringLiteral("recenter_screen"),true}});
    });
    form->addRow(QStringLiteral("Direzione centrale"),button);
    layout->addWidget(sensor);
    auto drift = new QGroupBox(QStringLiteral("Stabilità dello schermo"),page);
    auto v = new QVBoxLayout(drift);
    auto compensate = new QCheckBox(QStringLiteral("Correggi la deriva orizzontale con stima automatica a riposo"),drift);
    compensate->setObjectName(QStringLiteral("rayneoDrift"));
    v->addWidget(compensate);
    connect(compensate,&QCheckBox::clicked,this,[](bool yes){
        XRDriverIPC::instance().writeControlFlags({{QStringLiteral("compensate_drift"),yes}});
    });
    auto msg = new QLabel(QStringLiteral("Per calibrare, appoggia gli occhiali su una superficie stabile per 6 secondi."),drift);
    msg->setWordWrap(true);
    v->addWidget(msg);
    auto row = new QHBoxLayout;
    auto cal = new QPushButton(QStringLiteral("Calibra per 6 s"),drift);
    cal->setObjectName(QStringLiteral("rayneoCal"));
    auto clear = new QPushButton(QStringLiteral("Azzera stima"),drift);
    row->addWidget(cal);
    row->addWidget(clear);
    row->addStretch();
    v->addLayout(row);
    connect(cal,&QPushButton::clicked,this,[this,cal](){
        XRDriverIPC::instance().writeControlFlags({{QStringLiteral("calibrate_drift"),true}});
        cal->setEnabled(false);
        QTimer::singleShot(40,this,&BreezyDesktopEffectConfig::pollDriverState);
    });
    connect(clear,&QPushButton::clicked,this,[](){
        XRDriverIPC::instance().writeControlFlags({{QStringLiteral("clear_drift"),true}});
    });
    auto result = new QLabel(drift);
    result->setObjectName(QStringLiteral("rayneoEstimate"));
    result->setWordWrap(true);
    v->addWidget(result);
    layout->addWidget(drift);
    auto follow = new QGroupBox(QStringLiteral("Follow Mode"),page);
    auto f = new QFormLayout(follow);
    auto response = new QSpinBox(follow);
    response->setObjectName(QStringLiteral("rayneoResponse"));
    response->setRange(70,800);
    response->setSingleStep(10);
    response->setSuffix(QStringLiteral(" ms"));
    response->setKeyboardTracking(false);
    f->addRow(QStringLiteral("Tempo di risposta"),response);
    connect(response,&QSpinBox::valueChanged,this,[](int value){
        XRDriverIPC::instance().writeControlFlags({{QStringLiteral("response_ms"),value}});
    });
    auto help = new QLabel(QStringLiteral("Valori bassi seguono la testa più rapidamente. La soglia nella scheda Generale stabilisce di quanti gradi devi ruotare prima che lo schermo ti segua."),follow);
    help->setWordWrap(true);
    f->addRow(help);
    layout->addWidget(follow);
    layout->addStretch();
    auto note = new QLabel(QStringLiteral("Driver locale · Dati del sensore elaborati sul Raspberry Pi"),page);
    note->setAlignment(Qt::AlignCenter);
    layout->addWidget(note);
    ui.tabWidget->insertTab(1,page,QStringLiteral("RayNeo"));
    ui.EnableMultitap->hide();
    ui.SmoothFollowEnabled->setToolTip(QStringLiteral("Per una risposta più immediata prova una soglia di 5–8°. La velocità si regola nella scheda RayNeo."));
    ui.kcfg_SmoothFollowThreshold->setToolTip(QStringLiteral("La rotazione deve superare la soglia per avviare il movimento. Prova 6° per iniziare."));
    ui.EffectEnabled->setEnabled(false);
    ui.kcfg_SmoothFollowThreshold->setValueUnitsSuffix(QStringLiteral("°"));
    QTimer::singleShot(120,this,&BreezyDesktopEffectConfig::pollDriverState);
    // Advanced tab: measurement units selector (stored as "cm" or "in")
    if (ui.comboMeasurementUnits) {
        ui.comboMeasurementUnits->clear();
        ui.comboMeasurementUnits->addItem(i18n("Centimeters (cm)"), QStringLiteral("cm"));
        ui.comboMeasurementUnits->addItem(i18n("Inches (in)"), QStringLiteral("in"));

        {
            QSignalBlocker b(ui.comboMeasurementUnits);
            const QString saved = KConfigGroup(BreezyDesktopConfig::self()->sharedConfig(), QLatin1String(EFFECT_GROUP))
                                      .readEntry(QStringLiteral("measurement_units"), QStringLiteral("cm"));
            const int idx = ui.comboMeasurementUnits->findData(saved);
            ui.comboMeasurementUnits->setCurrentIndex(idx >= 0 ? idx : 0);
        }

        connect(ui.comboMeasurementUnits, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
            if (m_updatingFromConfig) return;
            applyDistanceLabelFormatters();
            save();
        });
    }

    checkEffectLoaded();
    auto effectTimer=new QTimer(this);
    connect(effectTimer,&QTimer::timeout,this,&BreezyDesktopEffectConfig::checkEffectLoaded);
    effectTimer->start(3500);

    // Show/enable Virtual Display controls only when we're on Wayland
    const bool isWaylandSession = QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive)
        || qEnvironmentVariable("XDG_SESSION_TYPE").compare(QStringLiteral("wayland"), Qt::CaseInsensitive) == 0;
    if (isWaylandSession) {
        if (auto lbl = widget()->findChild<QLabel*>(QStringLiteral("labelVirtualDisplays"))) {
            lbl->setVisible(true);
            lbl->setEnabled(true);
        }
        if (auto row = widget()->findChild<QWidget*>(QStringLiteral("widgetVirtualDisplayButtons"))) {
            row->setVisible(true);
            row->setEnabled(true);
        }
        if (auto chk = widget()->findChild<QWidget*>(QStringLiteral("kcfg_RemoveVirtualDisplaysOnDisable"))) {
            chk->setVisible(true);
            chk->setEnabled(true);
        }

        // Initialize the resolution picker controls
        if (auto combo = widget()->findChild<QComboBox*>(QStringLiteral("comboAddVirtualDisplay"))) {
            QStringList custom = loadCustomResolutions();
            populateResolutionCombo(combo, custom);

            auto removeBtn = widget()->findChild<QPushButton*>(QStringLiteral("buttonRemoveCustomResolution"));
            auto addBtn = widget()->findChild<QPushButton*>(QStringLiteral("buttonAddVirtualDisplay"));

            combo->setProperty("lastResIndex", 0);

            auto updateRemoveUi = [combo, removeBtn, addBtn]() {
                if (!removeBtn) return;
                const bool customSel = isCustomIndex(combo, combo->currentIndex());
                removeBtn->setEnabled(customSel);
                removeBtn->setVisible(customSel);
                if (addBtn) addBtn->setEnabled(!isAddCustomIndex(combo, combo->currentIndex()));
            };

            connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, combo, updateRemoveUi]() {
                const int idx = combo->currentIndex();
                if (isAddCustomIndex(combo, idx)) {
                    const int oldIdx = combo->property("lastResIndex").toInt();
                    int w = 1920, h = 1080;
                    if (showCustomResolutionDialog(widget(), w, h)) {
                        const QString label = QStringLiteral("%1x%2").arg(w).arg(h);
                        QStringList custom = loadCustomResolutions();
                        if (!custom.contains(label)) {
                            custom << label;
                            saveCustomResolutions(custom);
                        }
                        populateResolutionCombo(combo, custom);
                        const int newIndex = combo->findText(label);
                        if (newIndex >= 0) combo->setCurrentIndex(newIndex);
                        combo->setProperty("lastResIndex", combo->currentIndex());
                    } else {
                        // Revert to previous selection if dialog cancelled
                        combo->setCurrentIndex(oldIdx);
                    }
                } else {
                    combo->setProperty("lastResIndex", idx);
                }
                updateRemoveUi();
            });
            updateRemoveUi();

            if (removeBtn) {
                connect(removeBtn, &QPushButton::clicked, this, [this, combo]() {
                    const int idx = combo->currentIndex();
                    if (!isCustomIndex(combo, idx)) return;
                    const QString label = combo->itemText(idx);
                    QStringList custom = loadCustomResolutions();
                    custom.removeAll(label);
                    saveCustomResolutions(custom);
                    populateResolutionCombo(combo, custom);
                });
            }


            if (addBtn) {
                connect(addBtn, &QPushButton::clicked, this, [this, combo]() {
                    const int idx = combo->currentIndex();
                    const QSize sz = sizeForIndex(combo, idx);
                    if (sz.isValid()) {
                        auto list = dbusAddVirtualDisplay(sz.width(), sz.height());
                        renderVirtualDisplays(list);
                    }
                });
            }
        }
    }

    m_statePollTimer.setInterval(750);
    m_statePollTimer.setTimerType(Qt::CoarseTimer);
    connect(&m_statePollTimer, &QTimer::timeout, this, &BreezyDesktopEffectConfig::pollDriverState);
    m_statePollTimer.start();

    m_configWatcher = KConfigWatcher::create(BreezyDesktopConfig::self()->sharedConfig());
    if (m_configWatcher) {
        connect(m_configWatcher.data(), &KConfigWatcher::configChanged, this,
                [this](const KConfigGroup &group) {
                    if (m_updatingFromConfig) {
                        return;
                    }
                    if (group.name() != QLatin1String(EFFECT_GROUP)) {
                        return;
                    }
                    BreezyDesktopConfig::self()->read();
                    updateUiFromConfig();
                    updateUnmanagedState();
                });
    }

    auto actionCollection = new KActionCollection(this, QStringLiteral("kwin"));
    actionCollection->setComponentDisplayName(i18n("KWin"));
    actionCollection->setConfigGroup(QStringLiteral("breezy_desktop"));
    actionCollection->setConfigGlobal(true);

    addShortcutAction(actionCollection, BreezyShortcuts::TOGGLE);
    addShortcutAction(actionCollection, BreezyShortcuts::RECENTER);
    addShortcutAction(actionCollection, BreezyShortcuts::TOGGLE_ZOOM_ON_FOCUS);
    addShortcutAction(actionCollection, BreezyShortcuts::TOGGLE_FOLLOW_MODE);
    addShortcutAction(actionCollection, BreezyShortcuts::CURSOR_TO_FOCUSED_DISPLAY);
    ui.shortcutsEditor->addCollection(actionCollection);
    connect(ui.shortcutsEditor, &KShortcutsEditor::keyChange, this, &BreezyDesktopEffectConfig::markAsChanged);
    connect(ui.EffectEnabled, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::updateDriverEnabled);
    connect(ui.SmoothFollowEnabled, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::updateSmoothFollowEnabled);
    connect(ui.kcfg_ZoomOnFocusEnabled, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_FocusedDisplayDistance, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_AllDisplaysDistance, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_DisplaySize, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_DisplaySpacing, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_SmoothFollowThreshold, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_DisplayHorizontalOffset, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_DisplayVerticalOffset, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_LookAheadOverride, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_DisplayWrappingScheme, qOverload<int>(&QComboBox::currentIndexChanged), this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_AntialiasingQuality, qOverload<int>(&QComboBox::currentIndexChanged), this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_MirrorPhysicalDisplays, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_RemoveVirtualDisplaysOnDisable, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_AllDisplaysFollowMode, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::save);
    connect(ui.kcfg_CurvedDisplay, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::save);
    connect(ui.EnableMultitap, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::updateMultitapEnabled);
    connect(ui.SmoothFollowTrackYaw, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::updateSmoothFollowTrackYaw);
    connect(ui.SmoothFollowTrackPitch, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::updateSmoothFollowTrackPitch);
    connect(ui.SmoothFollowTrackRoll, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::updateSmoothFollowTrackRoll);
    connect(ui.InvertImuX, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::updateInvertXAxis);
    connect(ui.InvertImuY, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::updateInvertYAxis);
    connect(ui.InvertImuZ, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::updateInvertZAxis);
    connect(ui.UsePitchAdjustmentOverride, &QCheckBox::toggled, this, &BreezyDesktopEffectConfig::updateUsePitchAdjustmentOverride);
    connect(ui.kcfg_ImuPitchAdjustmentDegrees, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::updatePitchAdjustmentDegrees);
    connect(ui.NeckSaverHorizontalMultiplier, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::updateNeckSaverHorizontal);
    connect(ui.NeckSaverVerticalMultiplier, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::updateNeckSaverVertical);
    connect(ui.DeadZoneThresholdDeg, &QSlider::valueChanged, this, &BreezyDesktopEffectConfig::updateDeadZoneThresholdDeg);

    if (ui.DeadZoneThresholdDeg) {
        ui.DeadZoneThresholdDeg->setValueUnitsSuffix(QStringLiteral("°"));
        ui.DeadZoneThresholdDeg->setValueText(0, i18n("Disabled"));
    }

    if (ui.kcfg_ImuPitchAdjustmentDegrees) {
        ui.kcfg_ImuPitchAdjustmentDegrees->setValueTexts(QMap<int, QString>{
            {-200, QStringLiteral("-20")},
            {-150, QStringLiteral("-15")},
            {-100, QStringLiteral("-10")},
            {-50, QStringLiteral("-5")},
            {0, QStringLiteral("0")},
            {50, QStringLiteral("5")},
            {100, QStringLiteral("10")},
            {150, QStringLiteral("15")},
            {200, QStringLiteral("20")},
        });
    }

    if (auto label = widget()->findChild<QLabel*>("labelAppNameVersion")) {
        label->setText(QStringLiteral("Breezy Desktop %1 · RayNeo Pi 2").arg(QLatin1String(BREEZY_DESKTOP_VERSION_STR)));
    }

    // Resolution picker wiring handled above in Wayland section
    if (auto lookAheadOverrideSlider = widget()->findChild<LabeledSlider*>("kcfg_LookAheadOverride")) {
        lookAheadOverrideSlider->setValueText(-1, i18n("Default"));
    }

    applyDistanceLabelFormatters();
    updateImuControlsVisibility();

    renderVirtualDisplays(dbusListVirtualDisplays());

    m_virtualDisplayPollTimer.setInterval(15000);
    m_virtualDisplayPollTimer.setTimerType(Qt::CoarseTimer);
    connect(&m_virtualDisplayPollTimer, &QTimer::timeout, this, [this]() {
        renderVirtualDisplays(dbusListVirtualDisplays());
    });
    m_virtualDisplayPollTimer.start();

    // General tab: Open KDE Displays Settings
    if (auto btnDisplays = widget()->findChild<QPushButton*>(QStringLiteral("buttonOpenDisplaysSettings"))) {
        connect(btnDisplays, &QPushButton::clicked, this, [this]() {
            // Try launching the KScreen KCM
            if (!QProcess::startDetached(QStringLiteral("kcmshell6"), {QStringLiteral("kcm_kscreen")})) {
                QDesktopServices::openUrl(QUrl(QStringLiteral("systemsettings://kcm_kscreen")));
            }
        });
    }

    // Reset the local RayNeo sensor
    if (auto btnResetDriver = widget()->findChild<QPushButton*>(QStringLiteral("buttonResetDriver"))) {
        connect(btnResetDriver, &QPushButton::clicked, this, [this]() {
            auto labelStatus = widget()->findChild<QLabel*>(QStringLiteral("labelResetDriverStatus"));
            if (labelStatus) {
                labelStatus->setVisible(false);
            }

            setRequestInProgress({sender()}, true);

            const bool ok = XRDriverIPC::instance().resetDriver();
            if (ok) {
                showStatus(labelStatus, true, tr("Driver restarted."));
            } else {
                showStatus(labelStatus, false, tr("Failed to restart driver."));
            }

            setRequestInProgress({sender()}, false);
        });
    }
}

BreezyDesktopEffectConfig::~BreezyDesktopEffectConfig()
{
}

void BreezyDesktopEffectConfig::load()
{
    KCModule::load();
    updateUiFromConfig();
    updateUnmanagedState();
}

void BreezyDesktopEffectConfig::save()
{
    // Prevent reacting to the file change we ourselves are about to write.
    m_updatingFromConfig = true;
    updateConfigFromUi();
    BreezyDesktopConfig::self()->save();

    // Store measurement_units explicitly (snake_case key) without depending on KConfigXT accessor naming.
    {
        KConfigGroup grp(BreezyDesktopConfig::self()->sharedConfig(), QLatin1String(EFFECT_GROUP));
        grp.writeEntry(QStringLiteral("measurement_units"), measurementUnitsFromUi());
        grp.sync();
    }

    XRDriverIPC::instance().writeControlFlags({{QStringLiteral("breezy_desktop_follow_threshold"),ui.kcfg_SmoothFollowThreshold->value()}});
    KCModule::save();
    ui.kcfg_FocusedDisplayDistance->setEnabled(
        ui.kcfg_ZoomOnFocusEnabled->isChecked() || ui.SmoothFollowEnabled->isChecked());
    m_updatingFromConfig = false;
    updateUnmanagedState();

    OrgKdeKwinEffectsInterface interface(QStringLiteral("org.kde.KWin"), QStringLiteral("/Effects"), QDBusConnection::sessionBus());
    interface.reconfigureEffect(QStringLiteral("breezy_desktop"));
}

void BreezyDesktopEffectConfig::defaults()
{
    KCModule::defaults();
    updateUiFromDefaultConfig();
    updateUnmanagedState();
}

void BreezyDesktopEffectConfig::updateConfigFromUi()
{
    ui.shortcutsEditor->save();
}

void BreezyDesktopEffectConfig::updateUiFromConfig()
{
    ui.kcfg_FocusedDisplayDistance->setValue(BreezyDesktopConfig::self()->focusedDisplayDistance());
    ui.kcfg_AllDisplaysDistance->setValue(BreezyDesktopConfig::self()->allDisplaysDistance());
    ui.kcfg_DisplaySize->setValue(BreezyDesktopConfig::self()->displaySize());
    ui.kcfg_DisplaySpacing->setValue(BreezyDesktopConfig::self()->displaySpacing());
    ui.kcfg_DisplayHorizontalOffset->setValue(BreezyDesktopConfig::self()->displayHorizontalOffset());
    ui.kcfg_DisplayVerticalOffset->setValue(BreezyDesktopConfig::self()->displayVerticalOffset());
    ui.kcfg_LookAheadOverride->setValue(BreezyDesktopConfig::self()->lookAheadOverride());
    ui.kcfg_DisplayWrappingScheme->setCurrentIndex(BreezyDesktopConfig::self()->displayWrappingScheme());
    ui.kcfg_AntialiasingQuality->setCurrentIndex(BreezyDesktopConfig::self()->antialiasingQuality());
    ui.kcfg_MirrorPhysicalDisplays->setChecked(BreezyDesktopConfig::self()->mirrorPhysicalDisplays());
    ui.kcfg_CurvedDisplay->setChecked(BreezyDesktopConfig::self()->curvedDisplay());
    ui.kcfg_RemoveVirtualDisplaysOnDisable->setChecked(BreezyDesktopConfig::self()->removeVirtualDisplaysOnDisable());
    ui.kcfg_AllDisplaysFollowMode->setChecked(BreezyDesktopConfig::self()->allDisplaysFollowMode());
    ui.kcfg_ZoomOnFocusEnabled->setChecked(BreezyDesktopConfig::self()->zoomOnFocusEnabled());
    ui.kcfg_FocusedDisplayDistance->setEnabled(
        ui.kcfg_ZoomOnFocusEnabled->isChecked() || ui.SmoothFollowEnabled->isChecked());
    ui.kcfg_SmoothFollowThreshold->setValue(BreezyDesktopConfig::self()->smoothFollowThreshold());

    if (ui.comboMeasurementUnits) {
        QSignalBlocker b(ui.comboMeasurementUnits);
        const QString saved = KConfigGroup(BreezyDesktopConfig::self()->sharedConfig(), QLatin1String(EFFECT_GROUP))
                                  .readEntry(QStringLiteral("measurement_units"), QStringLiteral("cm"));
        const int idx = ui.comboMeasurementUnits->findData(saved);
        ui.comboMeasurementUnits->setCurrentIndex(idx >= 0 ? idx : 0);
    }

    applyDistanceLabelFormatters();
}

void BreezyDesktopEffectConfig::updateUiFromDefaultConfig()
{
    ui.shortcutsEditor->allDefault();

    if (ui.comboMeasurementUnits) {
        QSignalBlocker b(ui.comboMeasurementUnits);
        const int idx = ui.comboMeasurementUnits->findData(QStringLiteral("cm"));
        ui.comboMeasurementUnits->setCurrentIndex(idx >= 0 ? idx : 0);
    }

    applyDistanceLabelFormatters();
}

void BreezyDesktopEffectConfig::updateUnmanagedState()
{
}

void BreezyDesktopEffectConfig::checkEffectLoaded()
{
    const QString id=QStringLiteral("breezy_desktop");
    QDBusInterface iface(QStringLiteral("org.kde.KWin"),QStringLiteral("/Effects"),
                         QStringLiteral("org.kde.kwin.Effects"), QDBusConnection::sessionBus());
    iface.setTimeout(800);
    QDBusReply<bool> reply=iface.call(QStringLiteral("isEffectLoaded"),id);
    bool loaded=reply.isValid() && reply.value();
    if (reply.isValid() && !loaded && !property("rayneoTriedLoad").toBool()) {
        auto cfg=KSharedConfig::openConfig(QStringLiteral("kwinrc"));
        if (KConfigGroup(cfg,QStringLiteral("Plugins")).readEntry(QStringLiteral("breezy_desktopEnabled"),true)) {
            setProperty("rayneoTriedLoad",true);
            QDBusReply<bool> started=iface.call(QStringLiteral("loadEffect"),id);
            loaded=started.isValid() && started.value();
        }
    }
    setProperty("rayneoEffectLoaded",loaded);
    ui.labelGlobalWarning->setVisible(!loaded);
    if (!loaded) {
        ui.labelGlobalWarning->setText(reply.isValid() ?
            QStringLiteral("Effetto Breezy non caricato da KWin. Attivalo in Impostazioni di sistema → Effetti del desktop.") :
            QStringLiteral("KWin non risponde. Riprovo automaticamente. Il sensore è gestito separatamente."));
    }
    // A temporary compositor failure must not disable sensor controls.
    ui.EffectEnabled->setEnabled(m_deviceConnected && loaded);
}

namespace {
bool readPanelState(QJsonObject &state, QJsonObject &config)
{
    const auto runtime=qEnvironmentVariable("XDG_RUNTIME_DIR",QStringLiteral("/run/user/")+QString::number(getuid()));
    QFile file(runtime+QStringLiteral("/rayneo-desktop/panel-v2.json"));
    if (!file.open(QIODevice::ReadOnly) || file.size()>32768) return false;
    struct stat s{};
    if (::fstat(file.handle(),&s) || !S_ISREG(s.st_mode) || s.st_uid!=getuid() || (s.st_mode&0077)) return false;
    const auto obj=QJsonDocument::fromJson(file.read(32768)).object();
    const auto unixPid=obj.value(QStringLiteral("pid")).toInt();
    timespec ts{};
    if (obj.value(QStringLiteral("schema")).toInt()!=2 || unixPid<2 || ::kill(unixPid,0) || ::clock_gettime(CLOCK_MONOTONIC,&ts)) return false;
    const double age=double(ts.tv_sec)+double(ts.tv_nsec)*1e-9-obj.value(QStringLiteral("ts")).toDouble();
    if (age<0 || age>1.3) return false;
    state=obj.value(QStringLiteral("state")).toObject();
    config=obj.value(QStringLiteral("config")).toObject();
    return state.value(QStringLiteral("connected")).isBool() && config.value(QStringLiteral("external_mode")).isArray();
}
void logPanelStatus(QObject *owner,const QString &source)
{
    const auto kwin=owner->property("rayneoEffectLoaded").toBool()?QStringLiteral("attivo"):QStringLiteral("non caricato");
    const QString msg=source+QStringLiteral(" · KWin ")+kwin;
    if (owner->property("rayneoLastReport").toString()==msg) return;
    owner->setProperty("rayneoLastReport",msg);
    QDir dir(QDir::homePath()+QStringLiteral("/.local/state/breezy-rayneo"));
    if (!dir.exists()) dir.mkpath(QStringLiteral("."));
    QSaveFile out(dir.filePath(QStringLiteral("pannello.txt")));
    if (out.open(QIODevice::WriteOnly)) {
        out.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner);
        out.write((QDateTime::currentDateTime().toString(Qt::ISODate)+QStringLiteral(" · Breezy Pi 2 · ")+msg+QStringLiteral("\n")).toUtf8());
        out.commit();
    }
}
}
static QDBusInterface makeVDInterface() {
    return QDBusInterface(
        QStringLiteral("org.kde.KWin"),
        QStringLiteral("/com/xronlinux/BreezyDesktop"),
        QStringLiteral("com.xronlinux.BreezyDesktop"),
        QDBusConnection::sessionBus());
}

QVariantList BreezyDesktopEffectConfig::dbusListVirtualDisplays() const {
    QDBusInterface iface = makeVDInterface();
    if (!iface.isValid()) return {};
    QDBusReply<QVariantList> reply = iface.call(QStringLiteral("ListVirtualDisplays"));
    return reply.isValid() ? reply.value() : QVariantList{};
}

QVariantList BreezyDesktopEffectConfig::dbusAddVirtualDisplay(int w, int h) const {
    QDBusInterface iface = makeVDInterface();
    if (!iface.isValid()) return {};
    // Fire add, then fetch authoritative list to avoid marshalling quirks
    iface.call(QStringLiteral("AddVirtualDisplay"), w, h);
    QDBusReply<QVariantList> list = iface.call(QStringLiteral("ListVirtualDisplays"));
    return list.isValid() ? list.value() : QVariantList{};
}

QVariantList BreezyDesktopEffectConfig::dbusRemoveVirtualDisplay(const QString &id) const {
    QDBusInterface iface = makeVDInterface();
    if (!iface.isValid()) return {};
    // Fire remove, then fetch authoritative list to avoid marshalling quirks
    iface.call(QStringLiteral("RemoveVirtualDisplay"), id);
    QDBusReply<QVariantList> list = iface.call(QStringLiteral("ListVirtualDisplays"));
    return list.isValid() ? list.value() : QVariantList{};
}

bool BreezyDesktopEffectConfig::dbusCurvedDisplaySupported() const {
    QDBusInterface iface = makeVDInterface();
    if (!iface.isValid()) return false;
    QDBusReply<bool> reply = iface.call(QStringLiteral("CurvedDisplaySupported"));
    return reply.isValid() && reply.value();
}

void BreezyDesktopEffectConfig::renderVirtualDisplays(const QVariantList &rows) {
    auto listContainer = widget()->findChild<QWidget*>(QStringLiteral("widgetVirtualDisplayList"));
    auto listLayout = listContainer ? qobject_cast<QVBoxLayout*>(listContainer->layout()) : nullptr;
    if (!listContainer || !listLayout) return;

    while (QLayoutItem *child = listLayout->takeAt(0)) {
        if (auto w = child->widget()) w->deleteLater();
        delete child;
    }

    const bool hasRows = !rows.isEmpty();
    listContainer->setVisible(hasRows);
    listContainer->setEnabled(hasRows);

    auto toMapCompat = [](const QVariant &v) -> QVariantMap {
        if (v.metaType().id() == QMetaType::QVariantMap) {
            return v.toMap();
        }
        if (v.canConvert<QDBusVariant>()) {
            const QDBusVariant dv = v.value<QDBusVariant>();
            if (dv.variant().metaType().id() == QMetaType::QVariantMap) {
                return dv.variant().toMap();
            }
        }
        if (v.metaType().id() == qMetaTypeId<QDBusArgument>()) {
            const QDBusArgument arg = v.value<QDBusArgument>();
            QVariantMap map;
            arg.beginMap();
            while (!arg.atEnd()) {
                arg.beginMapEntry();
                QString key; QVariant val;
                QDBusArgument &nonConst = const_cast<QDBusArgument&>(arg);
                nonConst >> key >> val;
                arg.endMapEntry();
                map.insert(key, val);
            }
            arg.endMap();
            return map;
        }
        return QVariantMap{};
    };

    auto unwrapValue = [](QVariant v) -> QVariant {
        if (v.canConvert<QDBusVariant>()) {
            const QDBusVariant dv = v.value<QDBusVariant>();
            return dv.variant();
        }
        return v;
    };

    for (const QVariant &rowVar : rows) {
        const QVariantMap row = toMapCompat(rowVar);
        const QString id = unwrapValue(row.value(QStringLiteral("id"))).toString();
        const int w = unwrapValue(row.value(QStringLiteral("width"))).toInt();
        const int h = unwrapValue(row.value(QStringLiteral("height"))).toInt();

        auto *rowWidget = new VirtualDisplayRow(listContainer);
        rowWidget->setInfo(id, w, h);
        connect(rowWidget, &VirtualDisplayRow::removeRequested, this, [this](const QString &vid) {
            auto list = dbusRemoveVirtualDisplay(vid);
            renderVirtualDisplays(list);
        });
        listLayout->addWidget(rowWidget);
    }
}

void BreezyDesktopEffectConfig::updateDriverEnabled()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    if (driverEnabled(configJsonOpt) == ui.EffectEnabled->isChecked()) {
        return;
    }

    QJsonObject newConfig = QJsonObject();
    if (configJsonOpt) {
        newConfig = configJsonOpt.value();
    }
    if (ui.EffectEnabled->isChecked()) {
        newConfig.insert(QStringLiteral("disabled"), false);
        newConfig.insert(QStringLiteral("output_mode"), QStringLiteral("external_only"));
        newConfig.insert(QStringLiteral("external_mode"), QStringLiteral("breezy_desktop"));
    } else {
        newConfig.insert(QStringLiteral("external_mode"), QStringLiteral("none"));
    }
    if (!XRDriverIPC::instance().writeConfig(newConfig)) {
        QSignalBlocker block(ui.EffectEnabled);
        ui.EffectEnabled->setChecked(driverEnabled(configJsonOpt));
        ui.labelDeviceConnectionStatus->setText(QStringLiteral("Il servizio non ha confermato il comando XR."));
    }
}

bool BreezyDesktopEffectConfig::driverEnabled(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return false;
    auto configJson = configJsonOpt.value();
    bool driverDisabled = configJson.value(QStringLiteral("disabled")).toBool();
    QString driverOutputMode = configJson.value(QStringLiteral("output_mode")).toString();
    QJsonArray driverExternalMode = configJson.value(QStringLiteral("external_mode")).toArray();
    return !driverDisabled &&
           driverOutputMode == QStringLiteral("external_only") &&
           driverExternalMode.contains(QJsonValue(QStringLiteral("breezy_desktop")));
}

void BreezyDesktopEffectConfig::pollDriverState()
{
    auto &bridge=XRDriverIPC::instance();
    QJsonObject stateJson,configJson;
    bool fromSnapshot=readPanelState(stateJson,configJson);
    if (!fromSnapshot) {
        const auto st=bridge.retrieveDriverState();
        const auto cfg=bridge.retrieveConfig();
        if (!st || !cfg) {
            logPanelStatus(this,QStringLiteral("nessun dato recente e servizio non raggiungibile"));
            ui.labelDeviceConnectionStatus->setText(QStringLiteral("Servizio non raggiungibile. Apri Controlla RayNeo sul desktop."));
            ui.EffectEnabled->setEnabled(false);
            QSignalBlocker block(ui.EffectEnabled);
            ui.EffectEnabled->setChecked(false);
            m_deviceConnected=false;
            widget()->findChild<QLabel*>("rayneoRate")->setText(QStringLiteral("Nessun dato"));
            widget()->findChild<QPushButton*>("rayneoCenter")->setEnabled(false);
            widget()->findChild<QPushButton*>("rayneoCal")->setEnabled(false);
            return;
        }
        stateJson=*st;
        configJson=*cfg;
    }
    const std::optional<QJsonObject> stateJsonOpt{stateJson},configJsonOpt{configJson};
    const QString channel=fromSnapshot?QStringLiteral("stato locale"):QStringLiteral("socket");
    logPanelStatus(this,channel+(stateJson.value(QStringLiteral("connected")).toBool() ?
        QStringLiteral(" · sensore connesso") : QStringLiteral(" · sensore in attesa")));
    QSignalBlocker b0(ui.EffectEnabled),b1(ui.SmoothFollowEnabled),b2(ui.SmoothFollowTrackYaw),b3(ui.SmoothFollowTrackPitch),b4(ui.SmoothFollowTrackRoll),
        b5(ui.InvertImuX),b6(ui.InvertImuY),b7(ui.InvertImuZ),b8(ui.UsePitchAdjustmentOverride),b9(ui.NeckSaverHorizontalMultiplier),
        b10(ui.NeckSaverVerticalMultiplier),b11(ui.DeadZoneThresholdDeg);

    m_connectedDeviceBrand = stateJson.value(QStringLiteral("connected_device_brand")).toString();
    m_connectedDeviceModel = stateJson.value(QStringLiteral("connected_device_model")).toString();
    m_connectedDeviceFullDistanceCm = stateJson.value(QStringLiteral("connected_device_full_distance_cm")).toDouble(0.0);
    m_connectedDeviceFullSizeCm = stateJson.value(QStringLiteral("connected_device_full_size_cm")).toDouble(0.0);
    m_connectedDevicePoseHasPosition = stateJson.value(QStringLiteral("connected_device_pose_has_position")).toBool(false);
    m_connectedDevicePossibleImuMisalignment = stateJson.value(QStringLiteral("connected_device_possible_imu_misalignment")).toBool(false);

    applyDistanceLabelFormatters();

    const bool smoothFollow = smoothFollowEnabled(stateJsonOpt);
    if (ui.SmoothFollowEnabled->isChecked() != smoothFollow) {
        ui.SmoothFollowEnabled->setChecked(smoothFollow);

        ui.kcfg_FocusedDisplayDistance->setEnabled(ui.kcfg_ZoomOnFocusEnabled->isChecked() || smoothFollow);
    }

    const bool wasDeviceConnected = m_deviceConnected;
    m_deviceConnected = !m_connectedDeviceBrand.isEmpty() && !m_connectedDeviceModel.isEmpty();
    if (!m_driverStateInitialized || m_deviceConnected != wasDeviceConnected) {
        ui.labelDeviceConnectionStatus->setText(m_deviceConnected ?
            QStringLiteral("%1 %2 connected").arg(m_connectedDeviceBrand, m_connectedDeviceModel) :
            QStringLiteral("No device connected"));
    }

    if (m_deviceConnected) {
        if (!dbusCurvedDisplaySupported()) {
            if (m_curvedDisplaySupported) {
                m_curvedDisplaySupported = false;
                ui.kcfg_CurvedDisplay->setEnabled(false);
                ui.kcfg_CurvedDisplay->setToolTip(QObject::tr("This feature requires Qt version 6.6 or higher"));
            }
        } else {
            if (!m_curvedDisplaySupported) {
                m_curvedDisplaySupported = true;
                ui.kcfg_CurvedDisplay->setEnabled(true);
                ui.kcfg_CurvedDisplay->setToolTip(QString());
            }
        }
    }

    bool effectEnabled = driverEnabled(configJsonOpt);
    if (ui.EffectEnabled->isChecked() != effectEnabled) ui.EffectEnabled->setChecked(effectEnabled);
    bool multitap = multitapEnabled(configJsonOpt);
    if (ui.EnableMultitap->isChecked() != multitap) ui.EnableMultitap->setChecked(multitap);

    const bool trackYaw = smoothFollowTrackYawEnabled(configJsonOpt);
    if (ui.SmoothFollowTrackYaw->isChecked() != trackYaw)
        ui.SmoothFollowTrackYaw->setChecked(trackYaw);
    const bool trackPitch = smoothFollowTrackPitchEnabled(configJsonOpt);
    if (ui.SmoothFollowTrackPitch->isChecked() != trackPitch)
        ui.SmoothFollowTrackPitch->setChecked(trackPitch);
    const bool trackRoll = smoothFollowTrackRollEnabled(configJsonOpt);
    if (ui.SmoothFollowTrackRoll->isChecked() != trackRoll)
        ui.SmoothFollowTrackRoll->setChecked(trackRoll);

    const bool invertX = invertXAxisEnabled(configJsonOpt);
    if (ui.InvertImuX->isChecked() != invertX)
        ui.InvertImuX->setChecked(invertX);

    const bool invertY = invertYAxisEnabled(configJsonOpt);
    if (ui.InvertImuY->isChecked() != invertY)
        ui.InvertImuY->setChecked(invertY);

    const bool invertZ = invertZAxisEnabled(configJsonOpt);
    if (ui.InvertImuZ->isChecked() != invertZ)
        ui.InvertImuZ->setChecked(invertZ);

    const bool pitchOverride = usePitchAdjustmentOverrideEnabled(configJsonOpt);
    if (ui.UsePitchAdjustmentOverride->isChecked() != pitchOverride)
        ui.UsePitchAdjustmentOverride->setChecked(pitchOverride);

    const double pitchAdjustment = pitchAdjustmentDegrees(configJsonOpt);
    const int pitchAdjustmentRaw = static_cast<int>(std::round(pitchAdjustment * 10.0));
    if (!ui.kcfg_ImuPitchAdjustmentDegrees->isSliderDown() &&
        ui.kcfg_ImuPitchAdjustmentDegrees->value() != pitchAdjustmentRaw) {
        QSignalBlocker b(ui.kcfg_ImuPitchAdjustmentDegrees);
        ui.kcfg_ImuPitchAdjustmentDegrees->setValue(pitchAdjustmentRaw);
    }

    const double horiz = neckSaverHorizontalMultiplier(configJsonOpt);
    const int horizInt = static_cast<int>(std::round(horiz * 100.0));
    if (ui.NeckSaverHorizontalMultiplier->value() != horizInt) {
        ui.NeckSaverHorizontalMultiplier->setValue(horizInt);
    }
    const double vert  = neckSaverVerticalMultiplier(configJsonOpt);
    const int vertInt = static_cast<int>(std::round(vert * 100.0));
    if (ui.NeckSaverVerticalMultiplier->value() != vertInt) {
        ui.NeckSaverVerticalMultiplier->setValue(vertInt);
    }

    const double dz = deadZoneThresholdDeg(configJsonOpt);
    const int dzInt = static_cast<int>(std::round(dz * 10.0));
    if (ui.DeadZoneThresholdDeg->value() != dzInt) {
        ui.DeadZoneThresholdDeg->setValue(dzInt);
    }

    updateImuControlsVisibility();

    const bool ready=stateJson.value(QStringLiteral("connected")).toBool();
    const bool calibrating=stateJson.value(QStringLiteral("calibrating")).toBool();
    ui.labelDeviceConnectionStatus->setText(ready ?
        (effectEnabled ? QStringLiteral("RayNeo Glass · XR attivo") : QStringLiteral("RayNeo Glass · pronto")) :
        stateJson.value(QStringLiteral("status")).toString());
    ui.EffectEnabled->setEnabled(ready && property("rayneoEffectLoaded").toBool());
    auto rate=widget()->findChild<QLabel*>("rayneoRate");
    rate->setText(ready ? QStringLiteral("%1 Hz · driver locale").arg(stateJson.value(QStringLiteral("hz")).toDouble(),0,'f',1)
        : QStringLiteral("Nessun dato"));
    auto drift=widget()->findChild<QCheckBox*>("rayneoDrift");
    drift->setChecked(configJsonOpt->value(QStringLiteral("compensate_drift")).toBool());
    widget()->findChild<QPushButton*>("rayneoCenter")->setEnabled(ready);
    widget()->findChild<QPushButton*>("rayneoCal")->setEnabled(ready && !calibrating && drift->isChecked());
    auto status=widget()->findChild<QLabel*>("rayneoEstimate");
    status->setText(!drift->isChecked() ? QStringLiteral("Correzione disattivata") :
        QStringLiteral("%1 · %2 °/min").arg(stateJson.value(QStringLiteral("calibration")).toString())
            .arg(stateJson.value(QStringLiteral("drift")).toDouble(),0,'f',2));
    auto speed=widget()->findChild<QSpinBox*>("rayneoResponse");
    if (!speed->hasFocus()) {
        QSignalBlocker b(speed);
        speed->setValue(configJsonOpt->value(QStringLiteral("response_ms")).toInt(210));
    }

    m_driverStateInitialized = true;
}

QString BreezyDesktopEffectConfig::measurementUnitsFromUi() const
{
    if (!ui.comboMeasurementUnits) return QStringLiteral("cm");
    const QString v = ui.comboMeasurementUnits->currentData().toString();
    if (v == QLatin1String("in")) return QStringLiteral("in");
    return QStringLiteral("cm");
}

void BreezyDesktopEffectConfig::applyDistanceLabelFormatters()
{
    auto *focused = ui.kcfg_FocusedDisplayDistance;
    auto *all = ui.kcfg_AllDisplaysDistance;
    if (!focused || !all) {
        return;
    }

    // Only apply the unit conversion labels when the driver reports positional tracking.
    if (!m_connectedDevicePoseHasPosition) {
        focused->clearValueToDisplayStringFn();
        all->clearValueToDisplayStringFn();
        focused->setValueUnitsSuffix(QString());
        all->setValueUnitsSuffix(QString());
        return;
    }

    const double fullCm = static_cast<double>(m_connectedDeviceFullDistanceCm);
    const QString units = measurementUnitsFromUi();
    const QLocale loc;

    // Units should appear only in the floating value bubble, not on tick labels.
    focused->setValueUnitsSuffix(units);
    all->setValueUnitsSuffix(units);

    LabeledSlider::ValueToDisplayStringFn fn = [fullCm, units, loc](int raw) -> QString {
        if (fullCm <= 0.0) return QString();
        const double ratio = static_cast<double>(raw) / 100.0; // slider uses a 2-decimal fixed-point scale
        const double cm = ratio * fullCm;
        if (units == QLatin1String("in")) {
            const double inches = cm / 2.54;
            return loc.toString(inches, 'f', 1);
        }
        return loc.toString(cm, 'f', 0);
    };

    focused->setValueToDisplayStringFn(fn);
    all->setValueToDisplayStringFn(fn);
}

double BreezyDesktopEffectConfig::neckSaverHorizontalMultiplier(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return 1.0;
    const QJsonValue jv = configJsonOpt->value(QStringLiteral("neck_saver_horizontal_multiplier"));
    const double v = jv.isDouble() ? jv.toDouble() : 1.0;
    if (v < 1.0) return 1.0;
    if (v > 2.5) return 2.5;
    return v;
}

double BreezyDesktopEffectConfig::neckSaverVerticalMultiplier(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return 1.0;
    const QJsonValue jv = configJsonOpt->value(QStringLiteral("neck_saver_vertical_multiplier"));
    const double v = jv.isDouble() ? jv.toDouble() : 1.0;
    if (v < 1.0) return 1.0;
    if (v > 2.5) return 2.5;
    return v;
}

double BreezyDesktopEffectConfig::deadZoneThresholdDeg(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return 0.0;
    const QJsonValue jv = configJsonOpt->value(QStringLiteral("dead_zone_threshold_deg"));
    const double v = jv.isDouble() ? jv.toDouble() : 0.0;
    if (v < 0.0) return 0.0;
    if (v > 5.0) return 5.0;
    return v;
}

void BreezyDesktopEffectConfig::updateNeckSaverHorizontal()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    double val = ui.NeckSaverHorizontalMultiplier->value() / 100.0;
    if (neckSaverHorizontalMultiplier(configJsonOpt) == val) return;

    QJsonObject newConfig = configJsonOpt ? configJsonOpt.value() : QJsonObject();
    newConfig.insert(QStringLiteral("neck_saver_horizontal_multiplier"), val);
    XRDriverIPC::instance().writeConfig(newConfig);
}

void BreezyDesktopEffectConfig::updateNeckSaverVertical()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    double val = ui.NeckSaverVerticalMultiplier->value() / 100.0;
    if (neckSaverVerticalMultiplier(configJsonOpt) == val) return;

    QJsonObject newConfig = configJsonOpt ? configJsonOpt.value() : QJsonObject();
    newConfig.insert(QStringLiteral("neck_saver_vertical_multiplier"), val);
    XRDriverIPC::instance().writeConfig(newConfig);
}

void BreezyDesktopEffectConfig::updateDeadZoneThresholdDeg()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();

    int raw = ui.DeadZoneThresholdDeg->value();
    const int clampedRaw = std::clamp(raw, 0, 50);
    if (raw != clampedRaw) {
        QSignalBlocker b(ui.DeadZoneThresholdDeg);
        ui.DeadZoneThresholdDeg->setValue(clampedRaw);
        raw = clampedRaw;
    }

    double val = raw / 10.0;
    val = std::clamp(val, 0.0, 5.0);

    const double current = deadZoneThresholdDeg(configJsonOpt);
    if (std::abs(current - val) < 1e-9) return;

    QJsonObject newConfig = configJsonOpt ? configJsonOpt.value() : QJsonObject();
    newConfig.insert(QStringLiteral("dead_zone_threshold_deg"), val);
    XRDriverIPC::instance().writeConfig(newConfig);
}

bool BreezyDesktopEffectConfig::multitapEnabled(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return false;
    auto configJson = configJsonOpt.value();
    return configJson.value(QStringLiteral("multi_tap_enabled")).toBool();
}

bool BreezyDesktopEffectConfig::smoothFollowEnabled(std::optional<QJsonObject> stateJsonOpt)
{
    if (!stateJsonOpt) return false;
    auto stateJson = stateJsonOpt.value();
    return stateJson.value(QStringLiteral("breezy_desktop_smooth_follow_enabled")).toBool();
}

void BreezyDesktopEffectConfig::updateMultitapEnabled()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    if (multitapEnabled(configJsonOpt) == ui.EnableMultitap->isChecked()) {
        return;
    }

    QJsonObject newConfig = QJsonObject();
    if (configJsonOpt) {
        newConfig = configJsonOpt.value();
    }
    newConfig.insert(QStringLiteral("multi_tap_enabled"), ui.EnableMultitap->isChecked());
    XRDriverIPC::instance().writeConfig(newConfig);
}

void BreezyDesktopEffectConfig::updateSmoothFollowEnabled()
{
    auto stateJsonOpt = XRDriverIPC::instance().retrieveDriverState();
    if (smoothFollowEnabled(stateJsonOpt) == ui.SmoothFollowEnabled->isChecked()) {
        return;
    }
    bool enabled = ui.SmoothFollowEnabled->isChecked();
    QJsonObject flags;
    flags.insert(QStringLiteral("enable_breezy_desktop_smooth_follow"), enabled);
    XRDriverIPC::instance().writeControlFlags(flags);

    ui.kcfg_FocusedDisplayDistance->setEnabled(ui.kcfg_ZoomOnFocusEnabled->isChecked() || enabled);
}

bool BreezyDesktopEffectConfig::smoothFollowTrackYawEnabled(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return true; // fallback if config missing entirely
    return configJsonOpt->value(QStringLiteral("smooth_follow_track_yaw")).toBool();
}

bool BreezyDesktopEffectConfig::smoothFollowTrackPitchEnabled(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return true; // fallback if config missing entirely
    return configJsonOpt->value(QStringLiteral("smooth_follow_track_pitch")).toBool();
}

bool BreezyDesktopEffectConfig::smoothFollowTrackRollEnabled(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return false; // fallback if config missing entirely
    return configJsonOpt->value(QStringLiteral("smooth_follow_track_roll")).toBool();
}

bool BreezyDesktopEffectConfig::invertXAxisEnabled(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return false;
    return configJsonOpt->value(QStringLiteral("invert_x")).toBool();
}

bool BreezyDesktopEffectConfig::invertYAxisEnabled(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return false;
    return configJsonOpt->value(QStringLiteral("invert_y")).toBool();
}

bool BreezyDesktopEffectConfig::invertZAxisEnabled(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return false;
    return configJsonOpt->value(QStringLiteral("invert_z")).toBool();
}

bool BreezyDesktopEffectConfig::usePitchAdjustmentOverrideEnabled(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return false;
    return configJsonOpt->value(QStringLiteral("use_pitch_adjustment_override")).toBool();
}

double BreezyDesktopEffectConfig::pitchAdjustmentDegrees(std::optional<QJsonObject> configJsonOpt)
{
    if (!configJsonOpt) return 0.0;
    const QJsonValue jv = configJsonOpt->value(QStringLiteral("pitch_adjustment_degrees"));
    const double v = jv.isDouble() ? jv.toDouble() : 0.0;
    if (v < -20.0) return -20.0;
    if (v > 20.0) return 20.0;
    return v;
}

void BreezyDesktopEffectConfig::updateImuControlsVisibility()
{
    const bool visible = m_connectedDevicePossibleImuMisalignment;
    if (auto *group = widget()->findChild<QWidget*>(QStringLiteral("widgetImuAdjustments"))) {
        group->setVisible(visible);
    }

    if (auto *pitchWidget = widget()->findChild<QWidget*>(QStringLiteral("widgetPitchAdjustment"))) {
        const bool pitchVisible = visible && ui.UsePitchAdjustmentOverride->isChecked();
        pitchWidget->setVisible(pitchVisible);
    }
}

void BreezyDesktopEffectConfig::updateInvertXAxis()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    const bool current = invertXAxisEnabled(configJsonOpt);
    const bool desired = ui.InvertImuX->isChecked();
    if (current == desired) return;

    QJsonObject newConfig = configJsonOpt ? configJsonOpt.value() : QJsonObject();
    newConfig.insert(QStringLiteral("invert_x"), desired);
    XRDriverIPC::instance().writeConfig(newConfig);
}

void BreezyDesktopEffectConfig::updateInvertYAxis()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    const bool current = invertYAxisEnabled(configJsonOpt);
    const bool desired = ui.InvertImuY->isChecked();
    if (current == desired) return;

    QJsonObject newConfig = configJsonOpt ? configJsonOpt.value() : QJsonObject();
    newConfig.insert(QStringLiteral("invert_y"), desired);
    XRDriverIPC::instance().writeConfig(newConfig);
}

void BreezyDesktopEffectConfig::updateInvertZAxis()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    const bool current = invertZAxisEnabled(configJsonOpt);
    const bool desired = ui.InvertImuZ->isChecked();
    if (current == desired) return;

    QJsonObject newConfig = configJsonOpt ? configJsonOpt.value() : QJsonObject();
    newConfig.insert(QStringLiteral("invert_z"), desired);
    XRDriverIPC::instance().writeConfig(newConfig);
}

void BreezyDesktopEffectConfig::updateUsePitchAdjustmentOverride()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    const bool current = usePitchAdjustmentOverrideEnabled(configJsonOpt);
    const bool desired = ui.UsePitchAdjustmentOverride->isChecked();
    if (current != desired) {
        QJsonObject newConfig = configJsonOpt ? configJsonOpt.value() : QJsonObject();
        newConfig.insert(QStringLiteral("use_pitch_adjustment_override"), desired);
        XRDriverIPC::instance().writeConfig(newConfig);
    }

    updateImuControlsVisibility();
}

void BreezyDesktopEffectConfig::updatePitchAdjustmentDegrees()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    const double current = pitchAdjustmentDegrees(configJsonOpt);
    const double desired = std::clamp(ui.kcfg_ImuPitchAdjustmentDegrees->value() / 10.0, -20.0, 20.0);
    if (std::abs(current - desired) < 1e-9) return;

    QJsonObject newConfig = configJsonOpt ? configJsonOpt.value() : QJsonObject();
    newConfig.insert(QStringLiteral("pitch_adjustment_degrees"), desired);
    XRDriverIPC::instance().writeConfig(newConfig);
}

void BreezyDesktopEffectConfig::updateSmoothFollowTrackYaw()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    const bool current = smoothFollowTrackYawEnabled(configJsonOpt);
    const bool desired = ui.SmoothFollowTrackYaw->isChecked();
    if (current == desired) return;

    QJsonObject newConfig = configJsonOpt ? configJsonOpt.value() : QJsonObject();
    newConfig.insert(QStringLiteral("smooth_follow_track_yaw"), desired);
    XRDriverIPC::instance().writeConfig(newConfig);
}

void BreezyDesktopEffectConfig::updateSmoothFollowTrackPitch()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    const bool current = smoothFollowTrackPitchEnabled(configJsonOpt);
    const bool desired = ui.SmoothFollowTrackPitch->isChecked();
    if (current == desired) return;

    QJsonObject newConfig = configJsonOpt ? configJsonOpt.value() : QJsonObject();
    newConfig.insert(QStringLiteral("smooth_follow_track_pitch"), desired);
    XRDriverIPC::instance().writeConfig(newConfig);
}

void BreezyDesktopEffectConfig::updateSmoothFollowTrackRoll()
{
    auto configJsonOpt = XRDriverIPC::instance().retrieveConfig();
    const bool current = smoothFollowTrackRollEnabled(configJsonOpt);
    const bool desired = ui.SmoothFollowTrackRoll->isChecked();
    if (current == desired) return;

    QJsonObject newConfig = configJsonOpt ? configJsonOpt.value() : QJsonObject();
    newConfig.insert(QStringLiteral("smooth_follow_track_roll"), desired);
    XRDriverIPC::instance().writeConfig(newConfig);
}

void BreezyDesktopEffectConfig::showStatus(QLabel *label, bool success, const QString &message) {
    if (!label) return;
    QPalette pal = label->palette();
    pal.setColor(QPalette::WindowText, success ? QColor(Qt::darkGreen) : QColor(Qt::red));
    label->setPalette(pal);
    label->setText(message);
    label->setVisible(true);
}

void BreezyDesktopEffectConfig::setRequestInProgress(std::initializer_list<QObject*> widgets, bool inProgress) {
    for (auto *obj : widgets) {
        if (auto *w = qobject_cast<QWidget*>(obj)) {
            w->setEnabled(!inProgress);
        }
    }
}

#include "breezydesktopeffectkcm.moc"
