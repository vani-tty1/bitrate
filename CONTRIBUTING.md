<div align="center">
  <img src="data/icons/hicolor/scalable/apps/io.github.vani_tty1.bitrate.Devel.svg" alt="bitrate logo" width="128"/>
</div>

# Contributor Field Manual: Bitrate

> **OFFICIAL NOTICE:** Your willingness to serve is appreciated. All contributors are bound by the [Code of Conduct](CODE_OF_CONDUCT.md).

Bitrate is a speed testing tool that runs tests against [LibreSpeed](https://librespeed.org/) servers.

---

## Section 1: Incident Reports

Before filing a report on the [issue tracker](https://github.com/vani-tty1/bitrate/issues),
verify that the incident has not already been reported, or resolved in the latest `preview` branch.
Duplicate paperwork burdens the administration.

A properly completed report includes:

- What you expected to happen and what happened instead
- Steps to reproduce the problem
- Your distribution and version
- The LibreSpeed server you were testing against
- Any relevant output or error messages

## Section 2: Requests for Guidance

Citizens with questions, or those seeking orientation before starting a new feature,
are directed to open a thread in [Discussions](https://github.com/vani-tty1/bitrate/discussions).

## Section 3: Designated Branch

All development occurs on the `preview` branch. Base your work on it and direct your Pull Request to it.

## Section 4: Jurisdiction

Bitrate's primary jurisdiction is **GNU/Linux**.

Patches for other platforms are accepted. Not every configuration can be tested by the administration,
so you are asked to help keep your platform operational.

## Section 5: Mandatory Inspection

Before opening a Pull Request, confirm that the project builds and that your changes have broken nothing.

If your change affects server selection or the test flow, test it against real LibreSpeed servers **as well as** the mock server.

## Section 6: Licensing

Contributions are licensed under the same terms as the project, as set out in the `COPYING` file.
Submitting a Pull Request constitutes your agreement to these terms.

## Section 7: Commit Message Protocol

Use the format `type: short summary`, with an optional body explaining **why**.

Approved types include `feat`, `fix`, `build`, `docs`, `refactor` and `chore`.

```
build: use the mock server in tests

lets you test without a network connection
```

Keep each commit focused. Before pushing, inspect `git status` and `git show --stat HEAD` so that no unauthorized files slip through.

## Section 8: Code Standards

Match the style of the surrounding code. In general:

- Keep functions small and focused
- Use descriptive names
- Do not mix unrelated formatting changes with functional changes

## Section 9: Record Keeping

Most code should be evident from its names and structure. Add comments when something is particularly tricky, or when you are being clever.

If your change alters behaviour or options, update `README.md` as well.

## Section 10: Submission Procedure

1. Fork the repository and create a branch from `preview`.
2. Make your changes in small, focused commits.
3. Confirm that the project builds and the tests pass.
4. Push to your fork and open a Pull Request against `preview`.
5. Describe what the change does and why, and link any related issue.

---

*Your cooperation is appreciated and has been duly recorded. Have a productive day, citizen.*
