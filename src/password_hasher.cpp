#include "bank/password_hasher.hpp"
#include <openssl/evp.h>
#include <openssl/rand.h>

namespace
{
    std::string to_hex(const unsigned char* data, size_t len)
    {
        static const char* digits = "0123456789abcdef";
        std::string s;
        s.reserve(len * 2);
        for (size_t i = 0; i < len; ++i)
        {
            s += digits[data[i] >> 4];
            s += digits[data[i] & 15];
        }
        return s;
    }
}

namespace bank
{
    std::string make_salt(PasswordStorage mode)
    {
        if (mode != PasswordStorage::Pbkdf2)
        {
            return "";
        }
        unsigned char raw[16];
        RAND_bytes(raw, sizeof raw);
        return to_hex(raw, sizeof raw);
    }

    std::string hash_password(PasswordStorage mode, const std::string& password, const std::string& salt)
    {
        switch(mode)
        {
            case PasswordStorage::Plaintext:
                return password;
            
            case PasswordStorage::Md5:
            {
                unsigned char out[EVP_MAX_MD_SIZE];
                unsigned int len = 0;
                EVP_Digest(password.data(), password.size(), out, &len, EVP_md5(), nullptr);
                return to_hex(out, len);
            }

            case PasswordStorage::Pbkdf2:
            {
                unsigned char out[32];
                PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
                    reinterpret_cast<const unsigned char*>(salt.data()), static_cast<int>(salt.size()),
                    10000, EVP_sha256(), sizeof out, out);
                return to_hex(out, sizeof out);
            }
        }
        return ""; 
    }
}