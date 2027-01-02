#include "runtime/actor_api_v1.hpp"
#include <array>
#include <cassert>
#include <iostream>
#include <stdexcept>
#include <string_view>

using Api = oresforge::runtime::ActorApiV1;
using Error = Api::Error;
using namespace std::chrono_literals;
static Api::Clock::time_point current;
static std::size_t calls = 0;
static std::optional<Api::Ticket> stale;

static Api::Clock::time_point now() noexcept { return current; }

static std::int64_t receive(OresActorI64Heap*, std::uint64_t, std::uint64_t,
                            std::int64_t payload, oresforge::runtime::ActorFrameStack& frames) {
    frames.admit_bounded_callback(frames.current_turn());
    ++calls;
    current += 2ms;
    return Api::add(payload, 1);
}

static std::int64_t deadlines(Api& api) {
    const std::array<std::int64_t, 5> invalid{INT64_MIN, -1, 0, 2147483648LL, INT64_MAX};
    for (auto budget : invalid)
        assert(api.wait(api.ask(90, budget)).error == Error::timeout);
    assert(!calls);
    auto first = api.ask(6, 3);
    auto second = api.ask(10, 4);
    assert(api.wait(api.ask(31)).error == Error::full);
    assert(!calls);
    assert(api.wait(second).error == Error::timeout); // 2 ms waiting, 2 ms executing
    assert(api.wait(first).unwrap() == 7); // already committed before its deadline
    assert(calls == 2);
    assert(api.wait(api.ask(2, INT32_MAX)).unwrap() == 3);
    assert(api.wait(api.ask(3, 1)).error == Error::timeout);
    assert(calls == 4);
    stale = first;
    return 17;
}

static std::int64_t mail(Api& api) {
    assert(api.try_send_result(3).unwrap() == 0);
    assert(api.try_send_result(9).unwrap() == 1);
    assert(api.try_send_result(10).error == Error::full);
    try {
        api.wait(*stale);
        assert(false);
    } catch (const std::logic_error& error) {
        assert(std::string_view(error.what()) == "E_ACTOR_TICKET");
    }
    assert(calls == 4);
    api.stop();
    assert(api.try_send_result(1).error == Error::sealed);
    api.get_done();
    assert(calls == 6);
    assert(api.try_send_result(1).error == Error::terminated);
    return 18;
}

static std::int64_t failure(Api& api) {
    auto bad = api.ask(INT64_MAX);
    auto next = api.ask(3);
    assert(api.wait(next).error == Error::terminated);
    assert(api.wait(bad).error == Error::terminated);
    assert(api.try_send_result(5).error == Error::terminated);
    assert(calls == 7); // panic wiped the queued message
    return 19;
}

static std::int64_t quota(Api& api) {
    for (std::size_t i = 0; i < Api::max_operations; ++i)
        assert(api.wait(api.ask(8)).unwrap() == 9);
    assert(api.try_send_result(7).error == Error::quota);
    return 20;
}

int main() {
    assert(Api::execute(2, receive, deadlines, now) == 17);
    assert(Api::execute(2, receive, mail, now) == 18);
    assert(Api::execute(2, receive, failure, now) == 19);
    assert(Api::execute(1, receive, quota, now) == 20);
    assert(calls == 7 + Api::max_operations);
    assert(Api::execute(1, receive, [](Api& api) -> std::int64_t {
        return api.try_send_result(77).unwrap();
    }) == 0);
    assert(calls == 8 + Api::max_operations);
    try {
        Api::execute(1, nullptr, quota);
        assert(false);
    } catch (const std::invalid_argument&) {
        // execute() also checks the gate after startup failure.
    }
    std::cout << "PASS Forge deadline, correlation, admission, retirement, panic and quota\n";
}
