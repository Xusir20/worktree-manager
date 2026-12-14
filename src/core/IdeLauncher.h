#pragma once

#include "model/Types.h"

#include <QList>
#include <QString>

namespace wt {

class IdeLauncher {
public:
    static QList<IdeInfo> detectInstalledIdes();
    static QString inferIdeForRepo(const QString &repoPath, const QList<IdeInfo> &installedIdes);
    static const IdeInfo *findIdeById(const QList<IdeInfo> &ides, const QString &ideId);

    static bool openInIde(const IdeInfo &ide, const QString &dirPath, QString *errorMessage = nullptr);
    static bool openInTerminal(const QString &dirPath, QString *errorMessage = nullptr);
    static bool revealInFinder(const QString &dirPath, QString *errorMessage = nullptr);
};

} // namespace wt
