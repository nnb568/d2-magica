# Security Policy

## Supported Versions

Security and memory-safety fixes are applied to the latest `0.1.x` release on `main`:

| Version | Supported |
| :--- | :--- |
| Latest `0.1.x` (`v0.1.1+`) | Yes |
| Older releases (`v0.1.0`) | No |

## Scope

In-scope security issues include:

- Remote crashes, memory corruption, or arbitrary state manipulation via multiplayer `D2Net` packets (`0x66` / `0xAE`)
- Path traversal or unsafe file writes in character sidecar persistence (`<CharName>.magicka.json`), installers (`installer/`), or asset tooling (`tools/`)
- Privilege escalation or unintended file deletion in installer/uninstaller scripts

## Reporting a Vulnerability

Please **do not** open a public GitHub issue for security vulnerabilities.

Instead, report vulnerabilities privately via GitHub's **Security → Advisories → Report a vulnerability** page on this repository (if available), or contact the repository maintainer directly before public disclosure. Include:

- Mod version / commit SHA
- Reproduction steps or proof-of-concept packet/input
- Relevant excerpt from `magicka_mod.log` (without personal paths or secrets)
