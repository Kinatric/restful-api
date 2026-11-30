#pragma once
#include "kinatric_httpd/board.hpp"
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>

using Params = std::multimap<std::string, std::string>;
using Response = std::pair<int, Json>;
struct Credential { std::string app, permission; };

class Api {
public:
    Api(Json config, Board& board);
    Credential authenticate(const std::string& authorization) const;
    Response handle(const std::string& method, const std::string& path, const Params& params,
                    const Json& body, const Credential& app, const std::string& token, int64_t arrival);
private:
    struct Session {
        std::string app, id, request;
        int64_t last_seen, seq = 0;
    };
    struct Record { int64_t time; Json signature, result; std::optional<Failure> error; };
    Json config_;
    const std::string boot_ = session_id();
    Board& board_;
    std::mutex mutex_;
    std::optional<Session> session_;
    std::map<std::pair<std::string,std::string>, Record> records_;
    std::deque<std::pair<std::string,std::string>> record_order_;
    Response action(const std::string& path, const Json& body, const std::string& app,
                    Session* session, const d2::StateSnapshot& state, int64_t arrival);
};
