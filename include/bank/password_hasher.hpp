#pragma once 

#include <string>
#include "bank/security_config.hpp"

namespace bank
{
    std::string make_salt(PasswordStorage mode);
    std::string hash_password(PasswordStorage mode, const std::string& password, const std::string& salt);
}