#include "ui/ChannelPage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace sub2api {

ChannelPage::ChannelPage(DatabaseManager* db, MasterCipher* cipher, GatewayServer* server, QWidget* parent)
    : QWidget(parent), db_(db), cipher_(cipher), server_(server) {
    setupUi();
    refreshAll();
}

void ChannelPage::setupUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(14);

    auto* splitter = new QSplitter(Qt::Vertical, this);
    splitter->setChildrenCollapsible(false);

    // ===== 上半部：渠道配置卡片 =====
    auto* chCard = new QFrame(splitter);
    chCard->setProperty("class", "Card");
    auto* chLay = new QVBoxLayout(chCard);
    chLay->setContentsMargins(16, 14, 16, 14);
    chLay->setSpacing(10);

    auto* chHeader = new QHBoxLayout();
    auto* chTitle = new QLabel(QStringLiteral("上游渠道配置（API 密钥均经 AES-256-CTR + HMAC 加密存库，界面仅显前4后4掩码）"), chCard);
    chTitle->setProperty("class", "CardTitle");
    chHeader->addWidget(chTitle);
    chHeader->addStretch();

    auto* addChBtn = new QPushButton(QStringLiteral("+ 新增渠道"), chCard);
    addChBtn->setProperty("class", "PrimaryButton");
    auto* editChBtn = new QPushButton(QStringLiteral("编辑"), chCard);
    auto* toggleChBtn = new QPushButton(QStringLiteral("启用/禁用"), chCard);
    auto* testChBtn = new QPushButton(QStringLiteral("测试连通"), chCard);
    testChBtn->setProperty("class", "SoftButton");
    auto* delChBtn = new QPushButton(QStringLiteral("删除"), chCard);
    delChBtn->setProperty("class", "DangerButton");

    chHeader->addWidget(addChBtn);
    chHeader->addWidget(editChBtn);
    chHeader->addWidget(toggleChBtn);
    chHeader->addWidget(testChBtn);
    chHeader->addWidget(delChBtn);
    chLay->addLayout(chHeader);

    channelTable_ = new QTableWidget(0, 8, chCard);
    channelTable_->setHorizontalHeaderLabels({
        QStringLiteral("渠道名称"), QStringLiteral("接口地址 (Base URL)"), QStringLiteral("密钥掩码"),
        QStringLiteral("模型列表"), QStringLiteral("优先级"), QStringLiteral("限流(RPS/突发)"),
        QStringLiteral("启用"), QStringLiteral("健康状态")
    });
    channelTable_->setAlternatingRowColors(true);
    channelTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    channelTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    channelTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    channelTable_->verticalHeader()->setVisible(false);
    channelTable_->horizontalHeader()->setStretchLastSection(true);
    channelTable_->setColumnWidth(0, 155);
    channelTable_->setColumnWidth(1, 225);
    channelTable_->setColumnWidth(2, 125);
    channelTable_->setColumnWidth(3, 220);
    channelTable_->setColumnWidth(4, 64);
    channelTable_->setColumnWidth(5, 115);
    channelTable_->setColumnWidth(6, 60);
    chLay->addWidget(channelTable_, 1);

    // ===== 下半部：模型单价表卡片（外键关联 channel） =====
    auto* prCard = new QFrame(splitter);
    prCard->setProperty("class", "Card");
    auto* prLay = new QVBoxLayout(prCard);
    prLay->setContentsMargins(16, 14, 16, 14);
    prLay->setSpacing(10);

    auto* prHeader = new QHBoxLayout();
    auto* prTitle = new QLabel(QStringLiteral("模型计费单价表（关联渠道外键，单位：USD / 1M Tokens）"), prCard);
    prTitle->setProperty("class", "CardTitle");
    prHeader->addWidget(prTitle);
    prHeader->addStretch();

    auto* addPrBtn = new QPushButton(QStringLiteral("+ 新增单价"), prCard);
    addPrBtn->setProperty("class", "PrimaryButton");
    auto* editPrBtn = new QPushButton(QStringLiteral("编辑单价"), prCard);
    auto* delPrBtn = new QPushButton(QStringLiteral("删除单价"), prCard);
    delPrBtn->setProperty("class", "DangerButton");

    prHeader->addWidget(addPrBtn);
    prHeader->addWidget(editPrBtn);
    prHeader->addWidget(delPrBtn);
    prLay->addLayout(prHeader);

    priceTable_ = new QTableWidget(0, 6, prCard);
    priceTable_->setHorizontalHeaderLabels({
        QStringLiteral("所属渠道"), QStringLiteral("模型名称"),
        QStringLiteral("输入单价 ($/1M)"), QStringLiteral("输出单价 ($/1M)"),
        QStringLiteral("币种"), QStringLiteral("更新时间")
    });
    priceTable_->setAlternatingRowColors(true);
    priceTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    priceTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    priceTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    priceTable_->verticalHeader()->setVisible(false);
    priceTable_->horizontalHeader()->setStretchLastSection(true);
    priceTable_->setColumnWidth(0, 170);
    priceTable_->setColumnWidth(1, 180);
    priceTable_->setColumnWidth(2, 130);
    priceTable_->setColumnWidth(3, 130);
    priceTable_->setColumnWidth(4, 70);
    prLay->addWidget(priceTable_, 1);

    splitter->addWidget(chCard);
    splitter->addWidget(prCard);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    root->addWidget(splitter, 1);

    connect(addChBtn, &QPushButton::clicked, this, &ChannelPage::onAddChannel);
    connect(editChBtn, &QPushButton::clicked, this, &ChannelPage::onEditChannel);
    connect(toggleChBtn, &QPushButton::clicked, this, &ChannelPage::onToggleEnabled);
    connect(testChBtn, &QPushButton::clicked, this, &ChannelPage::onTestChannel);
    connect(delChBtn, &QPushButton::clicked, this, &ChannelPage::onDeleteChannel);
    connect(channelTable_, &QTableWidget::cellDoubleClicked, this, [this](int, int) { onEditChannel(); });

    connect(addPrBtn, &QPushButton::clicked, this, &ChannelPage::onAddPrice);
    connect(editPrBtn, &QPushButton::clicked, this, &ChannelPage::onEditPrice);
    connect(delPrBtn, &QPushButton::clicked, this, &ChannelPage::onDeletePrice);
    connect(priceTable_, &QTableWidget::cellDoubleClicked, this, [this](int, int) { onEditPrice(); });
}

