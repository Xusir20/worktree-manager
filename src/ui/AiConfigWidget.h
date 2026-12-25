#pragma once

#include "model/Types.h"

#include <QDialog>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

namespace wt {

class AiBranchGenerator;

class AiConfigWidget : public QWidget {
    Q_OBJECT

public:
    explicit AiConfigWidget(const AppSettings &settings, QWidget *parent = nullptr);
    ~AiConfigWidget() override;

    void loadFromSettings(const AppSettings &settings);
    void applyToSettings(AppSettings &settings) const;
    AppSettings currentDraftSettings() const;

private:
    void onPresetChanged(int index);
    void onBaseUrlEdited(const QString &text);
    void onToggleKeyVisibility();
    void onFetchModels();
    void onTestConnection();
    void setBusy(bool busy);
    void setStatusMessage(const QString &text, const QString &state = QString());

    AppSettings m_baseSettings;
    AiBranchGenerator *m_generator = nullptr;

    QComboBox *m_presetCombo = nullptr;
    QLineEdit *m_baseUrlEdit = nullptr;
    QLineEdit *m_apiKeyEdit = nullptr;
    QPushButton *m_toggleKeyBtn = nullptr;
    QComboBox *m_modelCombo = nullptr;
    QPushButton *m_fetchModelsBtn = nullptr;
    QPlainTextEdit *m_customPromptEdit = nullptr;
    QPushButton *m_testBtn = nullptr;
    QLabel *m_statusLabel = nullptr;
};

class AiConfigDialog : public QDialog {
    Q_OBJECT

public:
    explicit AiConfigDialog(const AppSettings &settings, QWidget *parent = nullptr);

    AppSettings resultSettings() const;

private:
    AiConfigWidget *m_widget = nullptr;
};

} // namespace wt
