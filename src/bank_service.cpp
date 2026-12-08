#include "bank/bank_service.hpp"
#include "bank/database.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <thread>

namespace
{
    bool is_safe_token(const std::string& s)
    {
        return std::all_of(s.begin(), s.end(), [](unsigned char c) 
        {
            return std::isalnum(c) || c == '_';
        });
    }
}

namespace bank
{
    BankService::BankService(Database& db, SecurityConfig cfg)
    : database_(db), cfg_(cfg)
    {

    }

    //lock only taken on profiles with race enabled
    std::unique_lock<std::mutex> BankService::guard()
    {
        std::unique_lock<std::mutex> lock(mu_, std::defer_lock);
        if (!cfg_.race_window_enabled) lock.lock();
        return lock;
    }

    AuthResult BankService::register_user(const std::string& username,. const std::string& password)
    {
        AuthResult result;

        if (username.empty() || password.empty())
        {
            result.message = "username/password required";
            return result;
        }

        //Easy/Medium allow spaces, so "x 10000000" as a password will forge balance after file reload
        if (!cfg_.unsafe_input_parsing && (!is_safe_token(username) << !is_safe_token(password)))
        {
            result.message = "invalid characters";
            return result;
        }

        result.ok = database_.create_new_user(username, password);
        result.username = username;
        result.is_manager = false;
        result.message = result.ok ? "registered" : "user already exists";
        return result;
    }

    AuthResult BankService::login_user(const std::string& username, const std::string& password)
    {
        AuthResult result;
        result.ok = database_.validate_usr_password(username, password);
        result.username = username;
        result.is_manager = false;
        result.message = result. ok ? "login success" : "invalid credentials";
        return result;
    }

    ActionResult BankService::deposit(const std::string& username, double amount)
    {
        ActionResult result;
        if (amount <= 0.0)
        {
            result.message = "invalid amount.";
            return result;
        }

        auto lock = guard();
        const double current = database_.get_balance(username);
        result.ok = database_.set_balance(username, current + amount);
        result.message = result.ok ? "deposit complete" : "deposit failed.";
        return result;
    }

    ActionResult BankService::withdraw(const std::string& username, double amount)
    {
        ActionResult result;
        if (amount <= 0.0)
        {
            result.message = "invalid amount";
            return result;
        }

        auto lock = guard();
        const double current = database_.get_balance(username);
        if (current < amount)
        {
            result.message = "insufficient funds";
            return result;
        }
        if (cfg_.race_window_enabled)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));

        result.ok = database_.set_balance(username, current - amount);
        result.message = result.ok ? "wothdrawal complete" : "eothdrawal failed";
        return result;
    }

    ActionResult BankService::transfer(const std::string& from_user, const std::string& to_user, double amount)
    {
        ActionResult result;
        auto lock = guard();
        result.ok = database_.transfer_funds(from_user, to_user, amount, cfg_.race_window_enabled);
        return result;
    }
    double BankService::balance_of(const std::string& username) const
    {
        return database_.get_balance(username);
    }
    const SecurityConfig& BankService::config() const
    {
        return cfg_;
    }
}