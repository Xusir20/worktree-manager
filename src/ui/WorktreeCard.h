#pragma once

#include "model/Types.h"

#include <QFrame>
#include <QList>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QWidget;

namespace wt {

class WorktreeCard : public QFrame {
    Q_OBJECT

public:
    WorktreeCard(
        const WorktreeInfo &info,
        const ProjectInfo &project,
        const QList<IdeInfo> &installedIdes,
        const QString &fallbackIdeId,
        QWidget *parent = nullptr
    );

signals:
    void openInIdeRequested(const WorktreeInfo &info, const IdeInfo &ide);
    void openInTerminalRequested(const WorktreeInfo &info);
    void revealInFinderRequested(const WorktreeInfo &info);
    void noteUpdated(const WorktreeInfo &info, const QString &newNote, const QString &newStatus);
    void cleanRequested(const WorktreeInfo &info);

private:
    void enterEditMode();
    void exitEditMode(bool save);
    QString formatRelativeTime(const QDateTime &dt) const;
    QString shortenHomePath(const QString &path) const;
    QLabel *createBadge(const QString &text, const QString &badgeType);

    WorktreeInfo m_info;
    QLabel *m_noteLabel = nullptr;
    QPushButton *m_editNoteBtn = nullptr;
    QWidget *m_editRow = nullptr;
    QLineEdit *m_noteEdit = nullptr;
    QComboBox *m_statusCombo = nullptr;
};

} // namespace wt
