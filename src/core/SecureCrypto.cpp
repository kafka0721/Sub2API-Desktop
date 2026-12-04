#include "core/SecureCrypto.h"

#include <QCryptographicHash>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QStringList>
#include <algorithm>
#include <array>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#endif

namespace sub2api {

void secureZeroMemory(void* ptr, std::size_t len) noexcept {
    if (!ptr || len == 0) return;
#ifdef _WIN32
    ::SecureZeroMemory(ptr, len);
#else
    volatile unsigned char* p = static_cast<volatile unsigned char*>(ptr);
    while (len--) {
        *p++ = 0;
    }
#endif
}

// ============================= SecureBuffer =============================

SecureBuffer::SecureBuffer(std::size_t size) : data_(size, 0) {}

SecureBuffer::SecureBuffer(const QByteArray& bytes)
    : data_(bytes.size()) {
    if (!bytes.isEmpty()) {
        std::memcpy(data_.data(), bytes.constData(), static_cast<std::size_t>(bytes.size()));
    }
}

SecureBuffer::~SecureBuffer() {
    clear();
}

SecureBuffer::SecureBuffer(SecureBuffer&& other) noexcept
    : data_(std::move(other.data_)) {}

SecureBuffer& SecureBuffer::operator=(SecureBuffer&& other) noexcept {
    if (this != &other) {
        clear();
        data_ = std::move(other.data_);
    }
    return *this;
}

void SecureBuffer::resize(std::size_t newSize) {
    if (newSize < data_.size()) {
        secureZeroMemory(data_.data() + newSize, data_.size() - newSize);
    }
    data_.resize(newSize, 0);
}

void SecureBuffer::clear() noexcept {
    if (!data_.empty()) {
        secureZeroMemory(data_.data(), data_.size());
        data_.clear();
    }
}

QByteArray SecureBuffer::toByteArrayCopy() const {
    if (data_.empty()) return {};
    return QByteArray(reinterpret_cast<const char*>(data_.data()), static_cast<int>(data_.size()));
}

// ============================= SecureString =============================

SecureString::SecureString(const QByteArray& utf8) {
    buf_.resize(static_cast<std::size_t>(utf8.size()) + 1, '\0');
    if (!utf8.isEmpty()) {
        std::memcpy(buf_.data(), utf8.constData(), static_cast<std::size_t>(utf8.size()));
    }
}

SecureString::~SecureString() {
    clear();
}

SecureString::SecureString(SecureString&& other) noexcept
    : buf_(std::move(other.buf_)) {}

SecureString& SecureString::operator=(SecureString&& other) noexcept {
    if (this != &other) {
        clear();
        buf_ = std::move(other.buf_);
    }
    return *this;
}

const char* SecureString::c_str() const noexcept {
    return buf_.empty() ? "" : buf_.data();
}

std::size_t SecureString::size() const noexcept {
    return buf_.empty() ? 0 : (buf_.size() - 1);
}

void SecureString::clear() noexcept {
    if (!buf_.empty()) {
        secureZeroMemory(buf_.data(), buf_.size());
        buf_.clear();
    }
}

// ============================= Pure C++17 AES-256 (FIPS-197) =============================

namespace {

constexpr uint8_t kSbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

constexpr uint8_t kRcon[11] = {
    0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36
};

inline uint8_t xtime(uint8_t x) {
    return static_cast<uint8_t>((x << 1) ^ (((x >> 7) & 1) * 0x1b));
}

void aes256KeyExpansion(const uint8_t key[32], uint8_t roundKeys[240]) {
    std::memcpy(roundKeys, key, 32);
    int bytesGenerated = 32;
    int rconIter = 1;
    uint8_t temp[4];

    while (bytesGenerated < 240) {
        for (int i = 0; i < 4; ++i) {
            temp[i] = roundKeys[bytesGenerated - 4 + i];
        }
        if (bytesGenerated % 32 == 0) {
            uint8_t t = temp[0];
            temp[0] = kSbox[temp[1]] ^ kRcon[rconIter++];
            temp[1] = kSbox[temp[2]];
            temp[2] = kSbox[temp[3]];
            temp[3] = kSbox[t];
        } else if (bytesGenerated % 32 == 16) {
            for (int i = 0; i < 4; ++i) {
                temp[i] = kSbox[temp[i]];
            }
        }
        for (int i = 0; i < 4; ++i) {
            roundKeys[bytesGenerated] = roundKeys[bytesGenerated - 32] ^ temp[i];
            ++bytesGenerated;
        }
    }
    secureZeroMemory(temp, sizeof(temp));
}

void addRoundKey(uint8_t state[16], const uint8_t* rk) {
    for (int i = 0; i < 16; ++i) state[i] ^= rk[i];
}

void subBytes(uint8_t state[16]) {
    for (int i = 0; i < 16; ++i) state[i] = kSbox[state[i]];
}

void shiftRows(uint8_t s[16]) {
    uint8_t t;
    // Row 1
    t = s[1]; s[1] = s[5]; s[5] = s[9]; s[9] = s[13]; s[13] = t;
    // Row 2
    t = s[2]; s[2] = s[10]; s[10] = t;
    t = s[6]; s[6] = s[14]; s[14] = t;
    // Row 3
    t = s[15]; s[15] = s[11]; s[11] = s[7]; s[7] = s[3]; s[3] = t;
}

void mixColumns(uint8_t s[16]) {
    for (int c = 0; c < 4; ++c) {
        int i = c * 4;
        uint8_t a0 = s[i], a1 = s[i + 1], a2 = s[i + 2], a3 = s[i + 3];
        uint8_t t = a0 ^ a1 ^ a2 ^ a3;
        s[i]     ^= t ^ xtime(a0 ^ a1);
        s[i + 1] ^= t ^ xtime(a1 ^ a2);
        s[i + 2] ^= t ^ xtime(a2 ^ a3);
        s[i + 3] ^= t ^ xtime(a3 ^ a0);
    }
}

void aes256EncryptBlock(const uint8_t in[16], uint8_t out[16], const uint8_t roundKeys[240]) {
    uint8_t state[16];
    std::memcpy(state, in, 16);
    addRoundKey(state, roundKeys);
    for (int round = 1; round < 14; ++round) {
        subBytes(state);
        shiftRows(state);
        mixColumns(state);
        addRoundKey(state, roundKeys + round * 16);
    }
    subBytes(state);
    shiftRows(state);
    addRoundKey(state, roundKeys + 14 * 16);
    std::memcpy(out, state, 16);
    secureZeroMemory(state, sizeof(state));
}

void incrementCounter(uint8_t ctr[16]) {
    for (int i = 15; i >= 0; --i) {
        if (++ctr[i] != 0) break;
    }
}

} // namespace

// ============================= MasterCipher =============================

MasterCipher::~MasterCipher() {
    lock();
}

void MasterCipher::lock() noexcept {
    encKey_.clear();
    macKey_.clear();
    unlocked_ = false;
}

QByteArray MasterCipher::randomBytes(int length) {
    QByteArray out(length, '\0');
    auto* rng = QRandomGenerator::system();
    int offset = 0;
    while (offset < length) {
        quint32 val = rng->generate();
        int chunk = std::min(4, length - offset);
        std::memcpy(out.data() + offset, &val, static_cast<std::size_t>(chunk));
        offset += chunk;
    }
    return out;
}

bool MasterCipher::constantTimeEquals(const QByteArray& a, const QByteArray& b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (int i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

SecureBuffer MasterCipher::pbkdf2HmacSha256(const QByteArray& password, const QByteArray& salt, int iterations, int dkLen) {
    const int hLen = 32;
    int blockCount = (dkLen + hLen - 1) / hLen;
    SecureBuffer dk(static_cast<std::size_t>(dkLen));

    int outOffset = 0;
    for (int block = 1; block <= blockCount; ++block) {
        QByteArray saltBlock = salt;
        saltBlock.append(static_cast<char>((block >> 24) & 0xff));
        saltBlock.append(static_cast<char>((block >> 16) & 0xff));
        saltBlock.append(static_cast<char>((block >> 8) & 0xff));
        saltBlock.append(static_cast<char>(block & 0xff));

        QByteArray u = QMessageAuthenticationCode::hash(saltBlock, password, QCryptographicHash::Sha256);
        QByteArray t = u;
        for (int iter = 1; iter < iterations; ++iter) {
            u = QMessageAuthenticationCode::hash(u, password, QCryptographicHash::Sha256);
            for (int j = 0; j < hLen; ++j) {
                t[j] = static_cast<char>(t[j] ^ u[j]);
            }
        }
        int copyLen = std::min(hLen, dkLen - outOffset);
        std::memcpy(dk.data() + outOffset, t.constData(), static_cast<std::size_t>(copyLen));
        outOffset += copyLen;

        secureZeroMemory(u.data(), static_cast<std::size_t>(u.size()));
        secureZeroMemory(t.data(), static_cast<std::size_t>(t.size()));
    }
    return dk;
}

void MasterCipher::aes256CtrTransform(const uint8_t key[32], const uint8_t iv[16],
                                      const uint8_t* input, uint8_t* output, std::size_t length) {
    uint8_t roundKeys[240];
    aes256KeyExpansion(key, roundKeys);

    uint8_t counter[16];
    std::memcpy(counter, iv, 16);
    uint8_t keystream[16];

    std::size_t offset = 0;
    while (offset < length) {
        aes256EncryptBlock(counter, keystream, roundKeys);
        incrementCounter(counter);
        std::size_t chunk = std::min<std::size_t>(16, length - offset);
        for (std::size_t i = 0; i < chunk; ++i) {
            output[offset + i] = input[offset + i] ^ keystream[i];
        }
        offset += chunk;
    }

    secureZeroMemory(roundKeys, sizeof(roundKeys));
    secureZeroMemory(counter, sizeof(counter));
    secureZeroMemory(keystream, sizeof(keystream));
}

QString MasterCipher::initializeWithPassphrase(const QString& passphrase) {
    lock();
    QByteArray salt = randomBytes(kSaltBytes);
    QByteArray pwUtf8 = passphrase.toUtf8();

    SecureBuffer derived = pbkdf2HmacSha256(pwUtf8, salt, kPbkdf2Iterations, 64);
    secureZeroMemory(pwUtf8.data(), static_cast<std::size_t>(pwUtf8.size()));

    encKey_.resize(32);
    macKey_.resize(32);
    std::memcpy(encKey_.data(), derived.data(), 32);
    std::memcpy(macKey_.data(), derived.data() + 32, 32);
    unlocked_ = true;

    // 校验值使用 HMAC(macKey, "sub2api-master-verifier-v1")，避免直接泄露派生密钥
    QByteArray macKeyCopy = macKey_.toByteArrayCopy();
    QByteArray verifier = QMessageAuthenticationCode::hash(
        QByteArrayLiteral("sub2api-master-verifier-v1"), macKeyCopy, QCryptographicHash::Sha256);
    secureZeroMemory(macKeyCopy.data(), static_cast<std::size_t>(macKeyCopy.size()));

    return QString::fromLatin1(salt.toHex()) + QLatin1Char(':') + QString::fromLatin1(verifier.toHex());
}

bool MasterCipher::unlockWithPassphrase(const QString& passphrase, const QString& storedVerifier) {
    lock();
    const QStringList parts = storedVerifier.split(QLatin1Char(':'));
    if (parts.size() != 2) return false;

    QByteArray salt = QByteArray::fromHex(parts[0].toLatin1());
    QByteArray expectedVerifier = QByteArray::fromHex(parts[1].toLatin1());
    if (salt.size() != kSaltBytes || expectedVerifier.size() != 32) return false;

    QByteArray pwUtf8 = passphrase.toUtf8();
    SecureBuffer derived = pbkdf2HmacSha256(pwUtf8, salt, kPbkdf2Iterations, 64);
    secureZeroMemory(pwUtf8.data(), static_cast<std::size_t>(pwUtf8.size()));

    QByteArray candidateMacKey(reinterpret_cast<const char*>(derived.data() + 32), 32);
    QByteArray actualVerifier = QMessageAuthenticationCode::hash(
        QByteArrayLiteral("sub2api-master-verifier-v1"), candidateMacKey, QCryptographicHash::Sha256);
    secureZeroMemory(candidateMacKey.data(), static_cast<std::size_t>(candidateMacKey.size()));

    if (!constantTimeEquals(actualVerifier, expectedVerifier)) {
        return false;
    }

    encKey_.resize(32);
    macKey_.resize(32);
    std::memcpy(encKey_.data(), derived.data(), 32);
    std::memcpy(macKey_.data(), derived.data() + 32, 32);
    unlocked_ = true;
    return true;
}

bool MasterCipher::encryptSecret(const QString& plaintext, QString& outCipher, QString& outError) const {
    if (!unlocked_) {
        outError = QStringLiteral("主口令未解锁，无法加密密钥");
        return false;
    }
    if (plaintext.isEmpty()) {
        outCipher.clear();
        return true;
    }

    QByteArray iv = randomBytes(kIvBytes);
    QByteArray plainUtf8 = plaintext.toUtf8();
    QByteArray cipherBytes(plainUtf8.size(), '\0');

    aes256CtrTransform(encKey_.data(),
                       reinterpret_cast<const uint8_t*>(iv.constData()),
                       reinterpret_cast<const uint8_t*>(plainUtf8.constData()),
                       reinterpret_cast<uint8_t*>(cipherBytes.data()),
                       static_cast<std::size_t>(plainUtf8.size()));
    secureZeroMemory(plainUtf8.data(), static_cast<std::size_t>(plainUtf8.size()));

    QByteArray macPayload;
    macPayload.reserve(4 + iv.size() + cipherBytes.size());
    macPayload.append("v1|");
    macPayload.append(iv);
    macPayload.append(cipherBytes);

    QByteArray macKeyCopy = macKey_.toByteArrayCopy();
    QByteArray hmac = QMessageAuthenticationCode::hash(macPayload, macKeyCopy, QCryptographicHash::Sha256);
    secureZeroMemory(macKeyCopy.data(), static_cast<std::size_t>(macKeyCopy.size()));

    outCipher = QStringLiteral("v1:%1:%2:%3")
                    .arg(QString::fromLatin1(iv.toHex()),
                         QString::fromLatin1(cipherBytes.toHex()),
                         QString::fromLatin1(hmac.toHex()));
    return true;
}

bool MasterCipher::decryptSecret(const QString& cipherText, SecureString& outPlaintext, QString& outError) const {
    outPlaintext.clear();
    if (!unlocked_) {
        outError = QStringLiteral("主口令未解锁，无法解密密钥");
        return false;
    }
    if (cipherText.isEmpty()) {
        return true;
    }

    const QStringList parts = cipherText.split(QLatin1Char(':'));
    if (parts.size() != 4 || parts[0] != QLatin1String("v1")) {
        outError = QStringLiteral("密文格式非法或版本不受支持");
        return false;
    }

    QByteArray iv = QByteArray::fromHex(parts[1].toLatin1());
    QByteArray cipherBytes = QByteArray::fromHex(parts[2].toLatin1());
    QByteArray expectedHmac = QByteArray::fromHex(parts[3].toLatin1());
    if (iv.size() != kIvBytes || expectedHmac.size() != 32) {
        outError = QStringLiteral("密文元数据损坏");
        return false;
    }

    QByteArray macPayload;
    macPayload.reserve(4 + iv.size() + cipherBytes.size());
    macPayload.append("v1|");
    macPayload.append(iv);
    macPayload.append(cipherBytes);

    QByteArray macKeyCopy = macKey_.toByteArrayCopy();
    QByteArray actualHmac = QMessageAuthenticationCode::hash(macPayload, macKeyCopy, QCryptographicHash::Sha256);
    secureZeroMemory(macKeyCopy.data(), static_cast<std::size_t>(macKeyCopy.size()));

    if (!constantTimeEquals(actualHmac, expectedHmac)) {
        outError = QStringLiteral("密钥完整性校验失败（密文可能被篡改或主口令不匹配）");
        return false;
    }

    QByteArray plainBytes(cipherBytes.size(), '\0');
    aes256CtrTransform(encKey_.data(),
                       reinterpret_cast<const uint8_t*>(iv.constData()),
                       reinterpret_cast<const uint8_t*>(cipherBytes.constData()),
                       reinterpret_cast<uint8_t*>(plainBytes.data()),
                       static_cast<std::size_t>(cipherBytes.size()));

    outPlaintext = SecureString(plainBytes);
    secureZeroMemory(plainBytes.data(), static_cast<std::size_t>(plainBytes.size()));
    return true;
}

QString MasterCipher::maskApiKey(const QString& key) {
    const QString trimmed = key.trimmed();
    if (trimmed.isEmpty()) {
        return QStringLiteral("(未配置)");
    }
    if (trimmed.size() <= 8) {
        return QStringLiteral("****");
    }
    return trimmed.left(4) + QStringLiteral("****") + trimmed.right(4);
}

} // namespace sub2api
