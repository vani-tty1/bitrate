<div align="center">
  <img src="data/icons/hicolor/scalable/apps/io.github.vani_tty1.bitrate.Devel.svg" alt="bitrate logo" width="128"/>
</div>

# Contributing to Bitrate

Thank you for your interest in contributing to Bitrate!

Bitrate is a speed testing tool that runs tests against
[LibreSpeed](https://librespeed.org/) servers.

## Filing a bug

Please file bugs on the
[issue tracker](https://github.com/vani-tty1/bitrate/issues)
after checking that the bug has not already been reported or fixed in the
latest `preview` branch.

A good bug report includes:

 * What you expected to happen and what happened instead
 * Steps to reproduce the problem
 * Your distribution and version
 * Which LibreSpeed server you were testing against
 * Any relevant output or error messages


## Asking for Help

If you have questions, or would like to start on a new feature and want to get
oriented first, start a thread in
[Discussions](https://github.com/vani-tty1/bitrate/discussions).


## Branches

Development happens on the `preview` branch. Please base your work on it and
target your Pull Request at it.

## Portability

Bitrate is primarily focused on **GNU/Linux**.

However, we do accept patches for other platforms. Please help me by keeping
things working for yours, as we cannot test every possible configuration.

## Testing

Before opening a Pull Request, please make sure the project builds and that
nothing was broken by your changes.

If your change touches server selection or the test flow, please try it against
real LibreSpeed servers as well as the mock server.

## Licensing

Contributions should be licensed under the same license as the project. See
the `COPYING` file for details. By submitting a Pull Request you agree to
license your contribution under those terms.

## Commit Messages

We follow a simple convention of `type: short summary`, with an optional body
explaining the why.

Common types are `feat`, `fix`, `build`, `docs`, `refactor` and `chore`.

```
build: use the mock server in tests

lets you test without a network connection
```

Please keep each commit focused. Check what is staged with `git status` and
`git show --stat HEAD` before pushing, so unrelated files do not slip in.

## Coding Style

Please match the style of the surrounding code. In general:

 * Keep functions small and focused
 * Use descriptive names
 * Do not mix unrelated formatting changes with functional changes


## Documentation

Most code should be obvious from its names and structure. Add comments when
something is particularly tricky, or when you are being clever.

If your change alters behaviour or options, please update `README.md` as well.

## Submitting a Pull Request

 1. Fork the repository and create a branch from `preview`
 2. Make your changes in small, focused commits
 3. Make sure it builds and the tests pass
 4. Push to your fork and open a Pull Request against `preview`
 5. Describe what the change does and why, and link any related issue
