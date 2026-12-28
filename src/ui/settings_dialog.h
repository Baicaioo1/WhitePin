#pragma once

#include "app/settings.h"

#include <QDialog>
#include <QVector>

class LiquidSegmentedBar;
class MacSwitch;
class QComboBox;
class QDoubleSpinBox;
class QFileDialog;
class QKeySequenceEdit;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class TranslateService;

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SettingsDialog(
        const AppSettings& current,
        TranslateService* translateService = nullptr,
        QWidget* parent = nullptr);

    void setSettings(const AppSettings& s);
    AppSettings currentSettings() const;
    void syncUpdatePreferences(bool autoCheckUpdates, bool suppressUpdatePrompts, const QString& ignoredVersion);
    void refreshPlatformPermissionSummary();
    static QFileDialog* createSaveDirDialog(QWidget* parent, const QString& initialDir);

    int majorCategoryCount() const;
    int currentMajorCategory() const;
    void selectMajorCategory(int index);
    int subCategoryCount() const;
    void selectSubCategory(int index);

signals:
    void settingsApplied(const AppSettings& settings);
    void autostartToggled(bool enabled, bool elevated);
    void checkUpdatesRequested();
    void showWhatsNewRequested();
    void autoCheckToggled(bool enabled);
    void suppressPromptsToggled(bool suppressed);
    void ignoredVersionCleared();
    void macPermissionsRequested();
    void elevateRestartRequested();

protected:
    void showEvent(QShowEvent* event) override;

private:
    struct SubItemDef {
        QString label;
        int stackIndex = 0;
        int iconId = 0;
    };

    void rebuildSubSidebarForMajor(int majorIdx, int preferredSub = 0);
    void adaptHeightToCurrentPage(bool preserveTopEdge = true);
    void onProviderChanged(int index);
    void updateProviderFieldVisibility();
    void testTranslationConnection();
    void updatePrivilegeBadge();

    TranslateService* m_translateService = nullptr;
    quint64 m_testReqId = 0;

    // Two-level Liquid Glass navigation
    LiquidSegmentedBar* m_topCategoryBar = nullptr;
    QLabel* m_subGroupTitle = nullptr;
    QListWidget* m_subSidebar = nullptr;
    QStackedWidget* m_stack = nullptr;
    QVector<QVector<SubItemDef>> m_categoryTree;
    int m_currentMajor = 0;

    // General -> Shortcuts
    QKeySequenceEdit* m_hkCapture = nullptr;
    QKeySequenceEdit* m_hkTranslateCapture = nullptr;
    QKeySequenceEdit* m_hkPin = nullptr;
    QKeySequenceEdit* m_hkTogglePins = nullptr;
    QKeySequenceEdit* m_hkDisableCt = nullptr;

    // General -> Capture & Pin
    QSlider* m_cornerRadiusSlider = nullptr;
    QSpinBox* m_cornerRadiusSpin = nullptr;
    QComboBox* m_doubleClickCombo = nullptr;
    QComboBox* m_ocrLangCombo = nullptr;

    // General -> Startup & Privileges
    MacSwitch* m_autostartSwitch = nullptr;
    MacSwitch* m_autostartElevatedSwitch = nullptr;
    QWidget* m_autostartElevatedRow = nullptr;
    QLabel* m_privilegeStatusLabel = nullptr;
    QPushButton* m_elevateRestartBtn = nullptr;
    QLabel* m_macPermSummaryLabel = nullptr;

    // Translation -> Provider & Endpoint
    QComboBox* m_transDisplayCombo = nullptr;
    QComboBox* m_transProviderCombo = nullptr;
    QLineEdit* m_transServiceNameEdit = nullptr;
    QLineEdit* m_transUrlEdit = nullptr;
    QWidget* m_transUrlRow = nullptr;
    QLineEdit* m_transKeyEdit = nullptr;
    QPushButton* m_transKeyShowBtn = nullptr;
    QWidget* m_transKeyRow = nullptr;
    QComboBox* m_transModelCombo = nullptr;
    QLineEdit* m_transCustomModelEdit = nullptr;
    QPushButton* m_transCustomModelBtn = nullptr;
    QWidget* m_transModelRow = nullptr;
    QLineEdit* m_transAppIdEdit = nullptr;
    QWidget* m_transAppIdRow = nullptr;
    QComboBox* m_transTargetCombo = nullptr;
    QLabel* m_transHintLabel = nullptr;
    QLabel* m_transTestStatus = nullptr;

    // Translation -> AI Model Parameters
    QLabel* m_aiInactiveNote = nullptr;
    QWidget* m_aiGroup = nullptr;
    QComboBox* m_transPromptCombo = nullptr;
    QDoubleSpinBox* m_transTempSpin = nullptr;
    QDoubleSpinBox* m_transTopPSpin = nullptr;
    QSpinBox* m_transMaxTokensSpin = nullptr;
    QComboBox* m_transThinkingCombo = nullptr;
    QSpinBox* m_transTimeoutSpin = nullptr;
    QSpinBox* m_transMaxRpsSpin = nullptr;
    QPlainTextEdit* m_transExtraBodyEdit = nullptr;
    QPlainTextEdit* m_transSystemPromptEdit = nullptr;
    QPlainTextEdit* m_transUserPromptEdit = nullptr;
    QPlainTextEdit* m_transExtraHeadersEdit = nullptr;

    // Translation -> Custom Endpoint
    QLabel* m_customInactiveNote = nullptr;
    QWidget* m_customGroup = nullptr;
    QLineEdit* m_transAuthHeaderEdit = nullptr;
    QPlainTextEdit* m_transCustomBodyEdit = nullptr;
    QLineEdit* m_transResultPathEdit = nullptr;

    // Record & Save
    QLineEdit* m_saveDirEdit = nullptr;
    QComboBox* m_saveFormatCombo = nullptr;
    QSpinBox* m_jpegQualitySpin = nullptr;
    QComboBox* m_scrollModeCombo = nullptr;
    QComboBox* m_scrollSpeedCombo = nullptr;
    QComboBox* m_scrollMaxHeightCombo = nullptr;
    MacSwitch* m_scrollCropSidebarsSwitch = nullptr;
    MacSwitch* m_scrollAutoToTopSwitch = nullptr;
    MacSwitch* m_scrollAutoStopSwitch = nullptr;
    QComboBox* m_recordModeCombo = nullptr;
    QComboBox* m_recordFormatCombo = nullptr;
    QComboBox* m_recordFpsCombo = nullptr;
    MacSwitch* m_recordCursorSwitch = nullptr;

    // Software Update
    QComboBox* m_updateMirrorCombo = nullptr;
    MacSwitch* m_autoCheckUpdatesSwitch = nullptr;
    MacSwitch* m_suppressUpdatePromptsSwitch = nullptr;
    QWidget* m_ignoredVersionRow = nullptr;
    QLabel* m_ignoredVersionLabel = nullptr;
    QWidget* m_topBar = nullptr;
    QWidget* m_rightPane = nullptr;
    QString m_ignoredUpdateVersion;
    QString m_cachedLastSeenVersion;

    bool m_styled = false;
    bool m_suppressProviderPreset = false;
};
