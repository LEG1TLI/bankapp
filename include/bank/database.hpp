#pragma once

#include <mutex>
#include <string>
#include <ostream>
#include "bank/security_config.hpp"

struct sqlite3;

namespace bank
{
    class Database
    {
        public:
        explicit Database(const SecurityConfig& cfg, const std::string& path = "");
        ~Database();
        Database(const Database&) = delete;
        Database& operator=(const Database&) = delete;

        bool user_exists(const std::string& username) const;
        bool manager_exists(const std::string& username) const;

        bool create_new_user(const std::string& username, const std::string& password);
        bool delete_user(const std::string& username);

        bool validate_usr_password(const std::string& username, const std::string& password) const;
        bool validate_mngr_password(const std::string& username, const std::string& password) const;

        double get_balance(const std::string& username) const;
        bool set_balance(const std::string& username, double new_balance);

        bool transfer_funds(const std::string& from_user,
            const std::string& to_user, double amount,
            bool race_window_enabled);

        void dump_usrs(std::ostream& os) const;

        private:
        bool check_password(const std::string& username, const std::string& password, const char* role) const;
        bool insert_user(const std::string& username, const std::string& password, const char* role, double balance);
        void seed();

        sqlite3* db_ = nullptr;
        SecurityConfig cfg_;
        mutable std::mutex mu_;
    };
}