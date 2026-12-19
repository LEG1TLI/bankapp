#include "bank/database.hpp"
#include "bank/password_hasher.hpp"
#include <sqlite3.h>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <thread>
#include <fstream>
#include <sstream>

namespace
{
    struct Stmt
    {
        sqlite3_stmt* s = nullptr;
        Stmt(sqlite3* db, const std::string* sql)
        {
            if (sqlite3_prepare_v2(db, sql.c_str(), -1, &s, nullptr) != SQLITE_OK) 
            {
                s = nullptr;
            }
        }
        ~Stmt()
        {
            sqlite3_finalize(s);
        }
        Stmt(const Stmt&) = delete;
        Stmt& operator=(const Stmt&) = delete;

        explicit operator bool() const
        {
            return s != nullptr;
        }
        void text(int i, const std::string& v)
        {
            sqlite3_bind_text(s, i, v.c_str(), -1, SQLITE_TRANSIENT);
        }
        bool row()
        {
            return s && sqlite3_step(s) == SQLITE_ROW;
        }
        bool done()
        {
            return s && sqlite3_step(s) == SQLITE_DONE;
        }
    };

    //keep injectable loginquery from touching pragma
    int authorizer(void*, int action, const char*, const char*, const char*, const char*)
    {
        return (action == SQLITE_ATTACH || action == SQLITE_PRAGMA) ? SQLITE_DENY : SQLITE_OK;
    }

    std::string read_file(const std::string& path)
    {
        std::fstream f(path, std::ios::binary);
        if (!f)
        {
            throw std::runtime_error("cannot read " + path);
        }
        std::ostringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }
}


namespace bank
{
    Database::Database(const SecurityConfig& cfg, const std::string& path) : cfg_(cfg)
    {
        std::string file = path;
        if (file.empty())
        {
            const char* env = std::getenv("BANK_DB");
            file = env ? env : std::string("data/bank_") + profile_name(cfg.profile) + ".db";
        }

        const auto parent = std::filesystem::path(file).parent_path();
        if (!parent.empty()) std::filesystem::create_directories(parent);

        if (sqlite3_open(file.c_str(), &db_) != SQLITE_OK)
        {
            sqlite3_close(db_);
            throw std::runtime_error("cannot opend database: " + file);
        }

        sqlite3_exec(
            db_,
            "CREATE TABLE IF NOT EXISTS users ("
            "username TEXT PRIMARY KEY,"
            "password_hash TEXT NOT NULL,"
            "salt TEXT NOT NULL DEFAULT '',"
            "balance REAL NOT NULL DEFAULT 0,"
            "role TEXT NOT NULL DEFAULT 'user'"
            ");",
            nullptr,
            nullptr,
            nullptr
        );

        seed();
        sqlite3_set_authorizer(db_, authorizer, nullptr);
    }

    Database::~Database()
    {
        sqlite3_close(db_);
    }

