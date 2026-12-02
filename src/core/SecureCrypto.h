#pragma once

#include <QByteArray>
#include <QString>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sub2api {

// 防止编译器优化掉的内存安全擦除函数（Windows 上优先调用 SecureZeroMemory）
void secureZeroMemory(void* ptr, std::size_t len) noexcept;

// RAII 敏感字节缓冲区：离开作用域或被覆盖时自动擦除内存
class SecureBuffer {
public:
    SecureBuffer() = default;
    explicit SecureBuffer(std::size_t size);
    explicit SecureBuffer(const QByteArray& bytes);
    ~SecureBuffer();

    SecureBuffer(const SecureBuffer&) = delete;
    SecureBuffer& operator=(const SecureBuffer&) = delete;

    SecureBuffer(SecureBuffer&& other) noexcept;
    SecureBuffer& operator=(SecureBuffer&& other) noexcept;

    uint8_t* data() noexcept { return data_.data(); }
    const uint8_t* data() const noexcept { return data_.data(); }
    std::size_t size() const noexcept { return data_.size(); }
    bool empty() const noexcept { return data_.empty(); }

    void resize(std::size_t newSize);
    void clear() noexcept;

    QByteArray toByteArrayCopy() const;

private:
    std::vector<uint8_t> data_;
};

// RAII 敏感字符串：用于短期持有解密后的明文 API Key，析构自动清零
class SecureString {
public:
    SecureString() = default;
    explicit SecureString(const QByteArray& utf8);
    ~SecureString();

    SecureString(const SecureString&) = delete;
    SecureString& operator=(const SecureString&) = delete;

    SecureString(SecureString&& other) noexcept;
    SecureString& operator=(SecureString&& other) noexcept;

    const char* c_str() const noexcept;
    std::size_t size() const noexcept;
    bool empty() const noexcept { return size() == 0; }
    void clear() noexcept;

private:
    std::vector<char> buf_; // 以 '\0' 结尾
};

// 基于主口令的密钥派生与认证加密器：
// PBKDF2-HMAC-SHA256 + AES-256-CTR + HMAC-SHA256 (Encrypt-then-MAC)
class MasterCipher {
public:
    static constexpr int kPbkdf2Iterations = 60000;
    static constexpr int kSaltBytes = 16;
    static constexpr int kIvBytes = 16;

    MasterCipher() = default;
    ~MasterCipher();

    // 生成新主口令的校验记录（salt_hex:verifier_hex）并解锁内存会话密钥
    QString initializeWithPassphrase(const QString& passphrase);

    // 使用已有校验记录验证主口令并解锁内存会话密钥
    bool unlockWithPassphrase(const QString& passphrase, const QString& storedVerifier);

    // 立即擦除内存中的派生主密钥
    void lock() noexcept;
    bool isUnlocked() const noexcept { return unlocked_; }

    // 加密 API 密钥，返回格式：v1:<iv_hex>:<cipher_hex>:<hmac_hex>
    bool encryptSecret(const QString& plaintext, QString& outCipher, QString& outError) const;

    // 解密并校验完整性标签（若密文被篡改返回 false）
    bool decryptSecret(const QString& cipherText, SecureString& outPlaintext, QString& outError) const;

    // 界面与日志统一掩码规则：仅显示前 4 位与后 4 位
    static QString maskApiKey(const QString& key);

    // 生成加密安全随机字节
    static QByteArray randomBytes(int length);

    // 恒定时间字节比较，防止时序侧信道
    static bool constantTimeEquals(const QByteArray& a, const QByteArray& b);

private:
    static SecureBuffer pbkdf2HmacSha256(const QByteArray& password, const QByteArray& salt, int iterations, int dkLen);
    static void aes256CtrTransform(const uint8_t key[32], const uint8_t iv[16],
                                   const uint8_t* input, uint8_t* output, std::size_t length);

    bool unlocked_ = false;
    SecureBuffer encKey_; // 32 bytes AES-256 key
    SecureBuffer macKey_; // 32 bytes HMAC-SHA256 key
};

} // namespace sub2api
