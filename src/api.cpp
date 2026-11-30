#include "kinatric_httpd/api.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <sstream>

namespace {
const std::set<std::string> actions{
    "sport/stand-up", "sport/stand-down", "sport/move", "sport/stop", "sport/damp", "mode/select", "mode/release"};
const std::set<std::string> queries{"mode", "services", "version/sport", "version/motion_switcher", "version/robot_state"};
constexpr int64_t session_timeout_ns = 5000000000LL;
constexpr int64_t command_max_age_ns = 300000000LL;
const Json directory = {
    {"GET", {"","device","state","mode","services","version/sport","version/motion_switcher",
             "version/robot_state","control/session","operations/{request_id}"}},
    {"POST", {"control/session","sport/stand-up","sport/stand-down","sport/move","sport/stop","sport/damp","mode/select","mode/release"}},
    {"DELETE", {"control/session"}}
};
void fields(const Json& body, const std::set<std::string>& expected) {
    if (!body.is_object() || body.size() != expected.size()) throw Failure(400, "INVALID_ARGUMENT");
    for (const auto& key : expected) if (!body.contains(key)) throw Failure(400, "INVALID_ARGUMENT");
}

std::string uuid(const Json& value) {
    if (!value.is_string()) throw Failure(400, "INVALID_REQUEST_ID");
    std::string id = value;
    if (id.rfind("urn:uuid:", 0) == 0) id.erase(0,9);
    if (id.size() >= 2 && id.front()=='{' && id.back()=='}') id=id.substr(1,id.size()-2);
    id.erase(std::remove(id.begin(),id.end(),'-'),id.end());
    if (id.size()!=32 || id.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)
        throw Failure(400, "INVALID_REQUEST_ID");
    std::transform(id.begin(),id.end(),id.begin(),[](unsigned char c){return std::tolower(c);});
    for (int pos : {20,16,12,8}) id.insert(pos,"-");
    return id;
}

Json age(int64_t now, int64_t received) {
    return received ? Json(std::max<int64_t>(0,now-received)) : Json(nullptr);
}

Json state_view(const d2::StateSnapshot& state, bool has_session, const Params& params,
                const Credential& app) {
    const auto now=d2::StateSnapshot::NowMs();
    const auto& motion=state.control;
    const auto& battery=state.battery;
    const auto& holder=motion.authorization.participant;
    const bool local=motion.sdk_blocked || motion.controller=="gamepad" || motion.controller=="joystick";
    const bool owned=!holder.empty() && holder==state.participant;
    const bool live=!motion.state.empty();
    const bool valid=battery.valid && battery.received_ms && now-battery.received_ms<=1000;
    Json result={
        {"motion", {{"valid",live},{"age_ms",age(now,motion.received_ms)},
                    {"mode",motion.mode>=0?Json(motion.mode):Json(nullptr)},
                    {"fsm_state",live?Json(motion.state):Json(nullptr)},
                    {"action_phase",motion.action_phase.empty()?Json(nullptr):Json(motion.action_phase)}}},
        {"control", {{"valid",true},{"age_ms",age(now,motion.received_ms)},{"session_ready",state.CanRequestStop()},
                     {"owner_type",local?"local":owned?"http":holder.empty()?"none":"dds"},
                     {"owned_by_this_session",has_session?Json(state.Authorized()):Json(nullptr)},
                     {"can_request_motion",has_session && !local && state.CanRequestControl()},
                     {"can_request_stop",app.permission=="control" && state.CanRequestStop()}}},
        {"battery", {{"valid",valid},{"age_ms",age(now,battery.received_ms)},
                     {"soc_percent",valid?Json(battery.percentage*100):Json(nullptr)},
                     {"voltage_v",valid?Json(battery.voltage):Json(nullptr)},
                     {"current_a",valid?Json(battery.current):Json(nullptr)}}},
        {"environment",state.validity.environment},
        {"profile_hash",state.description.profile_hash}
    };
    std::set<std::string> groups;
    for (const auto& param : params) {
        std::istringstream list(param.second);
        std::string group;
        while (std::getline(list,group,','))
            if (!group.empty()) groups.insert(group);
    }
    for (const auto& group : groups) {
        if (group!="joints" && group!="imu") throw Failure(400,"INVALID_ARGUMENT");
        const bool fresh=group=="joints"?state.JointFeedbackValid():state.ImuValid();
        auto& view=result[group];
        view={{"valid",fresh},{"age_ms",age(now,state.low_received_ms)}};
        if (group=="joints") {
            view["items"]=nullptr;
            if (!fresh) continue;
            auto items=Json::array();
            const auto& axes=state.description.joint_order;
            const auto& motors=state.low_state.motor_state();
            for (size_t i=0;i<std::min(axes.size(),motors.size());++i) {
                const auto& m=motors[i];
                items.push_back({{"name",axes[i]},{"slot",i},{"q_rad",m.q()},{"dq_rad_s",m.dq()},
                                 {"tau_est_nm",m.tau_est()},
                                 {"temperature_c",state.validity.temperature?Json(m.temperature()):Json(nullptr)}});
            }
            view["items"]=std::move(items);
        } else if (fresh) {
            const auto& imu=state.low_state.imu_state();
            view.update(Json{{"quaternion_wxyz",imu.quaternion()},{"gyro_rad_s",imu.gyroscope()},
                             {"accel_m_s2",state.validity.acceleration?Json(imu.accelerometer()):Json(nullptr)}});
        }
    }
    return result;
}
}

