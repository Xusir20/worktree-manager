#include "ui/AiConfigWidget.h"

#include "core/AiBranchGenerator.h"

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace wt {

AiConfigWidget::AiConfigWidget(const AppSettings &settings, QWidget *parent)
    : QWidget(parent),
      m_baseSettings(settings),
      m_generator(new AiBranchGenerator(this)) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);

    auto *form = new QFormLayout();
    form->setSpacing(10);
    form->setLabelAlignment(Qt::AlignRight);

    m_presetCombo = new QComboBox(this);
    for (const auto &preset : AiBranchGenerator::availablePresets()) {
        m_presetCombo->addItem(preset.name, preset.id);
    }
    form->addRow(QStringLiteral("服务预设:"), m_presetCombo);

    m_baseUrlEdit = new QLineEdit(this);
    m_baseUrlEdit->setPlaceholderText(QStringLiteral("例如: https://api.deepseek.com/v1 或 http://localhost:11434/v1"));
    form->addRow(QStringLiteral("API Base URL:"), m_baseUrlEdit);

    auto *keyRow = new QHBoxLayout();
    keyRow->setSpacing(6);
    m_apiKeyEdit = new QLineEdit(this);
    m_apiKeyEdit->setEchoMode(QLineEdit::Password);
    m_apiKeyEdit->setPlaceholderText(QStringLiteral("填写 API Key（本地 Ollama 可留空）"));
    m_toggleKeyBtn = new QPushButton(QStringLiteral("显示"), this);
    m_toggleKeyBtn->setFixedWidth(64);
    keyRow->addWidget(m_apiKeyEdit, 1);
    keyRow->addWidget(m_toggleKeyBtn);
    form->addRow(QStringLiteral("API Key:"), keyRow);

    auto *modelRow = new QHBoxLayout();
    modelRow->setSpacing(6);
    m_modelCombo = new QComboBox(this);
    m_modelCombo->setEditable(true);
    m_modelCombo->setInsertPolicy(QComboBox::NoInsert);
    if (m_modelCombo->lineEdit() != nullptr) {
        m_modelCombo->lineEdit()->setPlaceholderText(QStringLiteral("直接输入模型名，或点击右侧“拉取模型”选择"));
    }
    m_fetchModelsBtn = new QPushButton(QStringLiteral("拉取模型"), this);
    m_fetchModelsBtn->setToolTip(QStringLiteral("调用 OpenAI 兼容 /models 接口获取当前服务商可用模型列表"));
    modelRow->addWidget(m_modelCombo, 1);
    modelRow->addWidget(m_fetchModelsBtn);
    form->addRow(QStringLiteral("模型名称:"), modelRow);

    m_customPromptEdit = new QPlainTextEdit(this);
    m_customPromptEdit->setMaximumHeight(78);
    m_customPromptEdit->setPlaceholderText(
        QStringLiteral("可选，留空则使用默认规范（feat/、fix/、refactor/ 等全小写连字符风格）。\n"
                       "例如：统一使用 feature/ 或 bugfix/ 前缀，最多 4 个英文单词。")
    );
    form->addRow(QStringLiteral("自定义规则:"), m_customPromptEdit);

    root->addLayout(form);

    auto *testRow = new QHBoxLayout();
    testRow->setSpacing(10);
    m_testBtn = new QPushButton(QStringLiteral("测试连接"), this);
    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("AiStatusLabel"));
    m_statusLabel->setWordWrap(true);
    testRow->addWidget(m_testBtn);
    testRow->addWidget(m_statusLabel, 1);
    root->addLayout(testRow);

    auto *hintLabel = new QLabel(
        QStringLiteral("提示: 支持所有 OpenAI 兼容接口（含主流云端模型、中转服务和本地 Ollama），配置保存在本机 SQLite 数据库中。"),
        this
    );
    hintLabel->setObjectName(QStringLiteral("CardPath"));
    hintLabel->setWordWrap(true);
    root->addWidget(hintLabel);

    connect(m_presetCombo, &QComboBox::activated, this, &AiConfigWidget::onPresetChanged);
    connect(m_baseUrlEdit, &QLineEdit::textEdited, this, &AiConfigWidget::onBaseUrlEdited);
    connect(m_toggleKeyBtn, &QPushButton::clicked, this, &AiConfigWidget::onToggleKeyVisibility);
    connect(m_fetchModelsBtn, &QPushButton::clicked, this, &AiConfigWidget::onFetchModels);
    connect(m_testBtn, &QPushButton::clicked, this, &AiConfigWidget::onTestConnection);

    loadFromSettings(settings);
}

AiConfigWidget::~AiConfigWidget() {
    if (m_generator != nullptr) {
        m_generator->cancelActiveRequest();
    }
}

void AiConfigWidget::loadFromSettings(const AppSettings &settings) {
    m_baseSettings = settings;

    m_baseUrlEdit->setText(settings.aiApiBaseUrl.trimmed());
    m_apiKeyEdit->setText(settings.aiApiKey.trimmed());
    m_customPromptEdit->setPlainText(settings.aiBranchPrompt);

    const QString presetId = AiBranchGenerator::findMatchingPresetId(settings.aiApiBaseUrl);
    const int presetIdx = m_presetCombo->findData(presetId);
    m_presetCombo->blockSignals(true);
    m_presetCombo->setCurrentIndex(presetIdx >= 0 ? presetIdx : m_presetCombo->count() - 1);
    m_presetCombo->blockSignals(false);

    m_modelCombo->clear();
    const QString savedModel = settings.aiModel.trimmed();
    if (!savedModel.isEmpty()) {
        m_modelCombo->addItem(savedModel);
    }
    for (const auto &preset : AiBranchGenerator::availablePresets()) {
        if (preset.id == presetId && !preset.defaultModel.isEmpty() && m_modelCombo->findText(preset.defaultModel) < 0) {
            m_modelCombo->addItem(preset.defaultModel);
        }
    }
    m_modelCombo->setEditText(savedModel);
    setStatusMessage(QString());
}

