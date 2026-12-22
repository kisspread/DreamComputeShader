# Contributing to DreamComputeShader

[简体中文](CONTRIBUTING.zh-CN.md)

For a feature or change in syntax, open a proposal first. Include a small .dcomp example, the intended execution model, the relationship to existing Dream tools and the migration cost. A focused fix or a documentation correction can go directly to review.

## Before review

- Work in the plugin repository. Keep the engine installation unique on a shared machine. Preserve the module names and public asset paths. See [the layout](Docs/getting-started/project-layout.md).
- Keep changes small, with one topic per commit. Use a conventional title such as `fix(runtime): retain the previous program after a rejected edit`.
- Give a regression a minimal test. Add a deliberate language error to Tests/Corpus with its expected code and span. Never recycle an existing diagnostic number.
- Update the English manual and corresponding Chinese pages. Run `./.skill/gen-diagnostics.ps1` after changing the catalog. Update the changelog and the relevant agent references in the same change.
- Run [the test gate](Docs/contributing/testing.md) on the supported target. Include commands, result lines and limitations. Check a packaged game after changing runtime dependencies.
- Keep account names, workstation paths, tokens, generated caches and large raw captures out of contributions. Retain applicable third-party notices.

AI-assisted contributions are welcome. Identify the tool and model used in the review, inspect the changes yourself and include real test evidence. The contributor remains responsible for the code.