void ChannelPage::refreshAll() {
    refreshChannelTable();
    refreshPriceTable();
}

void ChannelPage::refreshChannelTable() {
    if (!db_ || !db_->isOpen()) return;
    const QVector<Channel> list = db_->listChannels(false);
    channelTable_->setRowCount(0);

    for (const Channel& c : list) {
        const int row = channelTable_->rowCount();
        channelTable_->insertRow(row);
        auto set = [&](int col, const QString& text, Qt::Alignment align = Qt::AlignVCenter | Qt::AlignLeft) {
            auto* it = new QTableWidgetItem(text);
            it->setTextAlignment(align);
            if (col == 0) it->setData(Qt::UserRole, c.id);
            channelTable_->setItem(row, col, it);
            return it;
        };

        set(0, c.name);
        set(1, c.baseUrl);
        set(2, c.apiKeyMask, Qt::AlignCenter);
        set(3, c.models.join(QStringLiteral(", ")));
        set(4, QString::number(c.priority), Qt::AlignCenter);
        set(5, QStringLiteral("%1 / %2").arg(QString::number(c.rateLimitRps, 'f', 1)).arg(c.rateLimitBurst), Qt::AlignCenter);

        auto* enItem = set(6, c.enabled ? QStringLiteral("启用") : QStringLiteral("停用"), Qt::AlignCenter);
        enItem->setForeground(c.enabled ? QColor(QStringLiteral("#15803D")) : QColor(QStringLiteral("#64748B")));

        QString hText = QStringLiteral("健康");
        QColor hCol(QStringLiteral("#15803D"));
        if (c.healthStatus == QLatin1String("cooldown")) {
            hText = QStringLiteral("冷却中");
            hCol = QColor(QStringLiteral("#E11D48"));
        } else if (c.healthStatus == QLatin1String("degraded") || c.baseUrl.startsWith(QStringLiteral("mock://"), Qt::CaseInsensitive)) {
            hText = QStringLiteral("模拟降级");
            hCol = QColor(QStringLiteral("#D97706"));
        }
        auto* hItem = set(7, hText, Qt::AlignCenter);
        hItem->setForeground(hCol);
    }
}