void AiConfigWidget::applyToSettings(AppSettings &settings) const {
    settings.aiApiBaseUrl = m_baseUrlEdit->text().trimmed();
    settings.aiApiKey = m_apiKeyEdit->text().trimmed();
    settings.aiModel = m_modelCombo->currentText().trimmed();
    settings.aiBranchPrompt = m_customPromptEdit->toPlainText().trimmed();
}

AppSettings AiConfigWidget::currentDraftSettings() const {
    AppSettings out = m_baseSettings;
    applyToSettings(out);
    return out;
}

void AiConfigWidget::onPresetChanged(int index) {
    const QString presetId = m_presetCombo->itemData(index).toString();
    for (const auto &preset : AiBranchGenerator::availablePresets()) {
        if (preset.id != presetId) {
            continue;
        }
        if (!preset.baseUrl.isEmpty()) {
            m_baseUrlEdit->setText(preset.baseUrl);
        }
        if (!preset.defaultModel.isEmpty()) {
            if (m_modelCombo->findText(preset.defaultModel) < 0) {
                m_modelCombo->addItem(preset.defaultModel);
            }
            m_modelCombo->setEditText(preset.defaultModel);
        }
        setStatusMessage(QString());
        break;
    }
}

void AiConfigWidget::onBaseUrlEdited(const QString &text) {
    const QString matched = AiBranchGenerator::findMatchingPresetId(text);
    const int idx = m_presetCombo->findData(matched);
    if (idx >= 0) {
        m_presetCombo->blockSignals(true);
        m_presetCombo->setCurrentIndex(idx);
        m_presetCombo->blockSignals(false);
    }
}

void AiConfigWidget::onToggleKeyVisibility() {
    const bool isPassword = (m_apiKeyEdit->echoMode() == QLineEdit::Password);
    m_apiKeyEdit->setEchoMode(isPassword ? QLineEdit::Normal : QLineEdit::Password);
    m_toggleKeyBtn->setText(isPassword ? QStringLiteral("隐藏") : QStringLiteral("显示"));
}

void AiConfigWidget::setBusy(bool busy) {
    m_presetCombo->setEnabled(!busy);
    m_baseUrlEdit->setEnabled(!busy);
    m_apiKeyEdit->setEnabled(!busy);
    m_modelCombo->setEnabled(!busy);
    m_fetchModelsBtn->setEnabled(!busy);
    m_testBtn->setEnabled(!busy);
}

void AiConfigWidget::setStatusMessage(const QString &text, const QString &state) {
    m_statusLabel->setText(text);
    m_statusLabel->setProperty("aiState", state);
    m_statusLabel->style()->unpolish(m_statusLabel);
    m_statusLabel->style()->polish(m_statusLabel);
}

void AiConfigWidget::onFetchModels() {
    const AppSettings draft = currentDraftSettings();
    setBusy(true);
    setStatusMessage(QStringLiteral("正在拉取模型列表..."), QStringLiteral("info"));

    QPointer<AiConfigWidget> guard(this);
    m_generator->fetchModels(draft, [guard](const AiModelListResult &res) {
        if (!guard) {
            return;
        }
        guard->setBusy(false);
        if (!res.ok) {
            guard->setStatusMessage(QStringLiteral("拉取失败: ") + res.errorMessage, QStringLiteral("error"));
            return;
        }

        const QString currentText = guard->m_modelCombo->currentText().trimmed();
        guard->m_modelCombo->blockSignals(true);
        guard->m_modelCombo->clear();
        for (const QString &modelId : res.models) {
            guard->m_modelCombo->addItem(modelId);
        }
        if (!currentText.isEmpty()) {
            guard->m_modelCombo->setEditText(currentText);
        } else if (!res.models.isEmpty()) {
            guard->m_modelCombo->setCurrentIndex(0);
        }
        guard->m_modelCombo->blockSignals(false);

        guard->setStatusMessage(
            QStringLiteral("已拉取 %1 个可用模型，可在下拉框选择或直接输入").arg(res.models.size()),
            QStringLiteral("success")
        );
    });
}

void AiConfigWidget::onTestConnection() {
    const AppSettings draft = currentDraftSettings();
    setBusy(true);
    setStatusMessage(QStringLiteral("正在测试连接与模型响应..."), QStringLiteral("info"));

    QPointer<AiConfigWidget> guard(this);
    m_generator->testConnection(draft, [guard](const AiTestResult &res) {
        if (!guard) {
            return;
        }
        guard->setBusy(false);
        if (res.ok) {
            guard->setStatusMessage(res.message, QStringLiteral("success"));
        } else {
            guard->setStatusMessage(QStringLiteral("测试失败: ") + res.message, QStringLiteral("error"));
        }
    });
}

AiConfigDialog::AiConfigDialog(const AppSettings &settings, QWidget *parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("AI 分支命名配置"));
    setMinimumWidth(560);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(14);

    m_widget = new AiConfigWidget(settings, this);
    root->addWidget(m_widget, 1);

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), this);
    auto *saveBtn = new QPushButton(QStringLiteral("保存配置"), this);
    saveBtn->setObjectName(QStringLiteral("PrimaryButton"));
    saveBtn->setDefault(true);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(saveBtn);
    root->addLayout(btnRow);

    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(saveBtn, &QPushButton::clicked, this, &QDialog::accept);
}

AppSettings AiConfigDialog::resultSettings() const {
    return m_widget->currentDraftSettings();
}

} // namespace wt
