# Contributing to Answered

Thanks for your interest in improving Answered.

## Ground rules

- Be respectful. See [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md).
- Never commit API keys, tokens, passwords, personal data or local configuration.
- Keep changes focused; do not rewrite unrelated architecture.
- Do not claim a feature works without evidence (test output, runtime observation or a clearly labelled "not tested" note).

## Development setup

1. Install Visual Studio 2022 with the **Desktop development with C++** workload (MSVC v143, Windows SDK 10).
2. Install CMake 3.21+.
3. Configure and build:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target Answered --parallel 2
cmake --build build --config Release --target AiEngineTests --parallel 2
```

4. Run the automated suite:

```powershell
.\build\Release\AiEngineTests.exe
```

The suite must pass with zero failures before a change is proposed.

## Code style

- C++20, MSVC, 4-space indentation, 100-column soft limit.
- Follow the existing naming: `PascalCase` types, `camelCase` functions, `m_` member prefix.
- Prefer RAII wrappers for Win32/COM resources (`src/core/Win32Handles.h`).
- Validate HWNDs with the helpers in `src/core/SafeWin32.h` before using them.
- Never call ImGui functions from a background thread.
- Do not log credentials, image bytes or full inspection text.

## Pull requests

- Fill in the pull request template.
- Describe what was tested and how, and list anything that was not tested.
- Add targeted tests for new logic where the test target can link it.
- Keep unrelated formatting changes out of the diff.

## Reporting bugs

Use the GitHub issue templates. Include:
- Windows version and architecture.
- Steps to reproduce.
- Expected vs actual behavior.
- Relevant non-secret log excerpts (`%LOCALAPPDATA%\Answered\answered.log`), with credentials removed.

## Security issues

Do not open a public issue. See [SECURITY.md](SECURITY.md).
