<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/banner-light.webp"><img width="100%" src="docs/images/art/banner-dark.webp" alt="rsOtherBuild. A chair with one leg mounted upwards."></picture>

*Your C++ tests pass. Do they pass when the compiler makes another legal choice?*

```cpp
char c;
while ((c = fgetc(f)) != EOF) { /* ... */ }
```

On an ordinary PC this loop ends. On ARM Linux, where plain `char` is unsigned, it never does. The C++ standard allows both. A test suite that only ever runs with one compiler, on one kind of machine, has no way to notice.

rsOtherBuild takes a CMake project and builds it again under nine other settings. It runs the CTest suite you already have in each build, and names the tests that pass normally and break under one of them. Then it looks for the source file behind each:

```console
$ rsotherbuild example
Normal build with g++ (Ubuntu 13.3.0-6ubuntu2~24.04.2) 13.3.0: 2 tests pass twice.

  dirty-heap      no difference in 2 tests
  unsigned-char   1 test hangs only here
  stack-pattern   no difference in 2 tests
  fused-math      no difference in 2 tests
  other-compiler  no difference in 2 tests
  other-library   no difference in 2 tests
  reverse-init    no difference in 2 tests
  no-asserts      no difference in 2 tests
  other-machine   1 test hangs only here

read_settings hangs with unsigned-char
  normal build: passed 3 of 3, up to 0.0 s
  unsigned-char: stopped after 30 s, 3 of 3
  source file behind it: read_settings.cpp, or a header that it includes (1 file searched)
  run it again: ctest --test-dir /tmp/t/rsotherbuild-work/unsigned-char/build -j 1 --timeout 30 -R '^read_settings$' --output-on-failure
  what was changed: compiler flags -funsigned-char

read_settings hangs with other-machine
  normal build: passed 3 of 3, up to 0.0 s
  under QEMU on this kind of machine: passed 3 of 3, up to 0.0 s
  other-machine: stopped after 30 s, 3 of 3
  it fails with unsigned-char too, which may already be the whole reason
  run it again: env QEMU_LD_PREFIX=/usr/aarch64-linux-gnu ctest --test-dir /tmp/t/rsotherbuild-work/other-machine/build -j 1 --timeout 30 -R '^read_settings$' --output-on-failure
  other-machine: aarch64-linux-gnu-g++-13 (Ubuntu 13.3.0-6ubuntu2~24.04.2) 13.3.0 for aarch64, tests run in qemu-aarch64 version 8.2.2 (Debian 1:8.2.2+ds-0ubuntu1.20)
  what was changed: environment QEMU_LD_PREFIX=/usr/aarch64-linux-gnu, compiler /usr/bin/aarch64-linux-gnu-g++-13

2 differences found.
```

You don't change your tests or link anything into them.

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/how-light.webp"><img width="100%" src="docs/images/art/how-dark.webp" alt="Three steps. Your tests pass in the normal build. The project is built again under other settings. Tests that break there are named."></picture>

## Where it runs

Linux with glibc, on x86-64 and on 64-bit ARM. It does not build on Windows or macOS.

You need CMake 3.21 or newer, and GCC or Clang for your project. Four settings need more: `other-compiler` wants both GCC and Clang, `other-library` wants Clang and libc++, `reverse-init` wants LLD, and `other-machine` wants a cross compiler and QEMU. Without them those are listed as not available and the rest still runs. On Ubuntu this installs everything:

```sh
sudo apt install cmake ninja-build g++ clang lld libc++-dev libc++abi-dev qemu-user-static
sudo apt install g++-aarch64-linux-gnu   # on an x86-64 machine
sudo apt install g++-x86-64-linux-gnu    # on an ARM machine
```

It was tested with GCC 13, Clang 18.1, LLD 18, libc++ 18, QEMU 8.2 and CMake 3.28 and 3.31 on Ubuntu 24.04. On ARM the full test suite passes on a GitHub runner, and three real projects were checked under emulation.

## Install and run

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/install-light.webp"><img align="right" width="110" src="docs/images/art/install-dark.webp" alt=""></picture>

