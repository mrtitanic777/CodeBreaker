// cb-unity: alone
// ui/serve.cpp -- `codebreaker serve`: the listening side of the service (see serve.hpp).
#include "ui/serve.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <format>
#include <mutex>
#include <nlohmann/json.hpp>
#include <random>
#include <thread>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/log.hpp"
#include "core/process.hpp"
#include "core/socket.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"
#include "ui/http_server.hpp"
#include "ui/mcp_server.hpp"

namespace cb::ui::serve {

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
namespace stdfs = std::filesystem;

// What a line of the service's log says, with the time as the UI client shows it ("2026-11-13 09:05:01 AM").
void say(const std::string& line) {
    std::time_t now = std::time(nullptr);
    const std::tm tm = sys::local_tm(now);
    char stamp[40];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %I:%M:%S %p", &tm);
    std::fprintf(stderr, "%s  %s\n", stamp, line.c_str());
    std::fflush(stderr);
}

void reply(net::Socket& c, int status, const Json& value) {
    const std::string body = json::dump(value, json::Style::PythonCompatible);
    const std::string head = std::format("HTTP/1.1 {} {}\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n", status, http::reason(status), body.size());
    const std::string all = head + body;
    c.send(all);
}

std::optional<net::Listener> listen_on(std::uint16_t port) { return net::Listener::listen("127.0.0.1", port, true); }

double epoch_seconds() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }

}  // namespace

CodeStamp code_stamp(const stdfs::path& program, const stdfs::path& settings_file) {
    const auto stamp = [](const stdfs::path& p) {
        std::error_code ec;
        const auto time = cb::fs::last_write_time(p, ec);
        return ec ? std::int64_t{0} : static_cast<std::int64_t>(time.time_since_epoch().count());
    };
    CodeStamp out;
    std::error_code ec;
    if (!program.empty()) {
        out.program_size = static_cast<std::uint64_t>(stdfs::file_size(program, ec));
        if (ec) out.program_size = 0;
        out.program_time = stamp(program);
    }
    out.settings_time = settings_file.empty() ? 0 : stamp(settings_file);
    return out;
}

std::uint16_t fixed_port(const stdfs::path& state, std::optional<std::int64_t> configured) {
    if (configured && *configured > 0 && *configured < 65536) return static_cast<std::uint16_t>(*configured);
    std::error_code ec;
    std::string where = fs::to_text(stdfs::absolute(state, ec));
    std::ranges::replace(where, '/', '\\');   // (the case-folded form of the folder, as the UI client computes it)
    where = text::lower(where);
    return static_cast<std::uint16_t>(20000 + crypto::crc32(cb::as_bytes(where)) % 20000);
}

// ---- the host ----------------------------------------------------------------------------------------------------------------------------

struct Host::Impl {
    service::Service& service;
    HostOptions options;
    std::optional<net::Listener> listener;
    std::uint16_t port = 0;
    const double started = epoch_seconds();
    const CodeStamp stamp;
    std::atomic<bool> stale{false}, done{false};

    std::mutex lock;   // busy, calls, last, why
    int busy = 0;
    std::int64_t calls = 0;
    Clock::time_point last = Clock::now();
    std::string why;

    std::mutex wake_lock;
    std::condition_variable wake;
    std::mutex handlers_lock;   // handlers, and the wait for them to be none
    std::condition_variable handlers_none;
    std::size_t handlers = 0;

    // A connection thread is counted from before it starts to after it has finished with this object. False: too many at once.
    bool enter_handler() {
        std::lock_guard hold(handlers_lock);
        if (handlers >= http::kMaxConnections) return false;
        ++handlers;
        return true;
    }
    void leave_handler() {
        std::lock_guard hold(handlers_lock);
        --handlers;
        handlers_none.notify_all();
    }

    Impl(service::Service& s, HostOptions o) : service(s), options(std::move(o)), stamp(code_stamp(options.program, options.settings_file)) {}

    Json ping_locked() {
        std::lock_guard hold(lock);
        const double idle_for = busy != 0 ? 0.0 : std::round(std::chrono::duration<double>(Clock::now() - last).count() * 10.0) / 10.0;
        return Json{{"pid", static_cast<std::int64_t>(fs::process_id())},
                    {"port", static_cast<std::int64_t>(port)},
                    {"root", fs::to_text(options.root)},
                    {"state", fs::to_text(options.state)},
                    {"started", started},
                    {"idle_minutes", options.idle_minutes},
                    {"idle_for", idle_for},
                    {"calls", calls},
                    {"busy", busy},
                    {"jobs", service.jobs().running()},
                    {"stale", stale.load()}};
    }

    void request_stop(std::string reason) {
        {
            std::lock_guard hold(lock);
            if (done.load()) return;
            why = std::move(reason);
            done = true;
        }
        std::lock_guard wake_hold(wake_lock);
        wake.notify_all();
    }

    Json answer(const Json& body) {
        {
            std::lock_guard hold(lock);
            ++busy;
            ++calls;
        }
        Json out = service.answer_call(body);
        std::lock_guard hold(lock);
        --busy;
        last = Clock::now();
        return out;
    }

