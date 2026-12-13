#pragma once

#include "core/SecureCrypto.h"
#include "db/DatabaseManager.h"

#include <QDialog>

class QLabel;
class QLineEdit;

namespace sub2api {

// 主口令初始化 / 解锁对话框（用于派生 AES-256 + HMAC-SHA256 内存主密钥）
class PassphraseDialog : public QDialog {
    Q_OBJECT
public:
    PassphraseDialog(DatabaseManager* db, MasterCipher* cipher, bool firstSetup, QWidget* parent = nullptr);

private slots:
    void onConfirm();

private:
    DatabaseManager* db_ = nullptr;
    MasterCipher* cipher_ = nullptr;
    bool firstSetup_ = false;

    QLineEdit* passEdit_ = nullptr;
    QLineEdit* confirmEdit_ = nullptr;
    QLabel* errorLabel_ = nullptr;
};

} // namespace sub2api
