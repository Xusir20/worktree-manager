#pragma once

#include "model/Types.h"

#include <QDialog>
#include <QHash>
#include <QList>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;

namespace wt {

class AiConfigWidget;

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    SettingsDialog(
        const AppSettings &settings,
        const QList<ProjectInfo> &projects,
        const QList<IdeInfo> &installedIdes,
        QWidget *parent = nullptr
    );

    AppSettings resultSettings() const;
    QList<ProjectConfig> modifiedProjectConfigs() const;

private:
    void onAddScanRoot();
    void onRemoveScanRoot();
    void onBrowseWorktreeBase();
    void onBrowseRecycleDir();
    void onProjectSelectionChanged(int index);
    void saveCurrentProjectDraft();

    AppSettings m_settings;
    QList<ProjectInfo> m_projects;
    QList<IdeInfo> m_installedIdes;
    QHash<QString, ProjectConfig> m_projectDrafts;
    int m_lastProjectIndex = -1;

    QListWidget *m_scanRootsList = nullptr;
    QLineEdit *m_worktreeBaseEdit = nullptr;
    QLineEdit *m_recycleDirEdit = nullptr;
    QComboBox *m_defaultIdeCombo = nullptr;
    QComboBox *m_themeCombo = nullptr;
    QCheckBox *m_syncGitDescCheck = nullptr;
    QCheckBox *m_minimizeTrayCheck = nullptr;
    QCheckBox *m_autoOpenIdeCheck = nullptr;

    QComboBox *m_projectSelectCombo = nullptr;
    QComboBox *m_projectIdeCombo = nullptr;
    QLineEdit *m_projectSyncFilesEdit = nullptr;
    QComboBox *m_projectSyncModeCombo = nullptr;

    AiConfigWidget *m_aiConfigWidget = nullptr;
};

} // namespace wt
