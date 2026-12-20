// Copyright (c) 2026, Ioannis Makris
// Licensed under the BSD 2-Clause License, see LICENSE.md file for details.

// A spinlock guard unlocks only in the process that acquired it, whichever
// copy of Sintra destroys it. The peer library links its own copy with
// hidden visibility. On Linux, --pid-reuse gives a descendant the PID of a
// holder that has exited; it needs a private PID namespace and permission
// for clone3 set_tid.
#include <sintra/detail/ipc/spinlock.h>

#include <cerrno>
#include <cstdio>
#include <new>
#include <optional>
#include <string_view>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif
#if defined(__linux__)
#include <linux/sched.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#endif

using sintra::spinlock;
namespace detail = sintra::detail;

// Destroys the guard through the peer's copy and returns that copy's storage.
extern "C" const void* release_in_peer(spinlock::locker* guard);

namespace {

#ifndef _WIN32
int wait_child(pid_t pid)
{
    int status = 0;
    pid_t waited;
    do {
        waited = ::waitpid(pid, &status, 0);
    } while (waited == -1 && errno == EINTR);
    return waited > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : 127;
}
#endif

int cross_copy_release()
{
    spinlock lock;
    alignas(spinlock::locker) unsigned char storage[sizeof(spinlock::locker)];
    auto* guard = ::new (storage) spinlock::locker(lock);
#ifndef _WIN32
    // A fork child must not unlock the parent's hold through either copy.
    const auto owner = lock.test_owner();
    const pid_t child = ::fork();
    if (child == 0) {
        release_in_peer(guard);
        ::_exit(lock.test_owner() == owner && lock.test_generation() == 1 ? 0 : 1);
    }
    if (child < 0) {
        std::perror("fork");
        return 2;
    }
    if (wait_child(child) != 0) {
        std::puts("fork child unlocked the inherited guard through the peer copy");
        return 1;
    }
#endif
    if (release_in_peer(guard) == &detail::cached_process_instance()) {
        std::puts("fixture error: both copies share identity storage");
        return 2;
    }
    if (lock.test_owner() != 0 || lock.test_generation() != 2) {
        std::puts("release through the peer copy left the lock held");
        return 1;
    }
    std::puts("PASS release through the peer copy");
    return 0;
}

#if defined(__linux__) && defined(SYS_clone3) && defined(CLONE_ARGS_SIZE_VER1)
struct Locks
{
    spinlock early;
    spinlock late;
};

bool uses_pid_checks()
{
    return &detail::cached_process_instance() == &detail::s_pid_checked_instance;
}

// The holder exits after creating a child. Once PID 1 has recovered both
// locks, that child gives the holder's PID to a descendant, which destroys
// the inherited guards before and after its own first acquisition.
[[noreturn]] void hold_and_exit(Locks& locks, int go, bool fallback, bool raw)
{
    const pid_t holder = ::getpid();
    std::optional<spinlock::locker> early(std::in_place, locks.early);
    std::optional<spinlock::locker> late(std::in_place, locks.late);
    if (uses_pid_checks() != fallback) {
        std::fputs(fallback ? "holder did not select PID checks\n" : "holder did not select a page\n",
            stderr);
        ::_exit(10);
    }
    const long child = raw
        ? ::syscall(SYS_clone, SIGCHLD, nullptr, nullptr, nullptr, 0)
        : ::fork();
    if (child != 0) {
        ::_exit(child < 0 ? 11 : 0);
    }
    char signal;
    if (::read(go, &signal, 1) != 1) {
        ::_exit(12);
    }
    clone_args args{};
    args.set_tid = reinterpret_cast<uintptr_t>(&holder);
    args.set_tid_size = 1;
    args.exit_signal = SIGCHLD;
    const long descendant = ::syscall(SYS_clone3, &args, sizeof(args));
    if (descendant < 0) {
        std::perror("clone3 set_tid");
        ::_exit(13);
    }
    if (descendant > 0) {
        ::_exit(wait_child(static_cast<pid_t>(descendant)));
    }
    if (::getpid() != holder) {
        ::_exit(14);
    }
    early.reset();
    spinlock other;
    spinlock::locker fresh(other);
    late.reset();
    ::_exit(0);
}

int pid_reuse(bool fallback, bool raw)
{
    if (::getpid() != 1) {
        std::puts("--pid-reuse needs a private PID namespace");
        return 2;
    }
    void* memory = ::mmap(nullptr, sizeof(Locks), PROT_READ | PROT_WRITE,
        MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    int go[2];
    if (memory == MAP_FAILED || ::pipe(go) != 0) {
        std::perror("fixture setup");
        return 2;
    }
    auto& locks = *::new (memory) Locks{};
    const pid_t holder = ::fork();
    if (holder == 0) {
        ::close(go[1]);
        hold_and_exit(locks, go[0], fallback, raw);
    }
    ::close(go[0]);
    if (holder < 0 || wait_child(holder) != 0 ||
        detail::process_instance_pid(locks.early.test_owner()) != uint32_t(holder) ||
        locks.late.test_owner() != locks.early.test_owner())
    {
        std::puts("holder failed or did not exit with both locks held");
        return 2;
    }
    spinlock::locker early(locks.early);
    spinlock::locker late(locks.late);
    const auto self = detail::current_process_instance();
    const auto early_generation = locks.early.test_generation();
    const auto late_generation = locks.late.test_generation();
    if (::write(go[1], "!", 1) != 1) {
        std::perror("release descendant");
        return 2;
    }
    // PID 1 adopts the holder's orphaned child.
    if (const int status = wait_child(-1)) {
        std::printf("descendant fixture failed with status %d\n", status);
        return 2;
    }
    const bool kept_early = locks.early.test_owner() == self &&
        locks.early.test_generation() == early_generation;
    const bool kept_late = locks.late.test_owner() == self &&
        locks.late.test_generation() == late_generation;
    std::printf("PID reuse (%s, %s child): before first use %s, after first use %s\n",
        fallback ? "fallback" : "page", raw ? "raw clone" : "fork", kept_early ? "preserved" : "UNLOCKED",
        kept_late ? "preserved" : "UNLOCKED");
    return kept_early && kept_late ? 0 : 1;
}
#endif

} // namespace

int main(int argc, char** argv)
{
    if (argc == 1) {
        return cross_copy_release();
    }
#if defined(__linux__) && defined(SYS_clone3) && defined(CLONE_ARGS_SIZE_VER1)
    const std::string_view mode = argc == 4 ? argv[1] : "";
    const std::string_view cache = argc == 4 ? argv[2] : "";
    const std::string_view child = argc == 4 ? argv[3] : "";
    if (mode == "--pid-reuse" && (cache == "page" || cache == "fallback") &&
        (child == "fork" || child == "raw"))
    {
        detail::test_hooks::s_fail_instance_page_setup = cache == "fallback";
        return pid_reuse(cache == "fallback", child == "raw");
    }
    std::puts("usage: sintra_spinlock_guard_test [--pid-reuse page|fallback fork|raw]");
#endif
    return 2;
}
