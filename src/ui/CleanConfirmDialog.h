#pragma once

#include "model/Types.h"

#include <QDialog>

class QCheckBox;
class QPushButton;

namespace wt {

class CleanConfirmDialog : public QDialog {
    Q_OBJECT

public:
    CleanConfirmDialog(
        const WorktreeInfo &worktree,
        const RemovalCheckResult &safetyCheck,
        const QString &recycleTargetPreview,
        QWidget *parent = nullptr
    );

    bool forceRemove() const;
    bool deleteLocalBranch() const;

private:
    QCheckBox *m_forceCheck = nullptr;
    QCheckBox *m_deleteBranchCheck = nullptr;
    QPushButton *m_confirmBtn = nullptr;
};

} // namespace wt
