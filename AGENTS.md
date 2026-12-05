# Agent Guidelines for collectd

This document provides instructions and conventions for automated agents and developers working on the `collectd` codebase.

---

## 1. Core Philosophy

> "Programs must be written for people to read, and only incidentally for machines to execute."
> — Harold Abelson and Gerald Jay Sussman

- Write readable, intentional, and idiomatic C.
- Keep diffs focused and minimal. Do not gratuitously refactor surrounding code.
- Prefer clear error handling and safety over cleverness.

---

## 2. Formatting & Code Style

- **Automatic Formatting:** All C and header files must conform to the project's `clang-format` configuration.
  - Run `contrib/format.sh <file>` on modified files to format them using the canonical remote format service:
    ```bash
    contrib/format.sh src/example.c src/example.h
    ```
- **Naming Conventions:**
  - **Functions & variables:** Use lowercase `snake_case` (e.g. `submit_value`, `temperature_current`). Never use camelCase (`submitValue`).
  - **Constants, macros, and enums:** Use `ALL_CAPS` with underscores (e.g. `STATIC_ARRAY_SIZE`, `PLUGIN_NAME`).
  - **Name length:** Names should be descriptive—as long as necessary, but no longer.
  - **Common prefixes for related identifiers:** Place the shared category first (e.g. `temp_min`, `temp_max`, `temp_avg`).
  - **ASCII only:** Do not use non-ASCII characters in variable or function names.

---

## 3. Scope & Architecture

- **Plugin functions:**
  - *All* functions within a plugin must be declared `static`.
  - The only non-static exception is `module_register(void)`.
- **Declarations:**
  - `static` functions should **not** have forward declarations; order functions so dependencies appear earlier in the file.
  - Non-static functions must be declared in a matching header file with the same base name (e.g. `src/utils/common/common.c` declarations belong in `src/utils/common/common.h`).
- **Configuration & Compile-Time Flags:**
  - A plugin's runtime behavior must not depend on silent compile-time switches. If a feature depends on an optional library version, document it in `collectd.conf(5)`.

---

## 4. C Language Dialect (C99 / C11)

`collectd` targets standard C99 (with optional C11 for plugins where beneficial):

- **Define variables on first use:** Declare variables as close to their first usage as possible, ideally initializing them at declaration. Do **not** place all variable declarations at the top of a block.
  ```c
  // Good
  int status = do_work();
  if (status != 0)
    return status;

  char const *path = get_path();
  struct stat st = {0};
  int err = stat(path, &st);
  ```
- **Designated Initializers:** Use designated initializers for structs and arrays:
  ```c
  struct timespec ts = {
    .tv_sec = 2,
    .tv_nsec = 500000000,
  };
  ```
- **Compound Literals:** Allowed and encouraged for passing short-lived structs or casting types:
  ```c
  submit("example", (value_t){.gauge = g});
  ```
- **Variable Length Arrays (VLAs):** Permitted for short, bounded local buffers (e.g. `char copy[strlen(orig) + 1];`).
- **Forbidden Features:**
  - **No flexible array members (FAM).**
  - **Do not mix comment styles within a function.** Use `/* ... */` for license/file headers; `//` or `/* ... */` may be used for inline comments, but do not alternate between them erratically in the same block.
- **Types:**
  - Use fixed-width integer types from `<stdint.h>` (`int64_t`, `uint32_t`, etc.) when sizes matter (e.g. protocol or hardware interactions). Use `<inttypes.h>` format specifiers (e.g. `PRIu64`, `PRId32`) for printing.
  - Use `bool` (`<stdbool.h>`) with literal `true` or `false` only.
  - Never compare `int` and `size_t` without an explicit cast. Use `%zu` when printing `size_t`.

---

## 5. Strings & Memory Safety

- **Forbidden string functions:** Never use `strcpy`, `strcat`, `strtok`, or `sprintf` (they do not take a destination buffer size).
- **Use `common.h` utilities:**
  - Use `sstrncpy` instead of `strncpy` (`sstrncpy` guarantees a null-terminated buffer).
  - Use `ssnprintf` instead of `snprintf` or `sprintf`.
  - Use `sfree(ptr)` to free pointers (safely frees and sets `ptr = NULL`).