    void Database::seed()
    {
        {
            Stmt count(db_, "SELECT COUNT(*) FROM users");
            if (count.row() && sqlite3_column_int(count.s, 0) > 0)
            {
                return;
            }

            if (cfg_.profile == VulnProfile::Hard)
            {
                insert_user("admin", "vault-keeper-77", "manager", 0.0);
                insert_user("alice", "sunshine2020", "user", 1000.0);
                insert_user("bob", "bankvault99", "user", 500.0);
            }
            else
            {
                insert_user("admin", "admn", "manager", 0.0);
                insert_user("alice", "password123", "user", 1000.0);
                insert_user("bob", "letmein", "user", 500.0);
            }
        }

        bool Database::insert_user(const std::string& username, const std::string& password,
            const char* role, double balance)
        {
            const std::string salt = make_salt(cfg_.password_storage);
            Stmt st(db_, "INSERT INTO users (username, password_hash, salt, balance, role) VALUES (?, ?, ?, ?, ?)");
            if (!st) 
                {
                    return false;
                }
            st.text(1, username);
            st.text(2, hash_password(cfg_.password_storage, password, salt));
            st.text(3, salt);
            sqlite3_bind_double(st.s, 4, balance);
            st.text(5, role);
            return st.done();
        }

        bool Database::check_password(const std::string& username, const std::string& password, const char* role) const
        {
            std::lock_guard<std::mutex> lock(mu_);

            if (cfg.sql_injection)
            {
                //intentionally injectable path!!!
                const std::string query = "SELECT 1 FROM users WHERE username='" + username +
                    "' AND password_hash='" + hash_password(cfg_.password_storage, password, "") +
                    "' AND role='" + role + "'";
                Stmt st(db_, query);
                return st.row();
            }

            Stmt st(db_, "SELECT password_hash, salt FROM users WHERE username = ? AND role = ?");
            if (!st)
            {
                return false;
            }
            st.text(1, username);
            st.text(2, role);
            if (!st.row())
            {
                return false;
            }
            return col_text(st.s, 0) == hash_password(cfg_.password_storage, password, col_text(st.s, 1));
        }

        bool Database::validate_usr_password(const std::string& username, const std::string& password) const
        {
            return check_password(username, password, "user");
        }
        
        bool Database::validate_mngr_password(const std::string& username, const std::string& password) const
        {
            return check_password(username, password, "manager");
        }

        bool Database::user_exists(const std::string& username) const
        {
            std::lock_guard<std::mutex> lock(mu_);
            Stmt st(db_, "SELECT 1 FROM users WHERE username = ?");
            if (!st)
            {
                return false;
            }
            st.text(1, username);
            return st.row();
        }

        bool Database::manager_exists(const std::string& username) const
        {
            std::lock_guard<std::mutex> lock(mu_);
            Stmt st(db_, "SELECT 1 FROM users WHERE username = ? AND role = 'manager'");
            if (!st)
            {
                return false;
            }
            st.text(1, username);
            return st.row();
        }

        bool Database::create_new_user(const std::string& username, const std::string& password)
        {
            std::lock_guard<std::mutex> lock(mu_);
            return insert_user(username, password, "user", 0.0);
        }

        bool Database::delete_user(const std::string& username)
        {
            std::lock_guard<std::mutex> lock(mu_);
            Stmt st(db_, "DELETE FROM users WHERE username = ?");
            if (!st)
            {
                return false;
            }
            st.text(1, username);
            return st.done() && sqlite3_changes(db_) == 1;
        }

        double Database::get_balance(const std::string& username) const
        {
            std::lock_guard<std::mutex> lock(mu_);
            Stmt st(db_, "SELECT balance FROM users WHERE username = ?");
            if (!st)
            {
                return 0.0;
            }
            st.text(1, username);
            return st.row() ? sqlite3_column_double(st.s, 0) : 0.0;
        }

        bool Database::set_balance(const std::string& username, double new_balance)
        {
            std::lock_guard<std::mutex> lock(mu_);
            Stmt st(db_, "UPDATE users SET balance = ? WHERE username = ?");
            if (!st)
            {
                return false;
            }
            sqlite3_bind_double(st.s, 1, new_balance);
            st.text(2, username);
            return st.done() && sqlite3_changes(db_) == 1;
        }

        bool Database::transfer_funds(const std::string& from_user,
            const std::string& to_user, double amount, bool race_window_enabled)
        {
            if (!(amount > 0.0) || !std::isfinite(amount))
            {
                return false;
            }

            if (race_window_enabled)
            {
                //check, sleep, then write absolute values so concurrent transfers double spend
                if (!user_exists(from_user) || !user_exists(to_user))
                {
                    return false;
                }
                const double from_balance = get_balance(from_user);
                if (from_balance < amount) 
                {
                    return false;
                }

                std::this_thread::sleep_for(std::chrono::milliseconds(100));

                return set_balance(from_user, from_balance - amount)
                    && set_balance(to_user, get_balance(to_user) + amount);
            }

            std::lock_guard<std::mutex> lock(mu_);
            if (sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) != SQLITE_OK)
            {
                return false;
            }

            bool ok = false;
            {
                Stmt debit(db_, "UPDATE users SET balance = balance - ?1 WHERE username = ?2 AND balance >= ?1");
                Stmt credit(db_, "UPDATE users SET balance = balance + ?1 WHERE username = ?2");
                if (debit && credit)
                {
                    sqlite3_bind_double(debit.s, 1, amount);
                    debit.text(2, from_user);
                    sqlite3_bind_double(credit.s, 1, amount);
                    credit.text(2, to_user);
                    ok = debit.done() && sqlite3_changes(db_) == 1
                        && credit.done() && sqlite3_changes(db_) == 1;
                }
            }
            sqlite3_exec(db_, ok ? "COMMIT" : "ROLLBACK", nullptr, nullptr, nullptr);
            return ok;
        }

        void Database::dump_usrs(std::ostream& os) const
        {
            std::lock_guard<std::mutex> lock(mu_);
            Stmt st(db_, "SELECt username, password_hash, balance FROM users");
            if (!st)
            {
                return;
            }
            while (sqlite3_step(st.s) == SQLITE_ROW)
            {
                os << col_text(st.s, 0) << " " << col_text(st.s, 1) << " " << sqlite3_column_double(st.s, 2) << "\n";
            }
        }
    }
}

//Todo: remove hardcoded user seeding
//Todo: add dynamic user seeding mechanism
//todo: add super rich account (keep hidden as special prize)