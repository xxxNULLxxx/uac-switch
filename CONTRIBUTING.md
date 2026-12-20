# Contributing

Start with the [Windows build prerequisites](README.md#build-and-install). The test targets are optional. From the repository root in Developer PowerShell, run the same configuration as the Windows workflow.

```powershell
cmake -S . -B build -A x64 -DBUILD_TESTING=ON -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure --no-tests=error
```

The tests run without a live installation, elevation or restart. The policy tests use a temporary, volatile key in the current user's registry and compile out the machine-policy write entry point. The UI tests substitute in-memory operations for elevation, policy changes and restarts.

The [setup test](tests/setup_tests.cpp) loads the installer as data. It compares both embedded executables with the build outputs and exercises installation and removal under a temporary build directory and a fresh per-user registry subkey. It checks startup opt-in and opt-out, collisions and unrelated file preservation. Use a disposable Windows VM for manual restart testing.

## Where to make a change

| Area | Start here |
| --- | --- |
| State, labels and available actions | [flow.h](src/flow.h) and [flow tests](tests/flow_tests.cpp) |
| Confirmation, keyboard actions and window lifetime | [main.cpp](src/main.cpp) and [dispatch tests](tests/dispatch_tests.cpp) |
| Policy validation and change notifications | [policy.cpp](src/policy.cpp), [watch.h](src/watch.h) and [policy tests](tests/policy_tests.cpp) |
| Drawing, DPI and monitor bounds | [paint.cpp](src/paint.cpp), [placement.cpp](src/placement.cpp) and [placement tests](tests/placement_tests.cpp) |
| Per-user integration and removal | [install.cpp](src/install.cpp), [prefs.h](src/prefs.h), [uninstall.cpp](src/uninstall.cpp) and [uninstall_worker.h](src/uninstall_worker.h) |

## Behavior to preserve

- The saved policy and the running session can differ. The session check uses the optional, undocumented `RtlQueryElevationFlags` export. When unavailable, a linked token can confirm an active session. Otherwise the state stays unverified.
- Keep a policy change and a reboot independently cancellable. A stale confirmation must never apply an earlier decision after Windows policy changes.
- Keep the main process at the caller's privilege level. A separate, visible review instance can request elevation through Windows. Command-line arguments alone must never apply a change or restart Windows.
- Removal must verify file ownership and paths, preserve unrelated data, and leave the system's UAC policy alone.

## Submitting a change

Keep pull requests focused. Include the behavior before and after, the tests you ran, and the Windows version and display scale for UI fixes. Use the repository's `.clang-format` for C++ changes. For visual changes, include a cropped preview without personal information.

The four `.ico` resources are checked in so a normal build needs only the C++ toolchain. To change the icon artwork, follow the regeneration instructions in [Draw.cs](art/icon/Draw.cs). The C# tool is only used to generate assets.
