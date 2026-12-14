# Security Policy

## Supported versions

Answered is under active development. Only the latest build on the `main`
branch receives security fixes.

| Version | Supported |
|---|---|
| Latest `main` | Yes |
| Older builds | No |

## Reporting a vulnerability

Please report security issues privately through GitHub:

1. Open the repository's **Security** tab.
2. Choose **Advisories** -> **Report a vulnerability** (a private GitHub
   Security Advisory).

Do not open a public issue for a suspected vulnerability, and do not include
API keys, personal data or exploit details in public discussions.

Include:
- A description of the issue and its impact.
- Steps to reproduce.
- The affected component (file or feature).
- The Windows version and application build.

## What to expect

- Acknowledgement of the report.
- An assessment and, where confirmed, a fix on `main`.
- Credit in the advisory if you would like it.

## Scope

In scope:
- Credential handling (DPAPI storage, logging leakage).
- Image/document parsing and attachment handling.
- UI Automation inspection boundaries.
- WebView2 navigation restrictions.
- Capture and audio data handling.
- Remote content processing in provider responses.

Out of scope:
- Vulnerabilities in third-party dependencies (report them upstream, but let
  us know so we can update).
- Issues that require an already-compromised machine.
- Social-engineering scenarios.

## Security design notes

- API keys are stored with Windows DPAPI under `%APPDATA%\Answered\secure\`
  and are never written to settings, logs or the repository.
- Provider error bodies are not copied into logs; only short enum-like status
  tokens are kept.
- The embedded browser only navigates to `http://` and `https://` URLs.
- Screen capture and inspection are explicit, user-initiated actions.