void ChannelPage::refreshPriceTable() {
    if (!db_ || !db_->isOpen()) return;
    const QVector<ModelPrice> prices = db_->listModelPrices(0);
    priceTable_->setRowCount(0);

    for (const ModelPrice& p : prices) {
        const int row = priceTable_->rowCount();
        priceTable_->insertRow(row);
        auto set = [&](int col, const QString& text, Qt::Alignment align = Qt::AlignVCenter | Qt::AlignLeft) {
            auto* it = new QTableWidgetItem(text);
            it->setTextAlignment(align);
            if (col == 0) it->setData(Qt::UserRole, p.id);
            priceTable_->setItem(row, col, it);
        };
        set(0, p.channelName);
        set(1, p.modelName);
        set(2, QString::number(p.inputPricePer1M, 'f', 4), Qt::AlignVCenter | Qt::AlignRight);
        set(3, QString::number(p.outputPricePer1M, 'f', 4), Qt::AlignVCenter | Qt::AlignRight);
        set(4, p.currency, Qt::AlignCenter);
        set(5, p.updatedAt, Qt::AlignCenter);
    }
}

qint64 ChannelPage::selectedChannelId() const {
    const int row = channelTable_->currentRow();
    if (row < 0 || !channelTable_->item(row, 0)) return 0;
    return channelTable_->item(row, 0)->data(Qt::UserRole).toLongLong();
}

qint64 ChannelPage::selectedPriceId() const {
    const int row = priceTable_->currentRow();
    if (row < 0 || !priceTable_->item(row, 0)) return 0;
    return priceTable_->item(row, 0)->data(Qt::UserRole).toLongLong();
}

