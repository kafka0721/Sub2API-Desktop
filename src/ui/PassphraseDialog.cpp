#include "ui/PassphraseDialog.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace sub2api {

PassphraseDialog::PassphraseDialog(DatabaseManager* db, MasterCipher* cipher, bool firstSetup, QWidget* parent)
    : QDialog(parent), db_(db), cipher_(cipher), firstSetup_(firstSetup) {
    setWindowTitle(firstSetup_ ? QStringLiteral("初始化密钥保险库主口令 - Sub2API Desktop")
                               : QStringLiteral("解锁密钥保险库 - Sub2API Desktop"));
    setModal(true);
    setMinimumWidth(440);

    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(24, 24, 24, 24);
    rootLayout->setSpacing(14);

    auto* title = new QLabel(firstSetup_ ? QStringLiteral("设置主口令（密钥加密保护）")
                                         : QStringLiteral("输入主口令以解锁 API 密钥"), this);
    title->setStyleSheet(QStringLiteral("font-size: 17px; font-weight: 700;"));
    rootLayout->addWidget(title);

    auto* desc = new QLabel(
        firstSetup_
            ? QStringLiteral("所有渠道 API 密钥均通过主口令经 PBKDF2-HMAC-SHA256 派生密钥，采用 AES-256-CTR + HMAC-SHA256 加密并校验完整性后存入 SQLite，程序内存中仅按需解密并及时清零。")
            : QStringLiteral("请输入已设置的主口令以在内存中派生解密密钥（验证通过后方可加解密渠道密钥并启动代理）。"),
        this);
    desc->setWordWrap(true);
    desc->setProperty("class", "MutedText");
    rootLayout->addWidget(desc);

    auto* card = new QFrame(this);
    card->setProperty("class", "Card");
    auto* form = new QVBoxLayout(card);
    form->setContentsMargins(16, 16, 16, 16);
    form->setSpacing(10);

    form->addWidget(new QLabel(QStringLiteral("主口令（至少 6 位）："), card));
    passEdit_ = new QLineEdit(card);
    passEdit_->setEchoMode(QLineEdit::Password);
    passEdit_->setPlaceholderText(QStringLiteral("例如：sub2api123"));
    form->addWidget(passEdit_);

    if (firstSetup_) {
        form->addWidget(new QLabel(QStringLiteral("确认主口令："), card));
        confirmEdit_ = new QLineEdit(card);
        confirmEdit_->setEchoMode(QLineEdit::Password);
        confirmEdit_->setPlaceholderText(QStringLiteral("再次输入主口令"));
        form->addWidget(confirmEdit_);
    }

    errorLabel_ = new QLabel(card);
    errorLabel_->setStyleSheet(QStringLiteral("color: #E11D48; font-size: 12px;"));
    errorLabel_->setWordWrap(true);
    errorLabel_->hide();
    form->addWidget(errorLabel_);

    rootLayout->addWidget(card);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto* cancelBtn = new QPushButton(QStringLiteral("退出"), this);
    auto* okBtn = new QPushButton(firstSetup_ ? QStringLiteral("创建并解锁") : QStringLiteral("解锁进入"), this);
    okBtn->setProperty("class", "PrimaryButton");
    okBtn->setDefault(true);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    rootLayout->addLayout(btnRow);

    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, &PassphraseDialog::onConfirm);
    connect(passEdit_, &QLineEdit::returnPressed, this, &PassphraseDialog::onConfirm);
    if (confirmEdit_) {
        connect(confirmEdit_, &QLineEdit::returnPressed, this, &PassphraseDialog::onConfirm);
    }
}

void PassphraseDialog::onConfirm() {
    errorLabel_->hide();
    const QString pass = passEdit_->text();
    if (pass.size() < 6) {
        errorLabel_->setText(QStringLiteral("主口令长度不得少于 6 个字符。"));
        errorLabel_->show();
        return;
    }

    if (firstSetup_) {
        if (confirmEdit_ && pass != confirmEdit_->text()) {
            errorLabel_->setText(QStringLiteral("两次输入的主口令不一致，请重新输入。"));
            errorLabel_->show();
            return;
        }
        const QString verifier = cipher_->initializeWithPassphrase(pass);
        QString dbErr;
        if (!db_->setSetting(QStringLiteral("master_verifier"), verifier, dbErr)) {
            errorLabel_->setText(QStringLiteral("保存主口令校验信息失败：%1").arg(dbErr));
            errorLabel_->show();
            return;
        }
        accept();
        return;
    }

    const QString stored = db_->getSetting(QStringLiteral("master_verifier"));
    if (!cipher_->unlockWithPassphrase(pass, stored)) {
        errorLabel_->setText(QStringLiteral("主口令验证失败，请检查后重试。"));
        errorLabel_->show();
        passEdit_->selectAll();
        passEdit_->setFocus();
        return;
    }
    accept();
}

} // namespace sub2api
