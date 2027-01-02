#pragma once
#include "runtime/arena/ActorOwnedI64Heap.h"
#include "runtime/actor_frames.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace oresforge::runtime {
struct ScalarActorIdentity;
class ScalarActor;
class ScalarActorRef {
    std::shared_ptr<const ScalarActorIdentity> identity_;
    explicit ScalarActorRef(std::shared_ptr<const ScalarActorIdentity> identity)
        : identity_(std::move(identity)) {}
    friend class ScalarActor;
};

// Host runtime for the fixed-i64 compiler actor ABI. The caller schedules
// run_one on its own pool; this class creates no threads or interpreter.
// Every instance owns a separate bounded heap and preallocated FIFO.
// Callbacks must not leak loans/heap pointers or outlive this object.
// As with Mailbox, destruction requires all external callers to be fenced.
class ScalarActor {
public:
    using Initializer = void (*)(OresActorI64Heap*, std::uint64_t, std::uint64_t);
    using Handler = std::int64_t (*)(OresActorI64Heap*, std::uint64_t, std::uint64_t, std::int64_t);
    // Compiler-generated stage-0 actor callbacks receive the already-admitted
    // logical frame arena explicitly. This is a trusted native host ABI, never
    // a guest-visible raw pointer or transferable actor authority.
    using FramedInitializer = void (*)(OresActorI64Heap*, std::uint64_t,
                                      std::uint64_t, ActorFrameStack&);
    using FramedHandler = std::int64_t (*)(OresActorI64Heap*, std::uint64_t,
                                          std::uint64_t, std::int64_t, ActorFrameStack&);
    using StartupInitializer = void (*)(OresActorI64Heap*, std::uint64_t, std::uint64_t,
                                        ActorFrameStack&, const std::vector<std::int64_t>&);
    ScalarActor(std::uint64_t id, std::size_t fields, std::size_t mailbox_capacity,
                StartupInitializer, FramedHandler, const std::vector<std::int64_t>& inputs);
    enum class Send { Accepted, Full, Closed, Foreign };
    enum class Turn { Initialized, Executed, Empty, Busy, Stopped };
    struct Result { Turn status; std::int64_t value = 0; };

    ScalarActor(std::uint64_t id, std::size_t fields, std::size_t mailbox_capacity,
                Initializer, Handler);
    ScalarActor(std::uint64_t id, std::size_t fields, std::size_t mailbox_capacity,
                FramedInitializer, FramedHandler,
                std::uint64_t fuel = CooperationBudget::kMaxFuel);
    ~ScalarActor() noexcept;
    ScalarActor(const ScalarActor&) = delete;
    ScalarActor& operator=(const ScalarActor&) = delete;
    ScalarActorRef ref() const;
    Send try_send(const ScalarActorRef&, std::int64_t);
    Result run_one();
    // Trusted host bridge only: frame data access still requires an admitted
    // same-carrier turn token. No guest raw stack pointer is exposed.
    ActorFrameStack& frame_stack() noexcept { return *frames_; }
    // Close ingress, then allow run_one to drain previously accepted data.
    void stop();
    bool done() const;
    std::size_t queued() const;
private:
    ScalarActor(std::uint64_t id, std::size_t fields, std::size_t mailbox_capacity,
                Initializer, Handler, FramedInitializer, FramedHandler, std::uint64_t fuel,
                StartupInitializer = nullptr, const std::vector<std::int64_t>* = nullptr);
    const std::uint64_t id_;
    std::shared_ptr<const ScalarActorIdentity> identity_;
    std::vector<std::int64_t> ring_;
    OresActorI64Heap* heap_ = nullptr;
    std::unique_ptr<ActorFrameStack> frames_;
    StartupInitializer startup_ = nullptr;
    std::vector<std::int64_t> inputs_;
    void release_inputs() noexcept;
    Initializer initializer_;
    Handler handler_;
    FramedInitializer framed_initializer_ = nullptr;
    FramedHandler framed_handler_ = nullptr;
    mutable std::mutex mutex_;
    std::size_t head_ = 0, count_ = 0;
    bool active_ = false, stopped_ = false, initialized_ = false;
    friend class SupervisedScalar;
    void wipe_queue() noexcept;
};

// Single-carrier host policy. Each replacement gets a new authority, heap,
// frame stack and empty mailbox. A failing DATA turn still throws to its caller.
// The trusted initializer defines exactly 'fields' fixed mutable i64 slots.
// Only committed values cross the boundary, never heap or loan identities.
class SupervisedScalar {
public:
    SupervisedScalar(std::uint64_t id, std::size_t fields, ScalarActor::StartupInitializer,
                     ScalarActor::FramedHandler, const std::vector<std::int64_t>&, unsigned limit);
    ~SupervisedScalar() noexcept;
    std::int64_t deliver(std::int64_t);
    std::size_t retained_bytes() const noexcept { return (snapshot_.size() + committed_.size()) * sizeof(std::int64_t); }
    bool ready() const noexcept { return child_ != nullptr; }
private:
    void transfer(ScalarActor& actor, bool restore);
    void replace(bool restore);
    void release() noexcept;
    std::uint64_t id_;
    std::size_t fields_;
    ScalarActor::StartupInitializer init_;
    ScalarActor::FramedHandler handler_;
    unsigned remaining_;
    std::vector<std::int64_t> snapshot_, committed_;
    std::unique_ptr<ScalarActor> child_;
};
} // namespace oresforge::runtime
