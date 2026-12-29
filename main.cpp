// C++17 adaptation of the asynchronous receive pattern in chriskohlhoff/asio,
// asio/src/examples/cpp11/echo/async_udp_echo_server.cpp
// Original example: Copyright (c) 2003-2024 Christopher M. Kohlhoff.
// Distributed under the Boost Software License, Version 1.0 (see README.md).
#include <asio.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>
#include <string_view>
#include <unordered_map>

using asio::ip::udp;
using Clock = std::chrono::steady_clock;
using Millis = std::chrono::milliseconds;
using Json = nlohmann::json;

struct Device {
    std::uint64_t seq;
    double altitude;
    Clock::time_point seen;
    bool online;
};

class Receiver {
    static constexpr std::size_t capacity = 64;
    std::unordered_map<std::string, Device> devices;
    udp::socket socket;
    udp::endpoint peer;
    asio::steady_timer timer;
    Millis timeout;
    std::array<char, 1025> buffer{};

    void expire(Clock::time_point now) {
        for (auto& [id, d] : devices) {
            if (d.online && now - d.seen >= timeout) {
                d.online = false;
                std::cout << "OFFLINE " << id << ' ' << d.seq << std::endl;
            }
        }
    }

    void schedule() {
        timer.expires_after(std::clamp(timeout / 4, Millis{1}, Millis{1000}));
        timer.async_wait([this](asio::error_code ec) {
            if (ec) return;
            expire(Clock::now());
            schedule();
        });
    }

    // 容量满时只淘汰最久未上报的离线设备。
    bool make_room() {
        if (devices.size() < capacity) return true;
        auto oldest = devices.end();
        for (auto it = devices.begin(); it != devices.end(); ++it) {
            if (!it->second.online &&
                (oldest == devices.end() || it->second.seen < oldest->second.seen))
                oldest = it;
        }
        if (oldest == devices.end()) return false;
        devices.erase(oldest);
        return true;
    }

    std::string_view handle(std::size_t size) {
        if (size > 1024 || std::find(buffer.begin(), buffer.begin() + size, '\0')
                               != buffer.begin() + size) return "INVALID";
        const auto msg = Json::parse(buffer.data(), buffer.data() + size, nullptr, false);
        if (!msg.is_object() || !msg.contains("id") || !msg["id"].is_string() ||
            !msg.contains("seq") || !msg["seq"].is_number_unsigned() ||
            !msg.contains("alt") || !msg["alt"].is_number()) return "INVALID";
        const auto id = msg["id"].get<std::string>();
        constexpr auto allowed = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_";
        if (id.empty() || id.size() > 32 || id.find_first_not_of(allowed) != std::string::npos)
            return "INVALID";
        const auto seq = msg["seq"].get<std::uint64_t>();
        const double alt = msg["alt"].get<double>();
        const auto now = Clock::now();
        // 新包可能先于定时器回调到达，先结算到期状态，避免漏报。
        expire(now);
        const auto it = devices.find(id);
        const char* event = "ONLINE";
        if (it != devices.end()) {
            const auto& prev = it->second;
            if (seq == prev.seq) return "DUPLICATE";
            if (seq < prev.seq) return "STALE";
            event = prev.online ? "UPDATE" : "RECOVERED";
        } else if (!make_room()) {
            return "FULL";
        }
        devices.insert_or_assign(id, Device{seq, alt, now, true});
        std::cout << event << ' ' << id << ' ' << seq << ' ' << alt << std::endl;
        return "OK";
    }

    void receive() {
        socket.async_receive_from(asio::buffer(buffer), peer,
            [this](asio::error_code ec, std::size_t n) {
                if (ec == asio::error::operation_aborted) return;
                if (!ec || ec == asio::error::message_size) {
                    // 回复仅引用生命周期覆盖整个进程的字符串字面量。
                    std::string_view reply = ec ? "INVALID" : handle(n);
                    socket.async_send_to(asio::buffer(reply.data(), reply.size()), peer,
                        [](asio::error_code, std::size_t) {});
                }
                receive();
            });
    }
public:
    Receiver(asio::io_context& io, unsigned short port, Millis limit)
        : socket(io, udp::endpoint(asio::ip::address_v4::loopback(), port)),
          timer(io), timeout(limit) {
        receive();
        schedule();
        std::cout << "READY " << socket.local_endpoint().port() << std::endl;
    }
};

bool parse_number(std::string_view s, unsigned& value) {
    const auto end = s.data() + s.size();
    const auto result = std::from_chars(s.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

int main(int argc, char** argv) try {
    unsigned port, timeout;
    if (argc != 3 || !parse_number(argv[1], port) || port > 65535 ||
        !parse_number(argv[2], timeout) || timeout == 0 || timeout > 86400000) {
        std::cerr << "Usage: telemetry <port: 0..65535> <timeout_ms: 1..86400000>\n";
        return 2;
    }
    asio::io_context io;
    Receiver server(io, static_cast<unsigned short>(port), Millis{timeout});
    io.run();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
