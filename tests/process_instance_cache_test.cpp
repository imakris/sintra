// Copyright (c) 2026, Ioannis Makris
// Licensed under the BSD 2-Clause License, see LICENSE.md file for details.

// Each scenario starts in a fresh executable. Race the first callers before
// looking at the cache, then check both sides of an inherited lock guard.
#include "isolated_test_support.h"

#include <sintra/detail/ipc/spinlock.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#ifndef _WIN32
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#endif

#ifdef SINTRA_TEST_WRAP_GETPID
static thread_local unsigned pid_calls = 0;
extern "C" pid_t __real_getpid();
extern "C" pid_t __wrap_getpid()
{
    ++pid_calls;
    return __real_getpid();
}
#endif

#ifdef SINTRA_TEST_WRAP_MADVISE
// Models QEMU user mode, which reports success for advice it ignores.
static bool ignore_advice = false;
extern "C" int __real_madvise(void*, size_t, int);
extern "C" int __wrap_madvise(void* address, size_t size, int advice)
{
    return ignore_advice ? 0 : __real_madvise(address, size, advice);
}
#endif

namespace {

namespace detail = sintra::detail;
using sintra::spinlock;
using sintra::test::isolated::case_t;
using sintra::test::isolated::require;

constexpr case_t cases[] = {
    {"instance_native", "", "native"},
#ifndef _WIN32
    {"instance_fallback", "", "fallback"},
#endif
#ifdef SINTRA_TEST_WRAP_MADVISE
    {"instance_ignored_advice", "", "ignored_advice"},
#endif
};

uint64_t concurrent_first_use()
{
    std::array<uint64_t, 8> owners{};
    std::array<std::thread, 8> workers;
    std::atomic<unsigned> ready{0};
    for (size_t i = 0; i < workers.size(); ++i) {
        workers[i] = std::thread([&, i] {
            ++ready;
            while (ready.load() != workers.size()) {
                std::this_thread::yield();
            }
            spinlock lock;
            spinlock::locker guard(lock);
            owners[i] = lock.test_owner();
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    const auto self = detail::current_process_instance();
    require(detail::process_instance_pid(self) == sintra::get_current_pid(), "wrong PID");
    for (auto owner : owners) {
        require(owner == self, "first callers published different process instances");
    }
    return self;
}

#ifndef _WIN32
int wait_child(pid_t child)
{
    int status = 0;
    pid_t waited;
    do {
        waited = ::waitpid(child, &status, 0);
    } while (waited == -1 && errno == EINTR);
    return waited == child && WIFEXITED(status) ? WEXITSTATUS(status) : 127;
}

using Fork = pid_t (*)();

// Before and after drawing its own instance, a child must leave the
// parent's locks alone. Repeat with a populated cache in the next generation.
int check_generation(Fork create_child, bool inherits_word, unsigned depth)
{
    struct Shared { spinlock first, second; };
    void* memory = ::mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE,
        MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED) {
        return 1;
    }
    auto& pair = *::new (memory) Shared{};
    std::optional<spinlock::locker> early(std::in_place, pair.first);
    std::optional<spinlock::locker> late(std::in_place, pair.second);
    const auto parent = pair.first.test_owner();
    const pid_t child = create_child();
    if (child == 0) {
        const auto initial = inherits_word ? parent : 0;
        early.reset();
        if (detail::cached_process_instance().load() != initial) {
            ::_exit(2);
        }
        spinlock fresh;
        {
            spinlock::locker guard(fresh);
            if (detail::process_instance_pid(fresh.test_owner()) != uint32_t(::getpid())) {
                ::_exit(3);
            }
        }
        late.reset();
        if (fresh.test_owner() != 0) {
            ::_exit(4);
        }
        ::_exit(depth > 1 ? check_generation(create_child, inherits_word, depth - 1) : 0);
    }
    int result = child < 0 ? 5 : wait_child(child);
    if (pair.first.test_owner() != parent || pair.second.test_owner() != parent ||
        pair.first.test_generation() != 1 || pair.second.test_generation() != 1) {
        result = 6;
    }
    early.reset();
    late.reset();
    if (pair.first.test_owner() || pair.second.test_owner() ||
        pair.first.test_generation() != 2 || pair.second.test_generation() != 2) {
        result = 7;
    }
    pair.~Shared();
    ::munmap(memory, sizeof(Shared));
    return result;
}
#endif

int run_case(const std::string&, const case_t& test, const char*)
{
    const std::string_view action(test.action);
    const bool fallback = action != "native";
#ifndef _WIN32
    detail::test_hooks::s_fail_instance_page_setup = action == "fallback";
#endif
#ifdef SINTRA_TEST_WRAP_MADVISE
    ignore_advice = action == "ignored_advice";
#endif
    const auto self = concurrent_first_use();
    const bool checked = &detail::cached_process_instance() == &detail::s_pid_checked_instance;
    require(!fallback || checked, "unusable page selected instead of PID checks");
#if (defined(__linux__) && defined(MADV_WIPEONFORK)) || \
    (defined(__FreeBSD__) && defined(INHERIT_ZERO))
    if (!fallback && checked) {
        // Probe independently so a broken production helper cannot turn the
        // entire native scenario into an unnoticed second fallback run.
        const auto size = sintra::system_page_size();
        void* page = ::mmap(nullptr, size, PROT_READ | PROT_WRITE,
            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        require(page != MAP_FAILED, "cannot probe native page support");
#ifdef __linux__
        const bool available = ::madvise(page, size, -1) != 0 &&
            ::madvise(page, size, MADV_WIPEONFORK) == 0;
#else
        const bool available = ::minherit(page, size, INHERIT_ZERO) == 0;
#endif
        ::munmap(page, size);
        require(!available, "available process instance page was not selected");
    }
#else
    require(checked, "unexpected instance page on this platform");
#endif

    spinlock lock;
#ifdef SINTRA_TEST_WRAP_GETPID
    pid_calls = 0;
#endif
    for (int i = 0; i < 1000; ++i) {
        spinlock::locker guard(lock);
    }
#ifdef SINTRA_TEST_WRAP_GETPID
    const auto calls = pid_calls;
    std::printf("1000 warm holds: %u getpid calls\n", calls);
    require(calls == (checked ? 2000u : 0u), "wrong warm getpid count");
#endif
    require(!lock.test_owner() && lock.test_generation() == 2000, "missing guard release");
    lock.test_install_owner(self ^ 1, 1);
    {
        spinlock::locker guard(lock);
        require(lock.test_owner() == self, "recovery published another token");
    }
    require(!lock.test_owner(), "recovered lock was not released");
#ifndef _WIN32
    require(check_generation(::fork, false, 2) == 0, "fork guard or cache mismatch");
#if defined(__linux__)
    const auto raw = []() -> pid_t {
        return static_cast<pid_t>(::syscall(SYS_clone, SIGCHLD, nullptr, nullptr, nullptr, 0));
    };
    require(check_generation(raw, checked, 2) == 0, "raw clone guard or cache mismatch");
#endif
#if defined(__GLIBC__) && defined(__USE_GNU)
#if __GLIBC_PREREQ(2, 34)
    require(check_generation(::_Fork, checked, 2) == 0, "_Fork guard or cache mismatch");
#endif
#endif
#endif
    return 0;
}

} // namespace

int main(int argc, char* argv[])
{
    return sintra::test::isolated::run_cases(argc, argv, cases, run_case).value_or(0);
}
