// Copyright (c) 2026, Ioannis Makris
// Licensed under the BSD 2-Clause License, see LICENSE.md file for details.

// Built as a shared library with hidden visibility, so it holds a separate
// copy of Sintra's inline state from the executable that loads it.
#include <sintra/detail/ipc/spinlock.h>

extern "C"
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
const void* release_in_peer(sintra::spinlock::locker* guard)
{
    guard->~locker();
    return &sintra::detail::cached_process_instance();
}