bool ChannelPage::openChannelEditor(Channel& ch, bool isNew) {
    QDialog dlg(this);
    dlg.setWindowTitle(isNew ? QStringLiteral("新增上游渠道") : QStringLiteral("编辑上游渠道"));
    dlg.setMinimumWidth(480);

    auto* root = new QVBoxLayout(&dlg);
    root->setContentsMargins(20, 20, 20, 20);
    root->setSpacing(12);

    auto* form = new QFormLayout();
    form->setSpacing(10);

    auto* nameEdit = new QLineEdit(ch.name, &dlg);
    nameEdit->setPlaceholderText(QStringLiteral("如：DeepSeek 官方 / 本地 Sub2API / 模拟通道"));

    auto* urlEdit = new QLineEdit(ch.baseUrl.isEmpty() ? QStringLiteral("http://localhost:8080/v1") : ch.baseUrl, &dlg);
    urlEdit->setPlaceholderText(QStringLiteral("https://api.openai.com/v1 或 mock://local?latency=80&fail_rate=0"));

    auto* keyEdit = new QLineEdit(&dlg);
    keyEdit->setEchoMode(QLineEdit::Password);
    keyEdit->setPlaceholderText(isNew ? QStringLiteral("输入 API Key（将加密存储，留空则无密钥）")
                                      : QStringLiteral("留空保持原密文不变，当前掩码：%1").arg(ch.apiKeyMask));

    auto* modelsEdit = new QLineEdit(ch.models.join(QStringLiteral(", ")), &dlg);
    modelsEdit->setPlaceholderText(QStringLiteral("逗号分隔，如：gpt-4o-mini, gpt-5.5, deepseek-chat"));

    auto* prioritySpin = new QSpinBox(&dlg);
    prioritySpin->setRange(1, 100);
    prioritySpin->setValue(ch.priority > 0 ? ch.priority : 10);

    auto* rpsSpin = new QDoubleSpinBox(&dlg);
    rpsSpin->setRange(0.5, 500.0);
    rpsSpin->setDecimals(1);
    rpsSpin->setValue(ch.rateLimitRps > 0 ? ch.rateLimitRps : 5.0);

    auto* burstSpin = new QSpinBox(&dlg);
    burstSpin->setRange(1, 1000);
    burstSpin->setValue(ch.rateLimitBurst > 0 ? ch.rateLimitBurst : 10);

    auto* enabledCheck = new QCheckBox(QStringLiteral("启用此渠道参与路由调度"), &dlg);
    enabledCheck->setChecked(ch.enabled);

    form->addRow(QStringLiteral("渠道名称 *:"), nameEdit);
    form->addRow(QStringLiteral("接口地址 *:"), urlEdit);
    form->addRow(QStringLiteral("API 密钥:"), keyEdit);
    form->addRow(QStringLiteral("支持模型:"), modelsEdit);
    form->addRow(QStringLiteral("故障转移优先级:"), prioritySpin);
    form->addRow(QStringLiteral("单渠道速率 (RPS):"), rpsSpin);
    form->addRow(QStringLiteral("单渠道突发容量:"), burstSpin);
    form->addRow(QString(), enabledCheck);
    root->addLayout(form);

    auto* tip = new QLabel(QStringLiteral("提示：接口地址填 mock://local?latency=80&fail_rate=30 可模拟指定延迟与故障率，用于无网演示重试/故障转移。"), &dlg);
    tip->setWordWrap(true);
    tip->setProperty("class", "MutedText");
    root->addWidget(tip);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto* cancelBtn = new QPushButton(QStringLiteral("取消"), &dlg);
    auto* saveBtn = new QPushButton(QStringLiteral("保存"), &dlg);
    saveBtn->setProperty("class", "PrimaryButton");
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(saveBtn);
    root->addLayout(btnRow);

    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(saveBtn, &QPushButton::clicked, &dlg, [&]() {
        if (nameEdit->text().trimmed().isEmpty() || urlEdit->text().trimmed().isEmpty()) {
            QMessageBox::warning(&dlg, QStringLiteral("校验失败"), QStringLiteral("渠道名称与接口地址不能为空。"));
            return;
        }
        ch.name = nameEdit->text().trimmed();
        ch.baseUrl = urlEdit->text().trimmed();
        ch.models.clear();
        for (const QString& m : modelsEdit->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString tm = m.trimmed();
            if (!tm.isEmpty()) ch.models.append(tm);
        }
        ch.priority = prioritySpin->value();
        ch.rateLimitRps = rpsSpin->value();
        ch.rateLimitBurst = burstSpin->value();
        ch.enabled = enabledCheck->isChecked();

        const QString newKey = keyEdit->text().trimmed();
        if (!newKey.isEmpty() || isNew) {
            QString cipherOut;
            QString encErr;
            if (!newKey.isEmpty() && (!cipher_ || !cipher_->encryptSecret(newKey, cipherOut, encErr))) {
                QMessageBox::critical(&dlg, QStringLiteral("加密失败"), encErr);
                return;
            }
            ch.apiKeyCipher = cipherOut;
            ch.apiKeyMask = MasterCipher::maskApiKey(newKey);
        }
        dlg.accept();
    });

    return dlg.exec() == QDialog::Accepted;
}

void ChannelPage::onAddChannel() {
    Channel ch;
    if (!openChannelEditor(ch, true)) return;
    QString err;
    if (!db_->saveChannel(ch, err)) {
        QMessageBox::critical(this, QStringLiteral("保存渠道失败"), err);
        return;
    }
    if (server_) server_->reloadChannelsFromDb();
    refreshAll();
    emit channelsChanged();
}

void ChannelPage::onEditChannel() {
    const qint64 id = selectedChannelId();
    if (id <= 0) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先在上方表格中选择一个渠道。"));
        return;
    }
    Channel ch;
    if (!db_->getChannel(id, ch)) return;
    if (!openChannelEditor(ch, false)) return;
    QString err;
    if (!db_->saveChannel(ch, err)) {
        QMessageBox::critical(this, QStringLiteral("更新渠道失败"), err);
        return;
    }
    if (server_) server_->reloadChannelsFromDb();
    refreshAll();
    emit channelsChanged();
}