Api::Api(Json config, Board& board) : config_(std::move(config)), board_(board) {
    if (config_.at("device_id").get<std::string>().empty() || !config_.at("apps").is_object() ||
        config_.at("apps").empty()) throw std::runtime_error("device_id and apps required");
    for (const auto& app : config_["apps"]) {
        auto hash=app.at("token_sha256").get<std::string>();
        auto perm=app.at("permission");
        if ((perm!="control" && perm!="read") || hash.size()!=64 || hash.find_first_not_of("0123456789abcdef")!=std::string::npos)
            throw std::runtime_error("invalid app credential");
    }
}
Credential Api::authenticate(const std::string& header) const {
    if (header.rfind("Bearer ",0)==0) {
        const auto hash=principal(header.substr(7));
        for (const auto& [name,entry] : config_.at("apps").items())
            if (secure_equal(hash,entry.at("token_sha256"))) return {name,entry.at("permission")};
    }
    throw Failure(401,"UNAUTHENTICATED");
}

Response Api::handle(const std::string& method, const std::string& path, const Params& params,
                     const Json& body, const Credential& app, const std::string& token, int64_t arrival) {
    if (method!="GET" && app.permission!="control") throw Failure(403,"PERMISSION_DENIED");
    std::lock_guard<std::mutex> guard(mutex_);
    if (session_ && now_ns()-session_->last_seen>=session_timeout_ns) session_.reset();
    const auto state=board_.snapshot();
    auto current=session_ && session_->app==app.app ? &*session_ : nullptr;
    if (!token.empty()) {
        if (!current || !secure_equal(current->id,token)) throw Failure(409,"SESSION_INVALID");
        current->last_seen=now_ns();
    }
    for (const auto& param : params)
        if (path!="state" || param.first!="include") throw Failure(400,"INVALID_ARGUMENT");
    const auto& device=config_.at("device_id");
    if (method=="GET") {
        if (path.empty()) return {200,directory};
        if (path=="device") {
            const auto& desc=state.description;
            Json limits;
            const std::array<std::string,3> axes{"vx_mps","vy_mps","vyaw_radps"};
            for (size_t i=0;i<axes.size();++i) {
                double v=desc.command_max_velocity.at(i);
                limits[axes[i]]={{"min",-v},{"max",v}};
            }
            return {200,{{"device_id",device},{"model",desc.model},{"api_version","1"},{"boot_id",boot_},{"sdk_version",kinatric::kSdkVersion},{"move_limits",limits}}};
        }
        if (path=="state") {
            auto result=state_view(state,!token.empty(),params,app);
            result["device_id"]=device; result["boot_id"]=boot_;
            return {200,result};
        }
        if (queries.count(path)) return {200,board_.query(path)};
        if (path=="control/session" && !token.empty())
            return {200,{{"session_id",token},{"last_seq",current->seq},{"active",true},
                         {"owns_control",state.Authorized()}}};
        if (path.rfind("operations/",0)==0) {
            auto it=records_.find({app.app,uuid(path.substr(11))});
            if (it!=records_.end() && now_ns()-it->second.time<60000000000LL) return {200,it->second.result};
        }
    } else if (path=="control/session" && method=="POST") {
        fields(body,{"device_id","request_id"});
        auto rid=uuid(body.at("request_id"));
        if (body.at("device_id")!=device) throw Failure(409,"DEVICE_MISMATCH");
        if (current && current->request!=rid) throw Failure(409,"CLOSE_EXISTING_SESSION");
        if (session_ && !current) throw Failure(409,"CONTROL_OCCUPIED");
        if (!current) {
            session_=Session{app.app,session_id(),rid,now_ns()};
            current=&*session_;
        } else {
            current->last_seen=now_ns();
        }
        return {201,{{"device_id",device},{"boot_id",boot_},{"session_id",current->id},{"next_seq",current->seq+1}}};
    } else if (path=="control/session" && method=="DELETE" && !token.empty()) {
        if (state.Authorized() && state.CanRequestStop()) board_.command("sport/stop",Json::object());
        session_.reset();
        return {204,nullptr};
    } else if (method=="POST" && actions.count(path)) {
        return action(path,body,app.app,token.empty()?nullptr:current,state,arrival);
    }
    throw Failure(404,"NOT_FOUND");
}

