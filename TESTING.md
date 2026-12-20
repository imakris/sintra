# Sintra Testing Guide

This document describes how to build and run tests for the Sintra library.

## Table of Contents

- [Quick Start](#quick-start)
- [Test Selection: active_tests.txt](#test-selection-active_teststxt)
- [Building Tests](#building-tests)
- [Running Tests](#running-tests)
- [Common Workflows](#common-workflows)
- [Understanding Test Iterations](#understanding-test-iterations)
- [Manual Tests](#manual-tests)
- [Test Runner Options](#test-runner-options)
- [CI/CD Integration](#cicd-integration)

## Quick Start

```bash
# 1. Configure and build test binaries
cmake -S . -B build -DSINTRA_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release

# 2. Run tests
cd tests
python3 run_tests.py --build-dir ../build --config Release
```

## Test Selection: active_tests.txt

Sintra uses `tests/active_tests.txt` to control which built tests are run and how often.

### Format

Each non-comment line specifies a test and its iteration count:

```
test_name iterations
```

- `test_name`: Test path relative to `tests/` directory (without `.cpp` extension)
- `iterations`: Number of times to run the test (must be ≥ 1)
- Lines starting with `#` are treated as comments and ignored
- Empty lines are ignored
- Keep comments on separate lines; the Python runner does not accept inline comments

### Example

```
# Core functionality tests
dummy_test 1
ping_pong_test 50
basic_pub_sub 40

# Stress tests
barrier_stress_test 30
recovery_test 30

# Manual tests (commented out by default)
# manual/some_problematic_test 10
```

### How It Works

Build and run selection are separate:

**CMake (Build Phase)**
- Builds all available test binaries by default
- With `SINTRA_BUILD_ACTIVE_TESTS_ONLY=ON`, filters top-level test targets using
  its own, more permissive parser for `active_tests.txt`; reconfigure after edits
- Builds manual tests only when `SINTRA_BUILD_MANUAL_TESTS=ON`

**run_tests.py (Run Phase)**
- Reads `active_tests.txt` at startup
- Discovers built test binaries matching the selected tests
- Runs each test for the specified number of iterations

This split means:
- The Python runner's two-field roster syntax is the portable format for both phases
- Commented tests are not run
- Iteration counts are versioned with the code
- Easy to focus on specific tests during debugging

## Building Tests

### Standard Build

```bash
cmake -G "Ninja Multi-Config" -B build -DSINTRA_BUILD_TESTS=ON
cmake --build build --config Debug
cmake --build build --config Release
```

Tests are built once per CMake configuration:
- **Debug**: `-O0 -g` style flags for debugging
- **Release**: `-DNDEBUG` and release-mode flags for performance testing

### Run Only Specific Tests

Edit `tests/active_tests.txt` and comment out tests you don't need:

```bash
# Comment out all tests except the one you're working on
# barrier_complex_choreography_test 1
# barrier_flush_test 20
ping_pong_test 5
# ...rest commented out...
```

The runner will skip commented-out tests. The default CMake configuration still
builds all available test binaries; use an explicit `--target sintra_ping_pong_test`
when you only want to build that target.

### Build with Debug Symbols in Release Mode

```bash
cmake -S . -B build -DSINTRA_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release -DSINTRA_RELEASE_WITH_DEBUG_SYMBOLS=ON
cmake --build build --config Release
```

This enables debugging of optimized code.

## Running Tests

### Basic Usage

```bash
cd tests
python3 run_tests.py --build-dir ../build --config Release
```

### Run Debug Configuration

```bash
python3 run_tests.py --build-dir ../build --config Debug
```

### By-value receive compile contract

`receive_value_contract_test` compiles ordinary owning values and supported
fixed generated messages, including initialized fields and
`Resolvable_instance_id`. Its compile-time checks verify that both receive overloads reject generated
variable-field messages. Its optional negative cases instantiate real receive calls.
Compile that source without linking, defining `SINTRA_RECEIVE_REJECT_CASE`
to each value from 1 through 6. Each compilation must fail with
a diagnostic naming `Value_receive_supported_or_use_receive_owned`.
A compiler or include setup failure is not a passing negative result. Use the
same C++20 toolchain and include paths as the normal test target, and the
required build queue for local compiler invocations. Without this definition,
the source is a normal test target and must compile successfully.

### Native executable authentication contracts

`managed_child_native_peer_contract_test` exercises real connected peers and
managed custody: exact occurrence, wrong peer, inspection denial, selected-file
replacement and native exit. Windows/Linux retain their exact loaded-file
expectations; Darwin accepts a distinct valid copy of the captured native code
while keeping retained-file comparisons distinct. Darwin fixtures are signed
after linking with the system ad-hoc signer.

`darwin_executable_auth_contract_test` validates standalone and complete bundled
code, rejects modified code and resources, and tests a nonparent workload whose
helper is its sole waiter. A local birth-checked NOTE_EXIT observer brackets
dynamic authentication. Original exit and observer failure after code validation
both reject the proof and remain terminal. It creates and signs one isolated
bundle at runtime; run it through `queued-build --slots 1 --` where the build
queue policy applies. These are component contracts, not application recovery or
deployment-concurrency qualification.

### Ring wait hints and optional measurement

`ring_wait_hint_test` runs a brief correctness check in the normal suite. It
covers default and explicit wait policies, ordered delivery, publication racing
with reader parking, stop/unblock/final writer close, hint lifetime across
immediately available message ranges, and managed routing. The managed case
checks a mixed batch containing local work followed by unrelated targeted
traffic, and a leaf that receives no calls. Policy assertions use test hooks
and committed sequence positions rather than CPU or latency thresholds.

The same executable has an optional longer raw-ring benchmark. The normal
runner supplies no benchmark flag and does not run this mode:

```bash
build/tests/sintra_ring_wait_hint_test --benchmark --seconds 10 --readers 8
```

On Windows, add `.exe` and use the configuration subdirectory when the build
layout includes one. The benchmark compares adaptive and blocking waits with
five publications per second. It reports ordered delivery, elapsed time, total
reader thread CPU time when available, Windows execution cycles when available,
and receive latency. It fails only for delivery or setup errors; performance
numbers have no pass/fail threshold. `--seconds` accepts 1 through 120 and
`--readers` accepts 1 through 64; the defaults are 10 seconds and 8 readers.

CPU time can be too coarsely accounted to show this workload. A zero time
counter does not establish zero activity. Execution cycles are activity evidence
and must not be converted to elapsed time; frequency and scheduling can affect
comparisons. Run optimized builds with the same compiler, configuration and
workload when comparing changes. This mode measures raw ring readers. Measuring
managed swarm behavior additionally requires an application workload that uses
the normal messaging path, including target delivery and uninvolved processes.

### Mass join

`mass_join_test` starts 40 workers in one swarm at once. Each names an RPC
target, calls a peer and checks each reply, and broadcasts to all others; after
a processing fence, each worker checks that it handled every peer broadcast.
The coordinator prints the elapsed time to stderr. On hosts with fewer
processors than workers this exercises shared ring spinlocks whose waiters
outnumber the processors. The test fails on lost traffic, a failed RPC or the
runner's 60-second limit, not on a latency threshold.

### Coordinator stop and lock caller sites

`coordinator_loss_rpc_test` uses external leaves without lifelines to check
pending and late-registering RPCs when the coordinator's unpublication stops
their reply route. It also checks unrelated-peer isolation, completed results,
direct local calls and leaf finalization. This exercises the explicit stop
notification path, not abrupt-death detection.

`spinlocked_caller_site_test` checks exact named-container acquisition sites in
nonfatal recovery diagnostics. `spinlocked_caller_site_no_source_location_test`
checks the intentional no-location fallback. Both targets are header-only so
feature selections remain consistent throughout each executable.

### Process instance cache

`process_instance_cache_test` races eight first callers in a fresh executable.
On POSIX it repeats with page setup forced to fail. On Linux a third run wraps
`madvise` at link time to report success for every advice value, as QEMU user
mode does, and requires PID checks. Each run checks inherited guards before
and after the child creates its own instance, through two generations. Linux
also exercises raw clone and, on recent glibc, `_Fork`. The Linux and FreeBSD
targets wrap calls to `getpid` at link time. Over 1,000 warm, uncontended
guard holds the expected count is zero with a kernel-cleared page and 2,000
with PID checks. This counts calls from the linked code, independently of any
PID caching inside libc.

### Spinlock guard release

`spinlock_guard_test` acquires a guard in the executable and destroys it
through a shared library that links its own copy of the header implementation
with hidden visibility, or through a DLL on Windows. The lock must be released
in the acquiring process and, on POSIX, must stay held in a fork child.

On Linux, `--pid-reuse page|fallback fork|raw` must run as PID 1 of a private
PID namespace with permission for `clone3` `set_tid`. A holder exits while its
child waits, and the test process recovers both locks. The child then gives
the holder's PID to a descendant, which destroys the inherited guards before
and after its own first acquisition; both locks must stay held. The Linux
build job runs the page variants and `fallback fork` in Debug and Release
through `sudo unshare --pid --fork --mount-proc`, then `setpriv` back to the
runner user with only `CAP_CHECKPOINT_RESTORE`. `fallback raw` reaches the
fallback limitation listed in [deferred work](docs/deferred_work.md#identity-and-process-creation-residuals)
and is not run. Where unprivileged user namespaces are allowed,
`unshare -Urpf --mount-proc` also works locally.

### Optional resource measurements

Configure with `SINTRA_BUILD_MANUAL_TESTS=ON`, then build the selected probes:

```bash
queued-build --slots 4 -- cmake --build build --parallel 4 --target \
    sintra_manual_ring_resource_probe sintra_manual_spinlock_contention_probe \
    sintra_handler_lifetime_test
```

Run each through a process-owning harness or an external deadline. These bounded
modes report observations, with correctness assertions but no CPU/time thresholds:

```bash
build/tests/manual/sintra_manual_ring_resource_probe --stall 1 10
build/tests/manual/sintra_manual_ring_resource_probe --stall 16 4
build/tests/manual/sintra_manual_spinlock_contention_probe --measure
build/tests/sintra_handler_lifetime_test --measure-deactivation
```

The ring probe compares released/held guards, checks eviction and subsequent
delivery to the same reader, and reports writer CPU/wall time. Choose a worker
count above the host's available CPUs only when measuring oversubscription.
The Linux spinlock probe compares thread/foreign-process holders and counts poll
opportunities, not exact native syscalls. The handler mode reuses the externally
blocked and self-deactivation lifetime cases under modest CPU competition; their
deliberate 100 ms and 200 ms fixture holds are part of its full latency figures.

On Windows, `sintra_manual_ring_resource_probe --handle-retention 64` compares a
warmed reused ring against fresh ring names and reports native handle/cache-name
counts. It does not measure managed-child lifecycle overhead. The Windows mode
returns unavailable status 77 elsewhere; the spinlock probe likewise returns 77
outside Linux. Use the configuration subdirectory and `.exe` suffix where needed.
Linux process/PID-namespace and procfs coordinates must satisfy the documented
process-visibility contract for all lifecycle and native-liveness measurements.

### Qt keyword macros

`qt_keyword_macros_test` defines `emit`, `signals`, `slots`, `foreach` and
`forever` the way Qt does without `QT_NO_KEYWORDS`, then includes
`<sintra/sintra.h>`. It fails at compile time if a Sintra header uses one of
these words as an identifier, which would break applications that include Qt
headers before Sintra's.

### Multi-process teardown helpers

Tests that end with the ordinary "all participants reach the same top-level
shutdown point" pattern should prefer
`sintra::test::run_multi_process_shutdown_test(...)` from `tests/test_utils.h`.
That helper runs the coordinator action, then calls `sintra::shutdown()` in
every process.

Use `run_multi_process_test_raw(...)` for crash or other abnormal-exit paths
that cannot participate in symmetric shutdown; it uses `finalize_impl()`
instead.

### Change Iteration Counts

Edit the iteration counts directly in `active_tests.txt`:

```bash
# To run ping_pong_test more times, edit tests/active_tests.txt:
ping_pong_test 5000

# Then run tests
python3 run_tests.py --build-dir ../build --config Release
```

### Scale Iteration Counts

Use an iteration multiplier to scale the whole suite without editing
`active_tests.txt`. A multiplier of `1` preserves the checked-in counts. Values
below `1` reduce repetitions, with every active test still running at least
once.

```bash
python3 run_tests.py --iteration-multiplier 0.5 --build-dir ../build --config Release
```

The same setting can be supplied through `SINTRA_TEST_ITERATION_MULTIPLIER`.

### Quick Broad Pass

For routine development feedback, run the existing roster at reduced repetition
depth without editing `active_tests.txt`:

```bash
cd tests
python3 run_tests.py --build-dir ../build --config Debug,Release --iteration-multiplier 0.01
```

Every active test and discovered IPC-ring case still runs at least once. The
current maximum weight is 100, so this command runs each invocation once per
configuration; higher future weights may produce more than one repetition.
Use it for a quick broad pass, then run focused repetitions for concurrency
changes. This is not a stability full run and does not replace the unchanged
multiplier-1, Debug-and-Release, no-budget schedule described below.

### Extended Timeout

Some tests (like `recovery_test`) need more time:

```bash
python3 run_tests.py --timeout 30 --build-dir ../build --config Release
```

### Verbose Output

See detailed output from each test run:

```bash
python3 run_tests.py --verbose --build-dir ../build --config Release
```

## Common Workflows

### Debugging a Failing Test

1. **Isolate the test** - Edit `tests/active_tests.txt`:
   ```
   # Comment out everything except the failing test
   problematic_test 1
   ```

2. **Configure Debug and build the selected target** (from the repository root):
   ```bash
   cmake -S . -B build-debug -DSINTRA_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug
   cmake --build build-debug --config Debug --target sintra_problematic_test
   ```

3. **Run with verbose output**:
   ```bash
   cd tests
   python3 run_tests.py --verbose --config Debug --build-dir ../build-debug
   ```

4. **Run under debugger** (if needed):
   ```bash
   gdb ../build-debug/tests/sintra_problematic_test
   ```

5. **Restore all tests** when done - Uncomment tests in `active_tests.txt`

### Running a Stress Test

1. **Edit iteration count** in `active_tests.txt`:
   ```
   ping_pong_test 1000
   ```

2. **Run the test**:
   ```bash
   cd tests
   python3 run_tests.py --config Release --build-dir ../build
   ```

### Quick Sanity Check

Just run `dummy_test` to verify the infrastructure works:

1. **Edit `active_tests.txt`**:
   ```
   dummy_test 1
   ```

2. **Build and run**:
   ```bash
   cmake --build build
   cd tests && python3 run_tests.py --build-dir ../build --config Release
   ```

## Understanding Test Iterations

The number of iterations for each test is specified directly in `active_tests.txt`.

### Iteration Strategy

The iteration counts in `active_tests.txt` reflect:

- **Flakiness detection**: Tests with non-deterministic behavior (e.g., `ping_pong_test: 50`) run many times to catch race conditions
- **Basic validation**: Simple tests (e.g., `dummy_test: 1`) run once per configuration
- **Stress testing**: Tests that exercise specific edge cases run repeatedly

### Stability Full Run

The checked-in counts are the stable stress schedule. Their historical
reference is GitHub Actions run `28695736456`, job `85105427012`, at commit
`566b48471cb088e47af4ff83e60dd32eeb21dcec`. That job used an iteration
multiplier of `1`, ran both Debug and Release, had no time budget, and exhausted
every scheduled repetition successfully. The current roster carries those
historical weights forward for the tests that still exist; new or substantially
reworked contract tests start at one repetition until dedicated evidence
justifies a higher weight.

The runner's `Active tests` line and per-configuration `Test overview` are the
authoritative current plan. A stability full run means all of the following:

- use `tests/active_tests.txt` unchanged, with an iteration multiplier of `1`;
- run both Debug and Release;
- do not supply `--time-budget` or otherwise stop after partial repetition
  coverage;
- include every case the runner discovers and expands from `ipc_rings_tests`;
- complete every repetition in each configuration's `Test overview`; and
- exclude tests under `tests/manual/`.

Windows, Linux, and macOS are stability-full lanes only when they run those
multiplier-1 Debug and Release schedules to completion without a time budget.
The FreeBSD Release lane uses multiplier `0.5`, and the Debug coverage lanes
use multiplier `0.25`. They are scaled supporting lanes, not stability full
runs.

During active repair, CI may intentionally use a time budget. The runner can
stop when that budget expires and report success after every selected test has
passed at least once, even when later scheduled repetitions were not executed.
Such a run is a broad/progress gate and must not be reported as stability-full
certification. The repository is considered stable only after the untruncated
multiplier-1 Debug and Release schedule completes on the stability-full lanes.

To select the full schedule in CI, dispatch the normal platform pipeline:
`build-linux.yml`, `build-windows.yml`, `build-windows-mingw.yml` or
`build-macos.yml`. For example:

```bash
gh workflow run build-linux.yml --ref master
```

Each pipeline builds Debug and Release once, then calls its reusable test stage
with `full_run: true` to complete the multiplier-1 schedule without a time budget.
Automatic push and pull-request callers retain their budgeted progress runs.
Windows MSVC and MinGW share the same reusable test workflow.

### Special Test Handling

**ipc_rings_tests**

This test executable contains multiple sub-tests. The runner automatically discovers and expands them:

```
ipc_rings_tests 10
```

Becomes:
- `ipc_rings_tests_debug:unit:test_ring_write_read_single_reader`
- `ipc_rings_tests_release:unit:test_multiple_readers_see_same_data`
- `ipc_rings_tests_release:stress:stress_attach_detach_readers`
- ... (and more)

Each sub-test inherits the iteration count from the parent entry.

### Test Timeouts

Default timeout is 5 seconds per test run. Some tests override this:

- `recovery_test`: 120 seconds (tests crash recovery, which is slow)
- `barrier_processing_fence_backlog_test`: 120 seconds on macOS, 90 seconds elsewhere
  (runs 64 internal backlog rounds)
- `lifecycle_reaper_contract_test`: 20 seconds (includes a 5-second shared-fate watchdog)
- `mass_join_test`: 60 seconds (starts and tears down 40 workers)

The [native macOS completion diagnostic](https://github.com/imakris/sintra/actions/runs/37126983600)
reused the binaries from `6aca68f1` and passed two runs per configuration in
92.66-96.56 seconds, completing all 64 rounds and 1,024 messages with normal
teardown. The macOS limit leaves time for that workload to finish. These runs
do not establish why it took longer than earlier builds.

`--timeout` raises the global minimum; a larger value also takes precedence
over a test-specific limit:

```bash
python3 run_tests.py --timeout 60 --build-dir ../build --config Release
```

## Manual Tests

The `tests/manual/` directory contains:
- Reproduction tests for specific bugs
- Tests that intentionally fail (for infrastructure testing)
- Experimental or one-off diagnostics

These are **not selected by default** in `active_tests.txt`:

```
# No manual tests selected by default
```

### Enabling Manual Tests

1. **Add the test** to `active_tests.txt`:
   ```
   manual/guard_pending_writer_integration_test 10
   ```

2. **Configure with manual tests enabled, then rebuild**:
   ```bash
   cmake -S . -B build-manual -DSINTRA_BUILD_TESTS=ON -DSINTRA_BUILD_MANUAL_TESTS=ON -DCMAKE_BUILD_TYPE=Debug
   cmake --build build-manual --config Debug
   ```

3. **Run**:
   ```bash
   cd tests
   python3 run_tests.py --build-dir ../build-manual --config Debug
   ```

Manual tests are only built when `SINTRA_BUILD_MANUAL_TESTS=ON`. The runner
discovers their binaries under `tests/manual/`, including configuration
subdirectories in multi-configuration builds. Windows CI builds these targets
in Debug and Release; the crash-capture diagnostics are not selected for normal
test runs.

The installed-package contract has a separate CTest gate. It installs headers
and package metadata, builds exact-version and versionless consumers, and
checks that abbreviated and adjacent versions are rejected:

```bash
ctest --test-dir build -C Release -L package --output-on-failure --no-tests=error
```

Windows and Linux CI run this gate. Windows also uses a custom
`CMAKE_INSTALL_INCLUDEDIR` to check that exported include paths match the
installed headers.

## Test Runner Options

### Full Option List

```
python3 run_tests.py [OPTIONS]

Options:
  --timeout SECONDS     Timeout per test run in seconds (default: 5.0)
  --build-dir PATH      Path to build directory (default: ../build-ninja2)
  --config CONFIG       Build configuration set (default: Debug,Release)
  --verbose             Show detailed output for each test run
  --preserve-stalled-processes
                        Keep stalled processes for debugging instead of killing them
  --time-budget SECONDS
                        Stop after this total runtime; exit 0 requires every
                        selected test to pass at least once without failures
  --iteration-multiplier VALUE
                        Scale active_tests.txt repetition counts; every active
                        test still runs at least once
```

### Process isolation and Windows diagnostics

Concurrent runners own separate scratch directories and clean up only their
own test processes. Each invocation runs with its private scratch directory as
its working directory and an absolute executable path. Relative core-file
locations therefore belong to that invocation. Windows cleanup retains process
handles and checks parent lifetimes; it does not use executable names to select processes. A detached
descendant whose intermediate parents all exit before observation cannot be
identified safely. An inherited pipe that stalls a log reader is reported as a
hang. A parent that exits while owned descendants remain fails with a separate
`LEFTOVER DESCENDANTS` diagnostic that retains the parent's exit code; surviving
owned descendants are terminated.

The Windows runner looks for `cdb`, `ntsd`, or `windbg` on `PATH`, in installed
Windows Kits, and in an existing Sintra debugger cache. `PATH` is an explicit
operator override; otherwise native x64 tools across all known installations
take precedence over other architectures. The runner does not download or
install an SDK, change JIT-debugger settings, or enable Windows Error Reporting.
Windows CI provisions and verifies native CDB as an explicit test-job prerequisite.
Install Windows Debugging Tools separately when stack capture is needed. Live
stack capture and minidump fallback remain available with an installed debugger.
Captured Windows stacks require actual debugger frame records; banners,
attachment failures, and empty dumps do not count as captured stacks.
Post-mortem capture reads existing WER destinations and requires a dump name
identifying the failed process. Installing a debugger does not enable automatic
crash dumps. For a process that exits before live attachment, configure
[WER LocalDumps](https://learn.microsoft.com/en-us/windows/win32/wer/collecting-user-mode-dumps)
separately before running tests, or launch the failing test under the debugger.
WER LocalDumps is disabled by default and its setup requires administrator
privileges; the runner reports this prerequisite without changing the registry.

Automatic core-file deletion is restricted to the invocation's private working
directory and runs after stack capture, before scratch removal.
`SINTRA_PRESERVE_CORES=1` retains those dumps through final runner cleanup.
Dumps routed by system policy to shared locations (such as `/cores` or a WER
folder) are preserved and need operator-managed retention. Private working
directories do not override an absolute or service-managed system dump path.

Run the Python harness checks from the repository root:

```bash
python3 -m unittest tests.test_runner_safety -v
```

### Configuration

The runner automatically detects your build directory structure:
- Looks for `build-dir/tests/` (flat structure)
- Falls back to `build-dir/tests/Release/` or `build-dir/tests/Debug/` (MSVC-style)

### Output

The runner displays:
- Git branch and revision
- Number of active tests
- Test plan table with iteration counts
- Progress indicators (`.` = pass, `F` = fail)
- Summary with pass/fail counts and timing statistics

Example output:
```
Sintra Test Runner
Git branch: main
Git revision: 2a9011e
Build directory: /home/user/sintra/build
Configuration: Release
Timeout per test: 5.0s
Active tests: 26 tests from active_tests.txt
======================================================================

Found 2 configuration suite(s) to run

================================================================================
Configuration 1/2: debug
  Tests in suite: 26
================================================================================

  Test overview
  ==============================================
  ID  Name                          Repetitions
  ==============================================
  01  dummy_test                              1
  02  ping_pong_test                        200
  03  basic_pub_sub                          30
  ...
```

## CI/CD Integration

The test infrastructure is used by CI workflows on multiple platforms.

### GitHub Actions

```yaml
- name: Run Tests
  run: |
    cd tests
    python run_tests.py --timeout 30 --build-dir ../build --config Release
```

### GitHub Actions (FreeBSD via QEMU)

FreeBSD runs on a GitHub Actions Ubuntu runner inside a QEMU VM
(`vmactions/freebsd-vm`):

```yaml
- name: Build and test (FreeBSD 15.0)
  uses: vmactions/freebsd-vm@v1
  env:
    SINTRA_TEST_ITERATION_MULTIPLIER: "0.5"
  with:
    release: "15.0"
    usesh: true
    envs: 'SINTRA_TEST_ITERATION_MULTIPLIER'
    prepare: |
      pkg install -y cmake python
    run: |
      cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
      cmake --build build
      cd tests
      python3 run_tests.py --timeout 30 --build-dir ../build --config Release
```

### Test Matrix Control

CI runs use the same `active_tests.txt` as local development, ensuring:
- Consistent test coverage across platforms
- Easy adjustment of test scope (comment out flaky tests temporarily)
- Single source of truth for all environments

Selection breadth and stability stress depth are separate facts. A CI run that
selects every roster entry but uses a multiplier below `1` or a time budget is
not a stability full run; see [Stability Full Run](#stability-full-run) for the
authoritative counts and lane classification.

### Build-Only CI

For quick build validation without tests:

```bash
cmake -B build -DSINTRA_BUILD_TESTS=OFF
cmake --build build
```

## Troubleshooting

### "No tests found in active_tests.txt"

- Check that `tests/active_tests.txt` exists
- Ensure at least one test line is not commented out
- Verify the file format (no syntax errors)

### "Test 'foo' from active_tests.txt not found in build directory"

- The test is listed in `active_tests.txt` but wasn't built
- Run `cmake --build build` to build tests
- Check that the test name matches the source file (without `.cpp`)

### Tests Timing Out

- Increase timeout: `--timeout 60`
- Check for deadlocks or infinite loops
- Verify system resources (memory, CPU)
- Some tests legitimately need longer (e.g., `recovery_test`)

### Lifeline behavior in tests

- `lifeline_basic_test` covers normal exit, disabled lifeline, and missing lifeline paths.
- Spawned processes require a lifeline by default; if you launch a test binary
  manually, pass `--lifeline_disable` for that process or launch it via
  `spawn_swarm_process`.

### Tests Pass Locally but Fail in CI

- CI runs with higher iteration counts (specified in `active_tests.txt`)
- CI has different timing/scheduling behavior
- Check for race conditions or non-deterministic failures
- Increase local iteration counts in `active_tests.txt` to reproduce

## Migration from Old System

If you're used to the old test selection flags, here's the mapping:

| Old Command | New Approach |
|-------------|--------------|
| `--test ping_pong` | Edit `active_tests.txt`, comment out other tests |
| `--include "*stress*"` | Edit `active_tests.txt`, comment out non-stress tests |
| `--exclude recovery` | Comment out `recovery_test` in `active_tests.txt` |
| `--test-dir manual` | Configure with `-DSINTRA_BUILD_MANUAL_TESTS=ON`, then uncomment `manual/*` tests |
| `-DBUILD_MANUAL_TESTS=ON` | `-DSINTRA_BUILD_MANUAL_TESTS=ON` |

The runner selection lives in one file. CMake builds every test by default or
uses its optional active-target filter at configure time.