Each [release](https://github.com/Revengesuzuki/rsOtherBuild/releases) has an archive for x86-64 and one for ARM. The program inside is a single file with no libraries to install:

```sh
tar xzf rsotherbuild-3.1.0-linux-x86_64.tar.gz
./rsotherbuild-3.1.0-linux-x86_64/bin/rsotherbuild path/to/project
```

To build it yourself you need a C++20 compiler:

```sh
cmake -S . -B build
cmake --build build
./build/rsotherbuild path/to/project
```

The folder `example` in this repository holds the small project from the top of this page. It takes about six minutes, because the tool waits many times for a test that never ends.

Arguments for your project's own CMake go after `--`:

```sh
rsotherbuild path/to/project -- -DMYLIB_TESTS=ON
```

`-B`, `-S` and a folder on its own are refused there, because the tool builds in its own work folder.

Some projects keep their tests out of a plain build. If the tool says that test programs were not built, name the target that builds them:

```sh
rsotherbuild path/to/project --target build_tests
```

If the tool finds no tests at all, it names the options of the project that have TEST in their name and are off.

Tests have to be registered with CTest. If a project calls `enable_testing()` only in one subfolder, the tool finds that folder by itself. With several such folders it stops and says so.

Builds go to `rsotherbuild-work` in the current folder. Trees with nothing to look at are deleted at the end. Until then each one needs as much space as a normal build and a copy of your source folder, and the search for source files needs that once more. `--drop-objects` deletes the object files after each build, before the tests run. On 11 projects the most space in use at once, not counting the copies, fell to between 42% and 99%, with 72% in the middle. A test that starts a build of its own then has to compile everything again, and there is no search for source files.

The work folder has to be new, empty or from an earlier run, and must not contain the project. Its path can't have a semicolon or a backslash in it.

### What it does to your files

**Checking a project runs its code.** The CMake files, build steps and tests of the project run several times, with your rights and without a sandbox. They can do whatever they do when you build the project yourself, and that includes downloads. So only check projects that you would build yourself.

The tool itself writes to the work folder, to the files you name with `--json` and `--markdown`, and to temporary files in `/tmp` that it deletes again. It makes no network connections. `--json` writes over an older report of the tool or an empty file, but leaves any other file as it is and stops. `--markdown` is as careful: it writes to a new or empty file, and adds text only to an earlier summary of the tool and to the file that `GITHUB_STEP_SUMMARY` names, which is the job summary of GitHub. Neither goes through a link to a file. With `--ccache`, ccache writes to its own cache as usual.

Each build has its own copy of your source folder, without build folders that lie in it. Whatever the project writes to its source folder lands in the copy, and your folder stays as it is.

- Some projects need something from outside of their folder, for example `../common`, and can't be built in a copy. They are built where they are, and the report says so. If such a project also changes its source folder, the run stops, so that no build with changed flags writes there. Outputs that Ninja or the makefiles name are noticed before anything is built. Files that a build step or a test writes without naming them are noticed after the normal build has done it once.
- If the project puts its programs or other outputs into a folder outside of its own, for example over an absolute path, nothing is built. Only files that the project writes there without telling CMake are not noticed.
- The tool keeps CMake from listing its builds in `~/.cmake/packages`. A project that sets `CMAKE_EXPORT_PACKAGE_REGISTRY` itself can still do that.

If no test passes at first, the builds are done in a folder inside the copies, because some tests look for their files in `..`.

`rsotherbuild --help` lists the other options, among them `--only`, `--skip`, `--json`, `--test-timeout` and `--search-time`.

### Time

Every setting except `dirty-heap` is a full build. On 53 projects a complete run took about six times as long as the normal build and its two test runs, and that was with three settings fewer. `other-machine` is the slowest one: tests take many times longer in QEMU, and the first test that differs there costs one more build. Two options shorten it:

- `--fast` first puts every setting that only adds flags into one build. `other-compiler`, `other-library`, `other-machine` and `no-asserts` still get their own. If all tests pass in the shared build, its settings are done. If one fails, they are built one by one as usual, so a finding still names one setting. It cut the time by 48% on eight projects without a finding. With a finding it takes longer than a normal run. Two settings could in theory hide each other's effect in the shared build, which is why it is not the default.
- `--ccache` compiles through [ccache](https://ccache.dev). The first run was 16% faster on the same eight projects, a second run on unchanged code 73%.

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## The nine settings

On x86-64:

| Name | What changes | What it tends to catch |
|---|---|---|
| `dirty-heap` | glibc fills new memory with a byte that is not zero | reading memory from `malloc` before writing to it |
| `unsigned-char` | `-funsigned-char` | `char` compared with `EOF` or used for small negative numbers |
| `stack-pattern` | `-ftrivial-auto-var-init=pattern`, and with GCC `-flifetime-dse=1` for C++ | local variables nobody set, and members that the constructor of a local variable forgets |
| `fused-math` | `-march=x86-64-v3 -ffp-contract=fast` | exact comparisons of floating point results |
| `other-compiler` | Clang for GCC, or GCC for Clang | reliance on the order in which arguments are evaluated |
| `other-library` | Clang with libc++, compared with Clang and libstdc++ | reliance on the order in a `std::unordered_map`, on where `std::sort` leaves equal elements, on the numbers a `std::uniform_int_distribution` gives |
| `reverse-init` | LLD with `--shuffle-sections=.init_array*=-1` | a global that needs another file's global to be ready |
| `no-asserts` | `-DNDEBUG` | work that is done inside an `assert` |
| `other-machine` | a build for 64-bit ARM, with its tests run in QEMU | a floating point number that does not fit into an `int`, digits of a `long double`, the sign of `char`, code that was only written for x86 |

`dirty-heap` and `stack-pattern` don't stand for a different platform. They make reads of unset memory visible, and such a read is a mistake everywhere. The second flag of `stack-pattern` is there because GCC assumes that nobody reads what the memory held before a constructor ran. With `-O2` it drops the pattern otherwise, if it can see the constructor. Members of an object from `new` are what `dirty-heap` is for.

`other-library` shows what your tests rely on in libstdc++ that the standard leaves open. macOS, FreeBSD and Android use libc++, so a test that fails here can fail there. libc++ comes with Clang. If your normal build is done with GCC, the tool compares with a second build, by Clang with libstdc++, so that a difference between the compilers isn't blamed on the library. That is the build of `other-compiler` if this setting runs too. A test that already fails in it can't be compared and is counted in the report.

A finished library that was built with libstdc++, for example one from a package, often can't be linked with libc++. Tests that need it are listed and not counted. The same goes for a test that fails and whose program loads both libraries.

`other-machine` builds for the other kind of machine: for ARM on x86-64, and for x86-64 on ARM. If your normal build is done with GCC, it uses the cross compiler of GCC, in the same version if that is installed. Clang can build for both and only borrows the C and C++ libraries that come with that cross compiler. CMake is told that this is a cross build, as with a toolchain file. [More about it](#on-another-machine) is further down.

`no-asserts` is what CMake does by default in a Release build. The other builds leave asserts on, because many test suites are made of them. A test like that checks nothing under `no-asserts` and passes.

On ARM Linux plain `char` is already unsigned, and compilers fuse `a*b+c` without being asked. Two settings are turned around there, so the tests see what an x86 machine does:

| On x86-64 | On ARM | Flag on ARM |
|---|---|---|
| `unsigned-char` | `signed-char` | `-fsigned-char` |
| `fused-math` | `split-math` | `-ffp-contract=off` |

`--only` and `--skip` take either name on both. On ARM, GCC evaluates arguments from left to right as Clang does, so `other-compiler` won't show a reliance on that order there. Run it on x86-64 for that.

If a test fails with `fused-math`, one more build with the same CPU flags and no fusing tells you which of the two is behind it.

## What counts

The normal build runs its tests twice, and only tests that pass both times are compared. When one of them fails under a setting, it runs three more times on its own in both builds. It is reported if it passes every time in one and fails every time in the other.

A test that finishes quickly and then runs into the time limit under a setting is reported as a hang. If it was already slow, it is listed but not counted. So is a test

- whose repeats disagree,
- that was killed, by the system because memory ran out, or by the tool because it printed too much (half a gigabyte, or less on a machine with less than 8 GB of memory),
- that could not start because a shared library was not found,
- that also fails in the emulator for this kind of machine, or needs help to be emulated, see [other-machine](#on-another-machine),
- that fails where part of the build is missing, because it may only miss a program or a file. To find out, the tool runs the suite in a copy of the normal build that lacks the same files, and also those that a failed step has left unfinished. If the test still passes there, it does count.

A test can also be the wrong way round: it fails in the normal build and passes every time under a setting. The report names such a test and the setting, since that often points to the cause. It isn't counted as a finding, because the test fails without this tool too.

A file that compiles normally and stops the build under `unsigned-char` is reported too, since it won't compile on ARM either. Under the other settings a failed build is only mentioned. The same goes for a build that failed because the disk or the memory was full, because it ran into `--build-timeout`, or because the compiler crashed.

Whatever kept a test from being checked is spelled out:

| In the list | Meaning |
|---|---|
| not applied | your project sets a flag later on the command line that cancels ours, for instance `-fsigned-char`, or it links nothing that `reverse-init` could change |
| applied to 20 of 64 source files | the same, for some files only |
| same as normal | the normal build already behaves this way |
| did not configure, did not build | comes with the first error |
| not compared | for `other-library`: no test passes with Clang and libstdc++ |
| not available | a compiler, LLD or a CPU feature is missing, or GCC builds the project with `-flto`, which LLD can't link |

Exit codes: `0` nothing found, `1` at least one difference, `2` the check could not run. With `--strict` the code is `3` if nothing was found but something went unchecked.

A difference is not always a bug in your program. The test itself may be too strict or lean on the same assumption.

## Which file it is

A test can be made of hundreds of files. For a finding, the tool takes a copy of the normal build, puts object files of the changed build into it, links again and runs the test. It halves the set of changed files until as few as possible are left.

A file is only named if the test fails every time with this file alone changed, and passes every time with all the others changed. The line in the report can look like this:

| After "source file behind it" | Meaning |
|---|---|
| `src/parse.cpp` | this file, or a header that it includes, or an inline function of a module that it imports. If several files use the same inline function, the linker keeps one copy, so the file that is named may only be the first user of the header |
| `src/a.cpp + src/b.cpp` | the test fails only if both are changed |
| `src/a.cpp, src/b.cpp` | each of them is enough, so there may be two mistakes, or one in a header |
| `src/a.cpp in mylib` | the project compiles this file more than once, and it is the one in the target `mylib` |
| not found, because ... | the check above did not work out. Often the cause is not in an object file, but in a file that CMake or a script writes |

This works for `unsigned-char`, `stack-pattern`, `fused-math`, `other-compiler` and `no-asserts`. `dirty-heap` and `reverse-init` don't change object files. There is no search for `other-library` either: functions with a `std::string` or `std::vector` among their parameters have other names there, so object files of the two builds can't be linked together. Assembler files and languages other than C and C++ are not searched.

The search links and runs the test again about ten to twenty times for each finding, and a test that hangs has to run into its limit in about half of them. After ten minutes for one setting it stops. `--search-time` sets another limit in seconds, and 0 turns the search off.

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## GitHub Action

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/action-light.webp"><img align="right" width="110" src="docs/images/art/action-dark.webp" alt=""></picture>

```yaml
runs-on: ubuntu-24.04  # or ubuntu-24.04-arm
steps:
  - uses: actions/checkout@v5
  - uses: Revengesuzuki/rsOtherBuild@v3.1.0
    with:
      cmake-args: |
        -DMYLIB_TESTS=ON
```

The job fails if there is a finding, and the result appears in the job summary. The inputs `source`, `only`, `skip` and `options` match the command line, and the outputs are `findings` and `report`, the path of the JSON file. For `other-library`, install `libc++-dev` and `libc++abi-dev` in a step before it, and for `other-machine` `qemu-user-static` and `g++-aarch64-linux-gnu`, or `g++-x86-64-linux-gnu` on an ARM runner. Without them those settings are listed as not available. [rsOtherBuild-example](https://github.com/Revengesuzuki/rsOtherBuild-example) is a small project that uses it.

## On another machine

`unsigned-char` and `fused-math` each imitate one property of ARM. `other-machine` has all of them that an emulator can show. A few examples, with the same source and the same compiler version:

| | x86-64 | ARM |
|---|---|---|
| `(int)1e10`, with the number not known to the compiler | -2147483648 | 2147483647 |
| `(int)NAN`, the same way | -2147483648 | 0 |
| bits of precision in a `long double` | 64 | 113 |

The standard leaves the first two undefined and the third one open.

An emulator has mistakes and gaps of its own, and a project can do something else when it is built for another machine. So before a test is reported, the tool builds the project once more for the machine it runs on, again as a cross build, and runs the test there in QEMU as well. If it fails there too, it is listed as "beyond the emulator" and not counted.

If the same test also fails with another setting, for example with `unsigned-char`, the report says so. That is probably the reason then, and that setting also looks for the source file. For `other-machine` there is no such search, because object files for two kinds of machine can't be linked together.

What to expect:

- A library that your project does not build itself has to be installed for the other machine too. Without it the project does not configure, or the tests that need it are listed and not counted. The same goes for assembler code that exists for one machine only.
- Tests that start other programs of the project need an entry for QEMU in the kernel's `binfmt_misc`. On an ordinary Ubuntu the package `qemu-user-static` makes one, in a container it is often missing. Without it such a test is listed as "not emulated" and not counted if it fails.
- Some projects leave out their tests when they are built for another machine. The report gives the number that did not run.
- A test that fails in a program with `-fsanitize=undefined` or `-fsanitize=vptr` is listed and not counted. Ubuntu links the C++ library for cross compilers in another way than the one of a real ARM machine, and such a program then never gets past its first check. This also hides a failure with another cause.
- The cross compiler is found by its name, `aarch64-linux-gnu-g++` or `x86_64-linux-gnu-g++`, with or without a version behind it. There is no option to name another one.
- QEMU does not show what a weaker order of memory accesses does to a program with threads. An x86-64 processor keeps ARM code in a stricter order than ARM itself would. For that you need a real ARM machine.

## What it can't see

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/limits-light.webp"><img align="right" width="110" src="docs/images/art/limits-dark.webp" alt=""></picture>

- Code your tests don't run.
- Libraries that are already compiled. Only code built by your CMake project changes. If such a library passes `char` values back and forth, `unsigned-char` can break a test that is fine on a real ARM system.
- Fortran and other languages. Only C and C++ files get the flags.
- Flags inside the source, such as `#pragma` lines and function attributes.
- Which of the many differences between GCC and Clang made a test fail.

Tests that share files should not run at the same time, so the tool runs one test at a time unless you pass `--test-jobs`.

## How often it is wrong

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/measured-light.webp"><img align="right" width="110" src="docs/images/art/measured-dark.webp" alt=""></picture>

What it misses was tried on two lists of projects that had once fixed a mistake of this kind. Version 0.2.0 found 6 of 16 mistakes, version 0.3.0 found 5 of 16 others. It is good at the sign of `char`, with 8 of 9. It is poor at tests that compare floating point numbers too strictly, with 3 of 15: most of those pass with fused arithmetic too.

What it reports for no reason was tried on projects picked by a fixed rule. In the first 12, version 0.5.0 reported 21 differences. 20 were false and had one cause, a program that LLD could not link. The cause of the last one was not found. In the next 13, version 0.6.0 reported two. One was a mistake with the sign of `char`, the other was false, because a program did not find its library. Neither of these two known causes is counted any more.

Ten more projects put their programs into their source folder. Version 0.7.0 reported one difference there, again a mistake with the sign of `char`. A mistake planted in all ten was missed in two of them for reasons that are fixed in version 0.8.0.

Before its release, version 0.8.0 was tried on 13 projects from GitHub, most of them with compiler flags of their own. It reported one difference, a settings object with members nobody had set. A planted mistake was reported by every test that could show it. Three more projects could not be checked for reasons that lay in the tool, and can be now.

The search for the source file was tried in 11 projects from GitHub with 41 mistakes planted at random places. 40 were reported, by 78 tests in all, and the right file was named each time, or a file that includes the right header. Those mistakes stop the program at once. Later, 47 that only make a function return a wrong value were tried in 14 projects, all on ARM. All were reported, by 139 tests. The right file was named for 138 of them, and none for one test, which was made of 43 files that use the same wrong header.

`other-library` was tried in 9 projects with 24 planted mistakes that depend on the library. 21 were reported. The other three were in tests that did not build with Clang, and were listed as not compared. 9 mistakes that depend on the compiler were not blamed on the library. 12 projects without a planted mistake had no difference.

`other-machine` was tried in 9 projects with 35 planted mistakes that depend on the machine, all on x86-64. All were reported. 12 mistakes that depend on the emulator were not blamed on the machine. In 17 projects without a planted mistake, the first version had two false findings with one cause, a test program built with `-fsanitize=undefined`. Such tests are not counted any more.

[PLAN.md](PLAN.md) has the details of these trials and the measurements behind the choices made here.

## License

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/license-light.webp"><img align="right" width="110" src="docs/images/art/license-dark.webp" alt=""></picture>

GPL-3.0-or-later, with the attribution terms in [NOTICE](NOTICE).
