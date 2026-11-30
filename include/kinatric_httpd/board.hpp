#pragma once
#include <json.hpp>
#include <kinatric/robot/d2/motion_switcher/motion_switcher_client.hpp>
#include <kinatric/robot/d2/robot_state/robot_state_client.hpp>
#include <kinatric/robot/d2/sport/sport_client.hpp>
#include <kinatric/robot/d2/state/state_subscriber.hpp>
#include <stdexcept>
#include <string>

using Json = nlohmann::json;
namespace d2 = kinatric::robot::d2;

struct Failure : std::runtime_error {
    int status;
    Json board_code;
    Failure(int status, const std::string& code, Json board_code = nullptr)
        : std::runtime_error(code), status(status), board_code(board_code) {}
};

int64_t now_ns();
std::string principal(const std::string& value);
std::string session_id();
bool secure_equal(const std::string& left, const std::string& right);

class Board {
public:
    explicit Board(const Json& dds);
    d2::StateSnapshot snapshot() const;
    Json query(const std::string& path);
    void command(const std::string& path, const Json& args);

private:
    d2::StateSubscriber states_;
    d2::SportClient sport_;
    d2::MotionSwitcherClient mode_;
    d2::RobotStateClient robot_;
    std::string expected_profile_;
};
