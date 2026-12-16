# Contributing to Nearline

## Report a problem or suggest a change

Search [open issues](https://github.com/Msaeedh/nearline-chat/issues) first. Use the bug or feature template when opening a new issue. For a problem spanning Windows and Android, include both Nearline versions, both OS versions, the direction of the action, and whether you used Nearby, a local Room, or an Internet Room. Include the exact error code if shown.

Use test accounts and throwaway files for reports. Remove invite links and keys, pairing codes, IP addresses, and private messages from logs and screenshots. Report potential vulnerabilities privately through the repository's [Security tab](https://github.com/Msaeedh/nearline-chat/security/policy).

## Make a pull request

1. Fork the repository. Create a branch from the default branch for stable changes. For a preview-specific fix, ask which preview branch to target before editing.
2. Follow [Build from source](README.md#build-from-source). Keep the change focused, and update relevant tests and documentation.
3. Run the tests on platforms available to you. For UI changes, include screenshots for the affected layouts. For paired-device changes, state whether the test used a physical Windows PC and Android device, an emulator, or CI only.
4. Open a pull request with the problem, the change, and exact test results. Say what you couldn't test. Don't change release tags or packaging version files unless the maintainer requests it.

By submitting a contribution, you agree to license it under the project's [GNU GPL v3](LICENSE). Keep third-party notices when adding or updating dependencies. Follow the [Code of Conduct](CODE_OF_CONDUCT.md).