Response Api::action(const std::string& path, const Json& body, const std::string& app,
                     Session* session, const d2::StateSnapshot& state, int64_t arrival) {
    if (!session && path!="sport/stop" && path!="sport/damp") throw Failure(409,"SESSION_REQUIRED");
    std::set<std::string> expected{"request_id"};
    if (session) expected.insert("seq");
    if (path=="sport/move") expected.insert({"vx","vy","vyaw"});
    if (path=="mode/select") expected.insert("name");
    fields(body,expected);
    auto rid=uuid(body.at("request_id"));
    Json seq=body.value("seq",Json(nullptr)), args=Json::object();
    if (session && (!seq.is_number_integer() || seq<1 || seq>9007199254740991LL)) throw Failure(400,"INVALID_SEQUENCE");
    if (path=="sport/move") {
        const std::array<std::string,3> keys{"vx","vy","vyaw"};
        for (size_t i=0;i<keys.size();++i) {
            const auto& value=body.at(keys[i]);
            double limit=state.description.command_max_velocity.at(i);
            if (!value.is_number() || value < -limit || value > limit) throw Failure(400,"VELOCITY_OUT_OF_RANGE");
            args[keys[i]]=value;
        }
    } else if (path=="mode/select") {
        if (body.at("name")!="normal") throw Failure(400,"INVALID_MODE");
        args["name"]="normal";
    }
    auto now=now_ns();
    while (!record_order_.empty() && now-records_.at(record_order_.front()).time>=60000000000LL) {
        records_.erase(record_order_.front());
        record_order_.pop_front();
    }
    auto key=std::make_pair(app,rid);
    Json signature=Json::array({path,session?session->id:"",seq,args});
    auto earlier=records_.find(key);
    if (earlier!=records_.end()) {
        const auto& record=earlier->second;
        if (record.signature!=signature) throw Failure(409,"REQUEST_ID_CONFLICT");
        if (record.error) throw *record.error;
        return {202,record.result};
    }
    if (session) {
        if (seq<=session->seq) throw Failure(409,"STALE_SEQUENCE");
        session->seq=seq;
    }
    Json result={{"request_id",rid},{"action",path},{"seq",seq}};
    try {
        if (now_ns()-arrival >= command_max_age_ns) throw Failure(503,"BOARD_NOT_READY_OR_EXPIRED");
        board_.command(path,args);
    } catch (const Failure& e) {
        result.update(Json{{"status",e.status==504?"unknown":"rejected"},{"reason",e.what()},{"board_code",e.board_code}});
        records_.emplace(key,Record{now,signature,result,e});
        record_order_.push_back(key);
        throw;
    }
    result.update(Json{{"status","accepted"},{"board_code",0}});
    records_.emplace(key,Record{now,signature,result,std::nullopt});
    record_order_.push_back(key);
    return {202,result};
}
