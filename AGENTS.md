# Custom IME development

- Initial preview targets Windows 11 x64. Preserve standard Mozc input and F10. New name-dictionary work is deferred.
- Read `docs/custom_ime_preview.md` when changing behavior, `docs/ime_status.md` when resuming, and `docs/ime_tests.md` when validating. Only read relevant source and tests.
- Use `python tools/ime_dev/check_local.py` for independent tests, and the bounded CI helper in `tools/ime_dev/ci_summary.js` for exact-commit results.
- Bundle coherent edits. Use `ime/preview-dev` for fast Linux tests, `ime/preview-validation` for full Linux and Windows x64 checks. Reuse stable caches, avoid duplicate builds, and preserve original workflows on other branches.
- Update status after a meaningful milestone with exact commit, run IDs, outcomes, next work and blockers. Distinguish standalone tests, integrated engine tests, MSI and actual Windows use.
- Do not install on the user's PC, incur additional charges, delete user data, or publish externally beyond the authorized repository without authorization.