    void handle(net::Socket& c) {
        try {
            http::Reader in(c);
            http::Request req;
            if (const int status = in.read_head(req); status != 0) {
                if (status > 0) reply(c, status, Json{{"error", status == 431 ? "the request is too large" : "not a request"}});
                return;
            }
            // The token is checked from the head, before a byte of the body is read or kept.
            const std::string& host_port = req.header("host");
            const std::string host = host_port.substr(0, host_port.find(':'));
            if ((host != "127.0.0.1" && host != "localhost") || !http::same_text(req.header("x-codebreaker-token"), options.secret)) {
                reply(c, 401, Json{{"error", "a token is needed"}});
                return;
            }
            if (const int status = in.read_body(req); status != 0) {
                if (status > 0) reply(c, status, Json{{"error", status == 413 ? "the request is too large" : "a Content-Length that is not a number"}});
                return;
            }
            if (req.method == "GET") {
                if (req.path == "/ping") reply(c, 200, ping_locked());
                else reply(c, 404, Json{{"error", "no " + req.path}});
                return;
            }
            Json body = Json::object();
            if (!req.body.empty()) {
                Json parsed;
                if (!json::try_parse(req.body, parsed)) {
                    reply(c, 400, Json{{"error", "the body is not JSON"}});
                    return;
                }
                if (parsed.is_object()) body = std::move(parsed);
            }
            if (req.path == "/call") {
                reply(c, 200, answer(body));
            } else if (req.path == "/stop") {
                reply(c, 200, Json{{"stopping", true}});
                request_stop("asked to stop");
            } else {
                reply(c, 404, Json{{"error", "no " + req.path}});
            }
        } catch (const std::exception& e) {   // isolation boundary: one connection's failure is not the service's
            say(std::string("a request failed: ") + e.what());
        }
    }

    // Every second: exit when idle past the time, or stale, with nothing running.
    void watch() {
        Clock::time_point checked{};
        const std::chrono::duration<double> idle_limit(options.idle_minutes * 60.0);
        while (!done.load()) {
            {   // (not held while a stop is asked for: that takes the same lock)
                std::unique_lock wake_hold(wake_lock);
                wake.wait_for(wake_hold, 1s, [&] { return done.load(); });
            }
            if (done.load()) break;
            const Clock::time_point now = Clock::now();
            if (now - checked >= 5s) {
                checked = now;
                if (!stale.load() && !options.program.empty() && code_stamp(options.program, options.settings_file) != stamp) {
                    stale = true;
                    say("the program or the settings changed: exiting once no job runs");
                }
            }
            if (service.jobs().running() > 0) {
                std::lock_guard hold(lock);
                last = now;   // (idle counts from the last job's end)
                continue;
            }
            std::chrono::duration<double> quiet{};
            {
                std::lock_guard hold(lock);
                if (busy != 0) continue;
                quiet = now - last;
            }
            if (stale.load()) request_stop("its code changed");
            else if (quiet >= idle_limit) request_stop(std::format("idle {} minutes", options.idle_minutes));
        }
    }
};

Host::Host(service::Service& service, HostOptions options) : impl_(std::make_unique<Impl>(service, std::move(options))) {}

Host::~Host() { close(); }

void Host::close() {
    impl_->listener.reset();
}

bool Host::bind(const std::function<bool()>& already_running) {
    Impl& I = *impl_;
    const auto take = [&](net::Listener&& s) {
        I.port = s.port();
        I.listener = std::move(s);
    };
    if (I.options.first_port != 0) {
        for (unsigned port = I.options.first_port; port < I.options.first_port + 20u && port < 65536u; ++port) {
            if (auto s = listen_on(static_cast<std::uint16_t>(port))) {
                take(std::move(*s));
                return true;
            }
            // (one starting beside us: give it time to say so)
            const Clock::time_point end = Clock::now() + (port == I.options.first_port ? 10s : 0s);
            for (;;) {
                if (already_running && already_running()) return false;
                if (Clock::now() >= end) break;
                std::this_thread::sleep_for(250ms);
            }
        }
    }
    // (all twenty refused: Windows keeps whole ranges of ports for itself -- Hyper-V's and WinNAT's excluded ranges, a hundred at a time -- and a
    // folder's port can fall inside one. Then any port the system gives: the clients find it in the record, not by working it out)
    if (auto s = listen_on(0)) {
        take(std::move(*s));
        return true;
    }
    throw IoError(stdfs::path(), static_cast<int>(sys::last_error()), "no port free to answer on");
}

std::uint16_t Host::port() const { return impl_->port; }

Json Host::ping() { return impl_->ping_locked(); }

void Host::stop(std::string why) { impl_->request_stop(std::move(why)); }

std::string Host::run() {
    Impl& I = *impl_;
    std::thread watcher([&I] { I.watch(); });
    while (!I.done.load()) {
        auto client = I.listener->accept(500ms);   // (the stop request is looked at twice a second)
        if (!client) continue;
        client->set_receive_timeout(http::kRequestTime);   // a client that says nothing is let go
        client->set_send_timeout(http::kRequestTime);
        if (!I.enter_handler()) continue;   // too many at once: this one is let go unanswered
        std::thread([&I, c = std::move(*client)]() mutable {
            I.handle(c);
            c.close();
            I.leave_handler();
        }).detach();
    }
    {
        std::lock_guard wake_hold(I.wake_lock);
        I.wake.notify_all();
    }
    watcher.join();
    {   // (the /stop that asked is answered first; the threads use this object, so none is left running when it returns)
        std::unique_lock hold_handlers(I.handlers_lock);
        I.handlers_none.wait(hold_handlers, [&] { return I.handlers == 0; });
    }
    std::lock_guard hold(I.lock);
    return I.why;
}

}  // namespace cb::ui::serve
