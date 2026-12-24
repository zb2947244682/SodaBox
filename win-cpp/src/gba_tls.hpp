#pragma once
#define SECURITY_WIN32
#include <security.h>
#include <schannel.h>
#include <wincrypt.h>

namespace gba::link {
inline constexpr char relayKey[] = "127468280f51e2290945d82ce1519c32063e7829dc10e2eb8211488523cb36d4";
struct SecureStream {
    CredHandle cred{};
    CtxtHandle ctx{};
    SecPkgContext_StreamSizes sizes{};
    bool acquired = false, initialized = false;
    Bytes encrypted, clear;
    std::function<int(bool, BYTE*, int, ULONGLONG)> io;
    ~SecureStream() {
        if (initialized)
            DeleteSecurityContext(&ctx);
        if (acquired)
            FreeCredentialsHandle(&cred);
    }
    void writeAll(BYTE* p, int n, ULONGLONG end) {
        while (n) {
            auto sent = io(true, p, n, end);
            p += sent;
            n -= sent;
        }
    }
    void receive(ULONGLONG end) {
        auto offset = encrypted.size();
        need(offset < 131072);
        encrypted.resize(offset + 16384);
        auto got = io(false, encrypted.data() + offset, 16384, end);
        encrypted.resize(offset + got);
    }
    void retain(ULONG count) {
        need(count <= encrypted.size());
        encrypted.erase(encrypted.begin(), encrypted.end() - count);
    }
    void verify(const std::string& pin) {
        PCCERT_CONTEXT cert{};
        need(QueryContextAttributesW(&ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &cert) == SEC_E_OK);
        Finally cleanup{[&] { CertFreeCertificateContext(cert); }};
        BYTE* der = nullptr;
        DWORD len = 0;
        need(CryptEncodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO,
                                 &cert->pCertInfo->SubjectPublicKeyInfo, CRYPT_ENCODE_ALLOC_FLAG, nullptr,
                                 &der, &len) != 0);
        Finally freeKey{[&] { LocalFree(der); }};
        BYTE sum[32]{};
        need(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, der, len, sum, 32) >= 0);
        std::string actual;
        for (auto b : sum)
            actual += std::format("{:02x}", b);
        if (actual != pin || CertVerifyTimeValidity(nullptr, cert->pCertInfo) != 0)
            throw L"联机服务器身份验证失败，请检查设备时间和应用版本。";
    }
    void handshake(const std::string& pin) {
        SCHANNEL_CRED options{};
        options.dwVersion = SCHANNEL_CRED_VERSION;
        options.grbitEnabledProtocols = SP_PROT_TLS1_2_CLIENT;
        options.dwFlags =
            SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS | SCH_USE_STRONG_CRYPTO;
        TimeStamp expiry{};
        need(AcquireCredentialsHandleW(nullptr, const_cast<wchar_t*>(UNISP_NAME_W), SECPKG_CRED_OUTBOUND,
                                       nullptr, &options, nullptr, nullptr, &cred, &expiry) == SEC_E_OK);
        acquired = true;
        auto end = GetTickCount64() + 10000;
        for (;;) {
            SecBuffer in[2] = {{ULONG(encrypted.size()), SECBUFFER_TOKEN, encrypted.data()},
                               {0, SECBUFFER_EMPTY, nullptr}};
            SecBuffer out{0, SECBUFFER_TOKEN, nullptr};
            SecBufferDesc inputs{SECBUFFER_VERSION, 2, in}, outputs{SECBUFFER_VERSION, 1, &out};
            ULONG flags = 0;
            auto result = InitializeSecurityContextW(
                &cred, initialized ? &ctx : nullptr, nullptr,
                ISC_REQ_STREAM | ISC_REQ_CONFIDENTIALITY | ISC_REQ_ALLOCATE_MEMORY |
                    ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_MANUAL_CRED_VALIDATION,
                0, SECURITY_NATIVE_DREP, initialized ? &inputs : nullptr, 0, &ctx, &outputs, &flags,
                &expiry);
            Finally release{[&] {
                if (out.pvBuffer)
                    FreeContextBuffer(out.pvBuffer);
            }};
            if (result == SEC_E_INCOMPLETE_MESSAGE) {
                receive(end);
                continue;
            }
            if (result != SEC_I_CONTINUE_NEEDED && result != SEC_E_OK)
                throw L"联机服务器 TLS 握手失败。";
            initialized = true;
            if (out.cbBuffer)
                writeAll(static_cast<BYTE*>(out.pvBuffer), int(out.cbBuffer), end);
            retain(in[1].BufferType == SECBUFFER_EXTRA ? in[1].cbBuffer : 0);
            if (result == SEC_E_OK)
                break;
            if (encrypted.empty())
                receive(end);
        }
        verify(pin);
        need(QueryContextAttributesW(&ctx, SECPKG_ATTR_STREAM_SIZES, &sizes) == SEC_E_OK &&
             sizes.cbMaximumMessage);
    }
    void transfer(bool sending, void* buf, size_t length, ULONGLONG end) {
        auto p = static_cast<BYTE*>(buf);
        while (length) {
            if (sending) {
                auto n = ULONG(std::min<size_t>(length, sizes.cbMaximumMessage));
                Bytes packet(sizes.cbHeader + n + sizes.cbTrailer);
                auto data = packet.data() + sizes.cbHeader;
                memcpy(data, p, n);
                SecBuffer b[4] = {{sizes.cbHeader, SECBUFFER_STREAM_HEADER, packet.data()},
                                  {n, SECBUFFER_DATA, data},
                                  {sizes.cbTrailer, SECBUFFER_STREAM_TRAILER, data + n},
                                  {}};
                SecBufferDesc desc{SECBUFFER_VERSION, 4, b};
                need(EncryptMessage(&ctx, 0, &desc, 0) == SEC_E_OK);
                writeAll(packet.data(), int(b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer), end);
                p += n;
                length -= n;
            } else if (!clear.empty()) {
                auto n = std::min(length, clear.size());
                memcpy(p, clear.data(), n);
                p += n;
                length -= n;
                clear.erase(clear.begin(), clear.begin() + n);
            } else {
                if (encrypted.empty())
                    receive(end);
                SecBuffer b[4] = {{ULONG(encrypted.size()), SECBUFFER_DATA, encrypted.data()}, {}, {}, {}};
                SecBufferDesc desc{SECBUFFER_VERSION, 4, b};
                auto result = DecryptMessage(&ctx, &desc, 0, nullptr);
                if (result == SEC_E_INCOMPLETE_MESSAGE) {
                    receive(end);
                    continue;
                }
                if (result != SEC_E_OK)
                    throw L"在线房间已关闭或连接中断。";
                ULONG extra = 0;
                for (auto& part : b) {
                    if (part.BufferType == SECBUFFER_EXTRA)
                        extra = part.cbBuffer;
                    if (part.BufferType == SECBUFFER_DATA && part.cbBuffer) {
                        auto data = static_cast<BYTE*>(part.pvBuffer);
                        clear.assign(data, data + part.cbBuffer);
                    }
                }
                retain(extra);
            }
        }
    }
};
} // namespace gba::link
