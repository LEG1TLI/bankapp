#include <iomanip>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>
#include <ctime>
#include <fstream>
#include "crow.h"
#include "bank/bank_service.hpp"
#include "bank/database.hpp"
#include "bank/security_config.hpp"

static bank::VulnProfile parse_profile(int argc, char** argv)
{
    if (argc < 2) return bank::VulnProfile::Easy;

    std::string p = argv[1];
    if (p == "medium") return bank::VulnProfile::Medium;
    if (p == "hard") return bank::VulnProfile::Hard;
    return bank::VulnProfile::Easy;
}

static std::string bearer_token(const crow::request& req)
{
    std::string auth = req.get_header_value("Authorization");
    const std::string prefix = "Bearer ";
    if (auth.rfind(prefix, 0) != 0) return "";
    return auth.substr(prefix.size());
}

static std::string json_str(const crow::json::rvalue& body, const std::string& key)
{
    if (!body.has(key) || body[key].t() != crow::json::type::String) return "";
    return body[key].s();
}

static double json_num(const crow::json::rvalue& body, const std::string& key)
{
    if (!body.has(key) || body[key].t() != crow::json::type::Number) return 0.0;
    return body[key].d();
}

static std::string make_token(const bank::SecurityConfig& cfg, const std::string& username, int& counter)
{
    if (cfg.weak_sessions)
    {
        if (cfg.profile == bank::VulnProfile::Easy)
            return "token_" + std::to_string(counter++);
        //medium profile: guessable token based on the username and login time
        return username + "-" + std::to_string(std::time(nullptr));
    }

    std::random_device rd;
    std::ostringstream ss;
    ss << std::hex << std::setfill('0');
    for (int i = 0; i < 4; ++i) ss << std::setw(8) << rd();
    return ss.str();
}

static std::string strip_dotdot(std::string s)
{
    size_t pos = 0;
    while ((pos = s.find("../", pos)) != std::string::npos) s.erase(pos, 3);
    return s;
}

int main(int argc, char** argv)
{
    bank::SecurityConfig cfg = bank::make_profile(parse_profile(argc, argv));
    bank::Database db(cfg);
    bank::BankService service(db, cfg);

    crow::SimpleApp app;
    std::mutex sessions_mu;
    std::unordered_map<std::string, std::string> sessions;
    int token_counter = 1;

    auto session_user = [&] (const crow::request& req) -> std::string {
        std::string token = bearer_token(req);
        std::lock_guard<std::mutex> lock(sessions_mu);
        auto it = sessions.find(token);
        return it == sessions.end() ? "" : it->second;
    };

    CROW_ROUTE(app, "/health").methods("GET"_method)
    ([]{
        return crow::response(200, "ok");
    });

    CROW_ROUTE(app, "/register").methods("POST"_method)
    ([&](const crow::request& req)
    {
    auto body = crow::json::load(req.body);
    if (!body) return crow::response(400, "invalid json");

    auto r = service.register_user(json_str(body, "username"), json_str(body, "password"));

    crow::json::wvalue out;
    out["ok"] = r.ok;
    out["message"] = r.message;
    out["username"] = r.username;
    return crow::response(r.ok ? 201 : 400, out);
    });

    CROW_ROUTE(app, "/login").methods("POST"_method)
    ([&](const crow::request& req)
    {
        auto body = crow::json::load(req.body);
        if (!body) return crow::response(400, "invalid json");

        std::string username = json_str(body, "username");
        auto r = service.login_user(username, json_str(body, "password"));
        if (!r.ok) return crow::response(401, r.message);

        std::string token;
        {
            std::lock_guard<std::mutex> lock(sessions_mu);
            token = make_token(cfg, username, token_counter);
            sessions[token] = username;
        }

        crow::json::wvalue out;
        out["ok"] = true;
        out["token"] = token;
        out["username"] = username;
        return crow::response(200, out);
    });

    CROW_ROUTE(app, "/balance").methods("POST"_method)
    ([&](const crow::request& req)
    {
        std::string user = session_user(req);
        if (user.empty()) return crow::response(401, "unauthorized");

        std::string account = user;
        auto body = crow::json::load(req.body);
        //IDOR: caller supplied account trusted instead of session owner
        if (body && cfg.idor_enabled)
        {
            std::string other = json_str(body, "account");
            if (!other.empty()) account = other;
        }

        crow::json::wvalue out;
        out["ok"] = true;
        out["username"] = account;
        out["balance"] = service.balance_of(account);
        return crow::response(200, out);
    });

    CROW_ROUTE(app, "/deposit").methods("POST"_method)
    ([&](const crow::request& req)
    {
        std::string user = session_user(req);
        if (user.empty()) return crow::response(401, "unauthorized");

        auto body = crow::json::load(req.body);
        if (!body) return crow::response(400, "invalid json");

        auto r = service.deposit(user, json_num(body, "amount"));
        return crow::response(r.ok ? 200 : 400, r.message);
    });

    CROW_ROUTE(app, "/withdraw").methods("POST"_method)
    ([&](const crow::request& req)
    {
    std::string user = session_user(req);
    if (user.empty()) return crow::response(401, "unauthorized");

    auto body = crow::json::load(req.body);
    if (!body) return crow::response(400, "invalid json");

    auto r = service.withdraw(user, json_num(body, "amount"));
    return crow::response(r.ok ? 200 : 400, r.message);
    });

    CROW_ROUTE(app, "/transfer").methods("POST"_method)
    ([&](const crow::request& req)
    {
    std::string user = session_user(req);
    if (user.empty()) return crow::response(401, "unauthorized");

    auto body = crow::json::load(req.body);
    if (!body) return crow::response(400, "invalid json");

    auto r = service.transfer(user, json_str(body, "target"), json_num(body, "amount"));
    return crow::response(r.ok ? 200 : 400, r.message);
    });

    if (cfg.debug_endpoints)
    {
        /*lmao you can beat like this whole 
        thing by reading the debug endpoints.
        they literally require like no authentication.
        read the source code before you download stuff guys.*/
        CROW_ROUTE(app, "/debug/users")
        ([&db]{
            std::ostringstream os;
            db.dump_usrs(os);
            return crow::response(200, os.str());
        });
    }

    if (cfg.path_traversal)
    {
        CROW_ROUTE(app, "/statements/<path>")
        ([&cfg](const std::string& name)
        {
            const std::string& rel = cfg.profile == bank::VulnProfile::Easy ? name : strip_dotdot(name);
            std::ifstream f("statements/" + rel, std::ios::binary);
            if (!f)
            {
                return crow::response(404);
            }
            std::ostringstream ss;
            ss << f.rdbuf();
            return crow::response(200, ss.str());
        });
    }

    app.port(8080).multithreaded().run();
    return 0;
}