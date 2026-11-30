#include "kinatric_httpd/api.hpp"
#include <httplib.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>

namespace fs = std::filesystem;
namespace {
const std::map<std::string,std::string> mime_types{
    {"/index.html","text/html; charset=utf-8"},{"/api.html","text/html; charset=utf-8"},
    {"/css/controller.css","text/css; charset=utf-8"},{"/css/docs.css","text/css; charset=utf-8"},
    {"/js/gamepad.js","text/javascript; charset=utf-8"},{"/js/controller.js","text/javascript; charset=utf-8"},
    {"/js/rest.js","text/javascript; charset=utf-8"},{"/img/menu.svg","image/svg+xml"}
};
std::unique_ptr<httplib::Server> make_server(const Json& config) {
    const bool has_cert = config.contains("cert");
    const bool has_key = config.contains("key");
    if (has_cert != has_key) throw std::runtime_error("Configure both cert and key for HTTPS, or omit both for HTTP");
    if (!has_cert) return std::make_unique<httplib::Server>();
    const auto cert = config.at("cert").get<std::string>();
    const auto key = config.at("key").get<std::string>();
    if (cert.empty() || key.empty()) throw std::runtime_error("cert and key must be non-empty paths");
    auto server = std::make_unique<httplib::SSLServer>(cert.c_str(), key.c_str());
    if (!server->is_valid()) throw std::runtime_error("Cannot load TLS certificate or key");
    return server;
}
std::string read_file(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    if (!in) throw std::runtime_error("Cannot open "+path.string());
    std::ostringstream contents;
    contents << in.rdbuf();
    return contents.str();
}
void json_reply(httplib::Response& res, int status, const Json& body) {
    res.status=status;
    res.set_header("Cache-Control","no-store");
    if (status!=204) res.set_content(body.dump(),"application/json");
}

void dispatch(Api& api, const httplib::Request& req, httplib::Response& res, int64_t arrival) {
    Json rid=nullptr;
    try {
        if (req.path!="/api/v1" && req.path.rfind("/api/v1/",0)!=0) throw Failure(404,"NOT_FOUND");
        auto app=api.authenticate(req.get_header_value("Authorization"));
        Json body=Json::object();
        if (req.method=="POST") {
            auto type=req.get_header_value("Content-Type");
            if (type.substr(0,type.find(';'))!="application/json") throw Failure(415,"UNSUPPORTED_MEDIA_TYPE");
            if (req.body.empty() || req.body.size()>8192) throw Failure(400,"INVALID_LENGTH");
            body=Json::parse(req.body,nullptr,false);
            if (!body.is_object()) throw Failure(400,"INVALID_ARGUMENT");
            rid=body.value("request_id",Json(nullptr));
        }
        auto path=req.path.substr(7);
        auto first=path.find_first_not_of('/');
        path=first==std::string::npos?"":path.substr(first,path.find_last_not_of('/')-first+1);
        Params params(req.params.begin(),req.params.end());
        auto [status,data]=api.handle(req.method,path,params,body,app,req.get_header_value("X-Control-Session"),arrival);
        json_reply(res,status,{{"data",data}});
    } catch (const Failure& e) {
        json_reply(res,e.status,{{"error",{{"code",e.what()},{"board_code",e.board_code},{"request_id",rid}}}});
    } catch (const std::exception& e) {
        std::cerr << "Gateway error: " << e.what() << '\n';
        json_reply(res,503,{{"error",{{"code","GATEWAY_OFFLINE"}}}});
    }
}
}

int main(int argc, char** argv) {
    try {
        fs::path config;
        fs::path web;
        for (int i=1;i<argc;++i) {
            std::string arg=argv[i];
            if (arg=="--config" && i+1<argc) config=argv[++i];
            else if (arg=="--web-root" && i+1<argc) web=argv[++i];
            else throw std::runtime_error("Usage: kinatric_httpd --config FILE [--web-root DIRECTORY]");
        }
        if (config.empty()) throw std::runtime_error("--config is required");
        auto cfg=Json::parse(read_file(config));
        auto listener=make_server(cfg);
        auto& server=*listener;
        if (web.empty()) {
#ifdef _WIN32
            web=fs::path(argv[0]).parent_path().parent_path()/"web";
#else
            web=fs::canonical("/proc/self/exe").parent_path().parent_path()/"web";
#endif
        }
        Board board(cfg.at("dds"));
        Api api(cfg,board);
        const auto default_token_hash=principal("123");
        const auto& apps=cfg.at("apps");
        const bool default_token_enabled=std::any_of(apps.begin(),apps.end(),[&](const auto& app) {
            return app.at("permission")=="control" && app.at("token_sha256")==default_token_hash;
        });
        server.set_read_timeout(3,0);
        server.set_write_timeout(3,0);
        server.set_payload_max_length(8192);
        for (const auto& [path,mime] : mime_types) {
            auto content=read_file(web/path.substr(1));
            if (path=="/index.html") {
                const std::string marker="{{default_control_token}}";
                const auto position=content.find(marker);
                if (position!=std::string::npos) content.replace(position,marker.size(),default_token_enabled?"123":"");
            }
            auto page=[content=std::move(content),mime](const auto&,auto& res) {
                res.set_header("Cache-Control","no-cache");
                res.set_header("X-Content-Type-Options","nosniff");
                res.set_header("Content-Security-Policy",
                               "default-src 'self'; frame-ancestors 'none'; object-src 'none'; base-uri 'none'; form-action 'none'");
                res.set_content(content,mime);
            };
            server.Get(path,page);
            if (path=="/index.html") server.Get("/",page);
        }
        // Capture arrival on the HTTP worker before reading the body or waiting for a DDS call.
        static thread_local int64_t arrival;
        server.set_pre_routing_handler([](const auto&,auto&) {
            arrival=now_ns();
            return httplib::Server::HandlerResponse::Unhandled;
        });
        auto handler=[&](const httplib::Request& req,httplib::Response& res){ dispatch(api,req,res,arrival); };
        server.Get("/.*",handler); server.Post("/.*",handler); server.Delete("/.*",handler);

        const auto host=cfg.at("bind").get<std::string>();
        int port=cfg.value("port",8443);
        if (port<0 || port>65535) throw std::runtime_error("port must be between 0 and 65535");
        const std::string scheme=cfg.contains("cert") ? "https" : "http";
        const auto url_host=host.find(':')==std::string::npos ? host : "["+host+"]";
        const auto origin=scheme+"://"+url_host+":";
        if (port==0) {
            port=server.bind_to_any_port(host);
            if (port<0) throw std::runtime_error("Failed to listen on "+origin+"0");
        } else if (!server.bind_to_port(host,port)) {
            throw std::runtime_error("Failed to listen on "+origin+std::to_string(port));
        }
        const auto url=origin+std::to_string(port);
        std::cout << "WebServer listening on " << url << "/\n"
                  << "API docs: " << url << "/api.html" << std::endl;
        if (!server.listen_after_bind()) throw std::runtime_error("Listen loop failed at "+url);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
