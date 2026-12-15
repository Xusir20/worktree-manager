#pragma once

#include "model/Types.h"

#include <QDialog>
#include <QList>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QRadioButton;

namespace wt {

class CreateWorktreeDialog : public QDialog {
    Q_OBJECT

public:
    CreateWorktreeDialog(
        const QList<ProjectInfo> &projects,
        const AppSettings &settings,
        const QString &preselectedRepoPath,
        QWidget *parent = nullptr,
        const QString &preselectedExistingBranch = {}
    );

    CreateWorktreeRequest buildRequest() const;
    bool openIdeAfterCreate() const;
    QString selectedRepoPath() const;

private:
    void onProjectChanged(int index);
    void onBranchModeChanged();
    void onBaseBranchChanged();
    void updateTargetPathPreview();
    void validateAndAccept();
    QString currentBaseRef() const;

    QList<ProjectInfo> m_projects;
    AppSettings m_settings;

    QComboBox *m_projectCombo = nullptr;
    QRadioButton *m_newBranchRadio = nullptr;
    QRadioButton *m_existingBranchRadio = nullptr;
    QComboBox *m_baseBranchCombo = nullptr;
    QLineEdit *m_newBranchEdit = nullptr;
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
};

} // namespace wt
