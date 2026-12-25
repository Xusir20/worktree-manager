#pragma once

#include "model/Types.h"

#include <QDialog>
#include <QList>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QVBoxLayout;
class QWidget;

namespace wt {

class AiBranchGenerator;
class MetadataStore;

class CreateWorktreeDialog : public QDialog {
    Q_OBJECT

public:
    CreateWorktreeDialog(
        const QList<ProjectInfo> &projects,
        const AppSettings &settings,
        const QString &preselectedRepoPath,
        QWidget *parent = nullptr,
        const QString &preselectedExistingBranch = {},
        MetadataStore *store = nullptr
    );
    ~CreateWorktreeDialog() override;

    CreateWorktreeRequest buildRequest() const;
    bool openIdeAfterCreate() const;
    QString selectedRepoPath() const;
    AppSettings currentSettings() const;

signals:
    void settingsUpdated(const AppSettings &settings);

private:
    void onProjectChanged(int index);
    void onBranchModeChanged();
    void onBaseBranchChanged();
    void onAiGenerateClicked();
    void onOpenAiConfigClicked();
    void onCandidateSelected(const QString &branchName);
    void updateAiButtonTooltip();
    void updateAiPanelVisibility();
    void clearAiCandidates();
    void renderAiCandidates(const QStringList &candidates);
    void updateCandidateSelectionHighlight(const QString &selectedBranch);
    void setAiStatus(const QString &text, const QString &state = QString());
    void updateTargetPathPreview();
    void validateAndAccept();
    QString currentBaseRef() const;
    QString resolveAiInputText() const;

    QList<ProjectInfo> m_projects;
    AppSettings m_settings;
    MetadataStore *m_store = nullptr;
    AiBranchGenerator *m_aiGenerator = nullptr;

    QFormLayout *m_formLayout = nullptr;
    QComboBox *m_projectCombo = nullptr;
    QRadioButton *m_newBranchRadio = nullptr;
    QRadioButton *m_existingBranchRadio = nullptr;
    QComboBox *m_baseBranchCombo = nullptr;
    QLineEdit *m_newBranchEdit = nullptr;
    QWidget *m_newBranchRowWidget = nullptr;
    QPushButton *m_aiGenerateBtn = nullptr;
    QPushButton *m_aiConfigBtn = nullptr;
    QWidget *m_aiPanelWidget = nullptr;
    QLabel *m_aiStatusLabel = nullptr;
    QWidget *m_aiCandidatesContainer = nullptr;
    QVBoxLayout *m_aiCandidatesLayout = nullptr;
    QList<QPushButton *> m_candidateButtons;
    QComboBox *m_existingBranchCombo = nullptr;
    QLabel *m_baseBranchLabel = nullptr;
    QLabel *m_newBranchLabel = nullptr;
    QLabel *m_existingBranchLabel = nullptr;
    QLabel *m_targetPathLabel = nullptr;
    QLineEdit *m_noteEdit = nullptr;
    QComboBox *m_statusCombo = nullptr;
    QLineEdit *m_syncFilesEdit = nullptr;
    QComboBox *m_syncModeCombo = nullptr;
    QCheckBox *m_fetchBeforeCreateCheck = nullptr;
    QCheckBox *m_openIdeCheck = nullptr;

    QString m_lastAiSourceText;
    QStringList m_lastCandidates;
    bool m_hasAiPanelContent = false;
};

} // namespace wt
