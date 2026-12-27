# Fuzzing collectd

collectd builds [libFuzzer](https://llvm.org/docs/LibFuzzer.html) harnesses
for the parsers that process untrusted input: the binary network protocol (in
libcollectdclient and in the network plugin), the plain text protocol used
by the unixsock and exec plugins, and DNS packets sniffed by the dns plugin.
Each harness runs the parser under
instrumentation from Clang's sanitizers, so the fuzzer finds out-of-bounds
accesses, leaks, undefined behavior, and — through explicit invariant checks
in the harness — parsing results that are malformed without crashing.

The harnesses are regular build targets. They are built only when the
`LIB_FUZZING_ENGINE` configure variable is set, a convention adopted from
[OSS-Fuzz](https://google.github.io/oss-fuzz/). Builds that do not set the
variable are unaffected, and `make check` never runs the fuzzers.

## Building the fuzzers

The fuzzers require Clang, because libFuzzer and the sanitizer
instrumentation are Clang features. Configure a build with the
`fuzzer-no-link` sanitizer for coverage instrumentation and
`LIB_FUZZING_ENGINE` for linking the fuzzing engine itself:

```sh
./configure CC=clang \
  CFLAGS="-g -O1 -fsanitize=fuzzer-no-link,address,undefined" \
  LIB_FUZZING_ENGINE="-fsanitize=fuzzer,address,undefined"
```

Build a fuzzer with its `fuzz_*` target, for example:

```sh
make fuzz_libcollectd_network_parse
```

The network plugin requires the v5 compatibility mode, which the
`fuzz_plugin_network` target depends on:

```sh
./configure --enable-compatibility-mode CC=clang \
  CFLAGS="-g -O1 -fsanitize=fuzzer-no-link,address,undefined" \
  LIB_FUZZING_ENGINE="-fsanitize=fuzzer,address,undefined"
make fuzz_plugin_network
```

The build places the fuzzer binary in the build directory, for example
`./fuzz_plugin_network`. Building one fuzzer does not build the others.

## Running the fuzzers

A fuzzer takes one or more corpus directories as arguments and mutates the
inputs it finds there, writing any new coverage-increasing inputs back:

```sh
./fuzz_utils_cmds -close_fd_mask=1 corpus/
```

`-close_fd_mask` silences log output that the code under test writes to
`stdout` and `stderr`: bit 0 closes `stdout`, bit 1 closes `stderr`. Use
`-close_fd_mask=1` for harnesses built against the plugin mock, whose
`plugin_log()` writes to `stdout`, and `-close_fd_mask=3` for the
libcollectdclient harness, whose parser writes debug output to both streams.
Without this option, log output slows the fuzzer down and floods your
terminal.

Useful libFuzzer options:

* `-max_total_time=<seconds>`: run for a fixed amount of time.
* `-runs=<count>`: run a fixed number of inputs, for example with a seeded
  corpus as a regression check.
* `-jobs=<count>` and `-workers=<count>`: run several fuzzer instances in
  parallel, each writing into the shared corpus.
* `-minimize_crash=1`: reduce a crashing input to a smaller one.
* `-runs=0 -help=1`: list all options.

When the fuzzer finds a bug, it aborts and writes the offending input to a
`crash-*` file in the current directory. Reproduce the finding by passing the
file to the fuzzer binary directly:

```sh
./fuzz_plugin_network -runs=1 crash-da39a3ee5e6b4b0d3255bfef95601890afd80709
```

## Available fuzzers

| Target | Fuzzes | Harness source |
| ------ | ------ | -------------- |
| `fuzz_libcollectd_network_parse` | `lcc_network_parse()` in libcollectdclient | `src/libcollectdclient/network_parse_fuzz.c` |
| `fuzz_utils_cmds` | `cmd_parse()` in libcmds (plain text protocol) | `src/utils/cmds/cmds_fuzz.c` |
| `fuzz_plugin_network` | `parse_packet()` in the network plugin | `src/network_fuzz.c` |
| `fuzz_utils_dns` | `handle_packet()` in the DNS packet parser | `src/utils/dns/dns_fuzz.c` |

All four harnesses use the first input byte as a configuration byte and pass
the remaining bytes to the parser. This makes the fuzzer cover configuration
paths that a fixed harness setup could not reach, for example signature
verification and decryption of signed and encrypted network packets:

* Both network harnesses use bit 0 to provide a password or user database, and
  bits 1 and 2 to select the minimum security level. When bit 0 is set, the
  user `fuzz` with password `fuzz` is known to the parser, so signature
  verification and decryption are reached. These code paths require
  libgcrypt; when collectd is built without it, the configuration byte has
  no effect.
* `fuzz_utils_cmds` uses bit 0 to enable a default host name for
  identifiers.
* `fuzz_utils_dns` uses the first byte to select the data link type of the
  frame, for example Ethernet or raw IP, from the types that `handle_packet()`
  supports in this build.

The harnesses do more than parse: they check the results. Each one validates
the structures the parser produces and aborts on a violation, so the fuzzer
detects malformed parsing results, not only crashes. For example,
`fuzz_plugin_network` intercepts every metric family the plugin dispatches —
using `fake_plugin_dispatch_metric_family()` from `plugin_mock.h` — and
requires a non-empty name, at least one resource label, a known metric type,
non-empty label names and values, and a set time. `fuzz_utils_cmds` frees
every parsed command with `cmd_destroy()`, so LeakSanitizer detects memory
leaks in the parser.

## Corpus files

libFuzzer seeds runs from the files in a corpus directory. The network plugin
harness accepts corpus files written as an even number of hex digits,
optionally followed by a newline, and decodes them before parsing. This makes
it possible to write corpus files by hand, without a binary editor:

```sh
mkdir -p corpus
echo 000000000e6c6f63616c686f737400 >corpus/host
```

The first decoded byte is the configuration byte; `00` selects no password
database and the lowest security level. The plain text harness of
`fuzz_utils_cmds` parses its input as a NUL-terminated command line, so its
corpus files are plain text:

```sh
echo 00PUTVAL host/plugin/MAGIC N:42 >corpus/putval
```

The plugin mock only knows the type `MAGIC`, so `PUTVAL` commands need an
identifier such as `host/plugin/MAGIC` to pass the type lookup.

Keep corpus directories out of the repository; libFuzzer grows them over time.
To use a corpus as a regression check, run the fuzzer with a bounded number
of runs over a copy: `./fuzz_utils_cmds -runs=1 corpus-copy/`.

## Adding a new fuzzer

Add a harness when a parser handles untrusted input, for example data read
from a socket or from an untrusted file. Keep the harness next to the code it
tests, named `<subject>_fuzz.c` (see the source paths in the table above).

### 1. Write the harness

The harness defines `LLVMFuzzerTestOneInput(uint8_t const *data, size_t size)`
and calls the parser under test. Follow the conventions of the existing
harnesses:

* **Reserve the first input byte for configuration.** Set options that the
  fuzzer could not vary otherwise from the first byte, such as the presence
  of a password database or a default host name. Return early when the input
  is empty.
* **Copy input that the parser modifies.** libFuzzer requires the input buffer
  to stay unmodified, and some parsers decrypt or NUL-terminate in place.
  Copy the data into an exactly sized heap allocation, so the address
  sanitizer catches accesses past the end of the buffer.
* **Check the parsing results, not only crashes.** Validate the structures the
  parser produces and call `abort()` on a violation. Read every field of the
  output — a `volatile` sink variable prevents the compiler from optimizing
  the reads away — so the address sanitizer validates the memory behind
  pointers and array lengths.
* **Clean up everything you allocate.** Call the parser's destroy or free
  functions on the results, so LeakSanitizer detects leaks.
* **Initialize state once.** Use `LLVMFuzzerInitialize()` for setup that
  should not run per input, such as creating a user database or registering a
  mock callback (`fake_plugin_dispatch_metric_family()`).

Each existing harness file contains a comment header with its exact build and
run commands; use them as a template.

### 2. Register the build target

Add the target to `Makefile.am` inside the `if BUILD_FUZZERS` block:

```make
noinst_PROGRAMS += fuzz_<name>
fuzz_<name>_SOURCES = src/<dir>/<subject>_fuzz.c
fuzz_<name>_LDFLAGS = $(LIB_FUZZING_ENGINE)
fuzz_<name>_LDADD = <libraries the harness needs>
```

The `$(LIB_FUZZING_ENGINE)` linker flags make the difference between a fuzzer
and a regular test binary: they add the libFuzzer runtime with its
`main()` function. The `fuzz_plugin_network` target lives inside the
`if BUILD_PLUGIN_NETWORK` block, because a plugin harness only builds when
its plugin builds; place plugin harnesses next to their plugin's block.

Harnesses that use the daemon's plugin API link `libplugin_mock.la`, which
provides the mock implementations that tests use to intercept dispatched
metrics and other callbacks.

### 3. Build, seed, and run

Configure and build as described above, then start with a small corpus of
valid inputs. Hand-written inputs give the fuzzer a working baseline to
mutate, so it explores the parser's structure instead of rediscovering it.
Use the hex encoding where the harness provides it (see "Corpus files").

When the fuzzer finds a bug, fix the parser, keep the crashing input, and
consider turning it into a regression test: either leave it in your corpus
directory or add it to the module's unit tests as a test case.
