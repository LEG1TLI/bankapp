#pragma once 

namespace bank
{
    enum class VulnProfile {
        Easy,
        Medium,
        Hard
    };
    enum class PasswordStorage {
        Plaintext,
        Hashed,
        SaltedHash
    };

    struct SecurityConfig
    {
        VulnProfile profile = VulnProfile::Easy;

        bool idor_enabled = true;
        bool weak_sessions = true;
        bool race_window_enabled = true;
        bool unsafe_input_parsing = true;
        bool weak_passwords = true;
        bool debug_endpoints = true;
        bool path_traversal = true;
        bool sql_injection = true;
        PasswordStorage password_storage = PasswordStorage::Plaintext;
    };

    SecurityConfig make_profile(VulnProfile profile);
    const char* profile_name(VulnProfile profile);
}