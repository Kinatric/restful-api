#include "kinatric_httpd/board.hpp"
#include <kinatric/robot/channel/channel_factory.hpp>
#include <array>
#include <chrono>
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

namespace {
namespace err = kinatric::robot::error;
std::string hex(const unsigned char* data, size_t size) {
    constexpr char digits[] = "0123456789abcdef";
    std::string out(size * 2, '0');
    for (size_t i = 0; i < size; ++i) {
        out[2*i] = digits[data[i] >> 4];
        out[2*i+1] = digits[data[i] & 15];
    }
    return out;
}
void check(int code) {
    switch (code) {
    case err::Ok: return;
    case err::Timeout: throw Failure(504, "OUTCOME_UNKNOWN", code);
    case err::InvalidParameter: throw Failure(400, "INVALID_ARGUMENT", code);
    case err::ControlOccupied: throw Failure(409, "CONTROL_OCCUPIED", code);
    case err::ApiNotRegistered:
    case err::NotImplemented: throw Failure(501, "UNSUPPORTED_OPERATION", code);
    case err::NotReady: throw Failure(503, "BOARD_NOT_READY_OR_EXPIRED", code);
    default: throw Failure(502, "BOARD_ERROR", code);
    }
}
}

int64_t now_ns() {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}

std::string principal(const std::string& value) {
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(value.data()), value.size(), digest);
    return hex(digest, sizeof digest);
}

std::string session_id() {
    unsigned char bytes[32];
    if (RAND_bytes(bytes, sizeof bytes) != 1) throw std::runtime_error("RAND_bytes failed");
    return hex(bytes, sizeof bytes);
}

bool secure_equal(const std::string& left, const std::string& right) {
    return left.size() == right.size() && CRYPTO_memcmp(left.data(), right.data(), left.size()) == 0;
}

Board::Board(const Json& dds) : expected_profile_(dds.value("profile_hash", "")) {
    const int domain = dds.at("domain");
    if (domain < 0 || domain > 232) throw std::runtime_error("dds.domain must be between 0 and 232");
    kinatric::robot::ChannelFactory::Instance()->Init(domain, dds.value("interface", ""), dds.value("peer", ""));
    states_.Init();
    for (auto* client : std::array<kinatric::robot::Client*, 3>{&sport_, &mode_, &robot_}) {
        client->Init();
        client->SetTimeout(0.45f);
    }
}

d2::StateSnapshot Board::snapshot() const {
    auto snapshot = states_.Read();
    if (!snapshot.Online(1000) || !snapshot.description.received_ms)
        throw Failure(503, "GATEWAY_OFFLINE");
    if (!expected_profile_.empty() && snapshot.description.profile_hash != expected_profile_)
        throw Failure(409, "DEVICE_PROFILE_MISMATCH");
    return snapshot;
}

Json Board::query(const std::string& path) {
    if (path == "mode") {
        std::string form, name;
        check(mode_.CheckMode(form, name));
        return {{"form", form}, {"name", name}};
    }
    if (path == "services") {
        std::vector<d2::ServiceState> services;
        check(robot_.ServiceList(services));
        auto entries = Json::array();
        for (const auto& entry : services)
            entries.push_back({{"name",entry.name},{"status",entry.status},{"protect",entry.protect}});
        return {{"services",entries}};
    }
    auto service = path.substr(8);
    kinatric::robot::Client* client = &sport_;
    if (service == "motion_switcher") client = &mode_;
    if (service == "robot_state") client = &robot_;
    return {{"service",service},{"server_api_version",client->GetServerApiVersion()}};
}

void Board::command(const std::string& path, const Json& args) {
    if (path == "sport/move")
        check(sport_.Move(args.at("vx").get<float>(), args.at("vy").get<float>(), args.at("vyaw").get<float>()));
    else if (path == "sport/stop") check(sport_.StopMove());
    else if (path == "sport/damp") check(sport_.Damp());
    else if (path == "sport/stand-up") check(sport_.StandUp());
    else if (path == "sport/stand-down") check(sport_.StandDown());
    else if (path == "mode/select") check(mode_.SelectMode(args.at("name").get<std::string>()));
    else if (path == "mode/release") check(mode_.ReleaseMode());
    else throw Failure(501, "UNSUPPORTED_OPERATION");
}