void ChannelPage::onToggleEnabled() {
    const qint64 id = selectedChannelId();
    if (id <= 0) return;
    Channel ch;
    if (!db_->getChannel(id, ch)) return;
    ch.enabled = !ch.enabled;
    QString err;
    if (!db_->saveChannel(ch, err)) {
        QMessageBox::critical(this, QStringLiteral("操作失败"), err);
        return;
    }
    if (server_) server_->reloadChannelsFromDb();
    refreshAll();
    emit channelsChanged();
}

void ChannelPage::onDeleteChannel() {
    const qint64 id = selectedChannelId();
    if (id <= 0) return;
    if (QMessageBox::question(this, QStringLiteral("确认删除"),
                              QStringLiteral("删除渠道将同时级联删除其关联的模型单价记录（历史日聚合统计会保留）。确定删除吗？"))
        != QMessageBox::Yes) {
        return;
    }
    QString err;
    if (!db_->deleteChannel(id, err)) {
        QMessageBox::critical(this, QStringLiteral("删除失败"), err);
        return;
    }
    if (server_) server_->reloadChannelsFromDb();
    refreshAll();
    emit channelsChanged();
}

void ChannelPage::onTestChannel() {
    const qint64 id = selectedChannelId();
    if (id <= 0) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一个渠道再测试连通性。"));
        return;
    }
    Channel ch;
    if (!db_->getChannel(id, ch)) return;

    if (ch.baseUrl.startsWith(QStringLiteral("mock://"), Qt::CaseInsensitive)) {
        QMessageBox::information(this, QStringLiteral("连通性测试通过"),
                                 QStringLiteral("渠道 [%1] 为内置本地模拟通道，始终可达（无需网络）。").arg(ch.name));
        return;
    }

    // 校验密钥解密与完整性，同时异步探测上游 /models 接口
    SecureString plainKey;
    if (!ch.apiKeyCipher.isEmpty()) {
        QString decErr;
        if (!cipher_ || !cipher_->decryptSecret(ch.apiKeyCipher, plainKey, decErr)) {
            QMessageBox::critical(this, QStringLiteral("密钥完整性校验失败"), decErr);
            return;
        }
    }

    QString probeUrl = ch.baseUrl.trimmed();
    while (probeUrl.endsWith(QLatin1Char('/'))) probeUrl.chop(1);
    probeUrl += QStringLiteral("/models");

    auto* nam = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(probeUrl)};
    if (!plainKey.empty()) {
        QByteArray auth = "Bearer " + QByteArray(plainKey.c_str(), static_cast<int>(plainKey.size()));
        req.setRawHeader("Authorization", auth);
        secureZeroMemory(auth.data(), static_cast<std::size_t>(auth.size()));
    }
    plainKey.clear();

    QNetworkReply* reply = nam->get(req);
    auto* timer = new QTimer(reply);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, reply, &QNetworkReply::abort);
    timer->start(8000);

    connect(reply, &QNetworkReply::finished, this, [this, nam, reply, name = ch.name, probeUrl]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString errStr = reply->errorString();
        reply->readAll();
        reply->deleteLater();
        nam->deleteLater();

        if (code >= 200 && code < 300) {
            QMessageBox::information(this, QStringLiteral("连通性测试成功"),
                                     QStringLiteral("渠道 [%1] 连通正常！\n探测地址：%2\nHTTP 状态：%3").arg(name, probeUrl).arg(code));
        } else {
            QMessageBox::warning(this, QStringLiteral("连通性测试异常"),
                                 QStringLiteral("渠道 [%1] 探测返回 HTTP %2\n地址：%3\n详情：%4")
                                     .arg(name).arg(code).arg(probeUrl, errStr));
        }
    });
}