- **Buffer Sizing:**
  - Declare buffer sizes explicitly only at definition. Later in code, use `sizeof(buffer)` and `STATIC_ARRAY_SIZE(array)`:
  ```c
  char buffer[128];
  sstrncpy(buffer, "example", sizeof(buffer));
  ```
- **Thread Safety:**
  - Only reentrant and thread-safe functions may be used (e.g. `strtok_r` instead of `strtok`, `strerror_r` instead of `strerror`).

---

## 6. Branching & Branches

- **`main` / `collectd-6.0` vs `collectd-5.x`:**
  - `collectd-6.0`: Modern architectural rewrite using `metric_family_t`, `plugin_dispatch_metric_family`, and `PUTMETRIC`.
  - `collectd-5.x`: Legacy architecture using `value_list_t` and `PUTVAL`.
  - Bug fixes typically land on `collectd-6.0` or `main` first and are subsequently backported to `collectd-5.x` branches (e.g. `collectd-5.12`).

---

## 7. Commit Messages & ChangeLog

Follow the repository's Conventional Commits guidelines and trailer requirements:

1. **Subject Line:**
   - Format: `<type>(<scope>): <Capitalized summary ending with a period.>`
   - Examples:
     - `fix(smart): Fix stack smashing when reading NVMe SMART log.`
     - `feat(aggregation): Support selecting a data source.`
2. **Body:**
   - Two short paragraphs (1 to 3 sentences each), wrapped at 78 columns:
     - **Why:** The motivation, problem statement, or bug context.
     - **How:** The approach, affected symbols/functions (in backticks `` ` ``).
3. **Trailers:**
   - **`ChangeLog:` (Mandatory):** CI enforces a `ChangeLog: …` entry in every pull request description. Always include this trailer in commit messages so it automatically populates the PR description:
     - **Format:** `ChangeLog: <plugin|binary|subsystem>: <user-facing description in past tense>.`
     - **Tense & Style:** Use **past tense** (e.g. *"… has been fixed"*, *"… has been added"*, *"… has been changed"*). Unlike the imperative mood of the commit subject line, changelog entries report completed changes to end users.
     - **Audience:** Written for end users reading release notes. Describe what changed from the user's perspective, not internal code mechanisms.
     - **No attribution or issue links:** Author credits and PR/issue numbers are appended automatically by the release tooling; do **not** include them in the `ChangeLog:` line.
     - **Examples:**
       - `ChangeLog: gRPC plugin: A server-side memory leak has been fixed.`
       - `ChangeLog: smart plugin: A stack smashing abort on NVMe devices has been fixed.`
       - `ChangeLog: Daemon: The plugin_dispatch_metric_family() function has been changed to handle metric families with zero metrics gracefully.`
       - `ChangeLog: Build system: The runstatedir option is now honoured.`
   - **`Issue:` (Optional):** Reference tracking issues or pull requests:
     ```text
     Issue: https://github.com/collectd/collectd/issues/1234
     ```

### Example Commit Message

```text
fix(smart): Fix stack smashing when reading NVMe SMART log.

When querying SMART attributes from NVMe disks, collectd requested 129
DWORDs instead of 128 DWORDs (512 bytes). Because the NVMe specification
defines the NUMDL field in Command Dword 10 as a 0's-based value (0 = 1
DWORD), passing 0x80 requested 516 bytes into a 512-byte buffer,
overwriting the stack and causing a crash under stack protection.

Update `NVME_SMART_CDW10` to calculate the 0's-based DWORD count based on
the buffer length (yielding 0x7F for 512 bytes). Update
`smart_read_nvme_disk` and `smart_test.c` to use the new macro.

ChangeLog: smart plugin: A stack smashing abort on NVMe devices has been fixed.
Issue: https://github.com/collectd/collectd/pull/4353
```

---

## 8. License Headers

- All source files must begin with a copyright notice and an OSI-approved, GPLv2-compatible license header.
- Core collectd files are licensed under **GPLv2 only**.
- For new standalone files or plugins, the **MIT license** is recommended.
- Maintain accurate author attribution in UTF-8.
