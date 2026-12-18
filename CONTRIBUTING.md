# Contributing

- Keep `src/` and `include/` free of vendor HAL and OS headers; hardware goes in `ports/`.
- Add or update a test in `tests/test_ec20.c` for every AT command you touch
  (the fake modem matches the exact command string).
- Build with `-Wall -Wextra` and make sure `ctest` passes before opening a PR.