bool ChannelPage::openPriceEditor(ModelPrice& mp, bool isNew) {
    const QVector<Channel> channels = db_->listChannels(false);
    if (channels.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请先至少创建一个渠道，再为其配置模型单价。"));
        return false;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(isNew ? QStringLiteral("新增模型单价") : QStringLiteral("编辑模型单价"));
    dlg.setMinimumWidth(420);

    auto* root = new QVBoxLayout(&dlg);
    root->setContentsMargins(20, 20, 20, 20);
    root->setSpacing(12);
    auto* form = new QFormLayout();
    form->setSpacing(10);

    auto* chCombo = new QComboBox(&dlg);
    int selectedIdx = 0;
    for (int i = 0; i < channels.size(); ++i) {
        chCombo->addItem(channels[i].name, channels[i].id);
        if (channels[i].id == mp.channelId) selectedIdx = i;
    }
    chCombo->setCurrentIndex(selectedIdx);

    auto* modelEdit = new QLineEdit(mp.modelName, &dlg);
    modelEdit->setPlaceholderText(QStringLiteral("如：gpt-4o-mini"));

    auto* inSpin = new QDoubleSpinBox(&dlg);
    inSpin->setRange(0.0, 500.0);
    inSpin->setDecimals(4);
    inSpin->setValue(mp.inputPricePer1M);

    auto* outSpin = new QDoubleSpinBox(&dlg);
    outSpin->setRange(0.0, 500.0);
    outSpin->setDecimals(4);
    outSpin->setValue(mp.outputPricePer1M);

    form->addRow(QStringLiteral("所属渠道:"), chCombo);
    form->addRow(QStringLiteral("模型名称 *:"), modelEdit);
    form->addRow(QStringLiteral("输入单价 ($/1M):"), inSpin);
    form->addRow(QStringLiteral("输出单价 ($/1M):"), outSpin);
    root->addLayout(form);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto* cancelBtn = new QPushButton(QStringLiteral("取消"), &dlg);
    auto* saveBtn = new QPushButton(QStringLiteral("保存"), &dlg);
    saveBtn->setProperty("class", "PrimaryButton");
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(saveBtn);
    root->addLayout(btnRow);

    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(saveBtn, &QPushButton::clicked, &dlg, [&]() {
        if (modelEdit->text().trimmed().isEmpty()) {
            QMessageBox::warning(&dlg, QStringLiteral("校验失败"), QStringLiteral("模型名称不能为空。"));
            return;
        }
        mp.channelId = chCombo->currentData().toLongLong();
        mp.modelName = modelEdit->text().trimmed();
        mp.inputPricePer1M = inSpin->value();
        mp.outputPricePer1M = outSpin->value();
        mp.currency = QStringLiteral("USD");
        dlg.accept();
    });

    return dlg.exec() == QDialog::Accepted;
}

void ChannelPage::onAddPrice() {
    ModelPrice mp;
    mp.channelId = selectedChannelId();
    if (!openPriceEditor(mp, true)) return;
    QString err;
    if (!db_->saveModelPrice(mp, err)) {
        QMessageBox::critical(this, QStringLiteral("保存单价失败"), err);
        return;
    }
    refreshPriceTable();
}

void ChannelPage::onEditPrice() {
    const qint64 id = selectedPriceId();
    if (id <= 0) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先在下方表格中选择一条模型单价。"));
        return;
    }
    const QVector<ModelPrice> all = db_->listModelPrices(0);
    for (ModelPrice mp : all) {
        if (mp.id == id) {
            if (!openPriceEditor(mp, false)) return;
            QString err;
            if (!db_->saveModelPrice(mp, err)) {
                QMessageBox::critical(this, QStringLiteral("更新单价失败"), err);
                return;
            }
            refreshPriceTable();
            return;
        }
    }
}

void ChannelPage::onDeletePrice() {
    const qint64 id = selectedPriceId();
    if (id <= 0) return;
    QString err;
    if (!db_->deleteModelPrice(id, err)) {
        QMessageBox::critical(this, QStringLiteral("删除单价失败"), err);
        return;
    }
    refreshPriceTable();
}

} // namespace sub2api
