# Plan

rsOtherBuild builds a CMake project several times, each time with one compiler choice changed, and runs the project's own CTest suite in every build. It reports tests that pass in the normal build and fail under one of the other choices, together with the name of that choice.

First release target: 10 January 2027. Final release: 23 January 2027.

## What changes between builds

| Setting | What it does | Needs a rebuild |
|---|---|---|
| `dirty-heap` | glibc fills memory from `malloc` with a byte that is not zero | no |
| `unsigned-char` (on ARM `signed-char`) | plain `char` gets the other sign | yes |
| `stack-pattern` | local variables without an initial value hold a pattern | yes |
| `fused-math` (on ARM `split-math`) | `a*b+c` may be computed with a single rounding, or on ARM never is | yes |
| `other-compiler` | Clang in place of GCC, or GCC in place of Clang | yes |
| `other-library` | the C++ library libc++ in place of libstdc++, both with Clang | yes |
| `reverse-init` | globals in different source files are set up in the opposite order | yes |
| `no-asserts` | `assert` is compiled out, as in a CMake release build | yes |
| `other-machine` | built for ARM on x86-64 or the other way round, and run in QEMU | yes |

The standard leaves four of these to the compiler: the sign of `char`, fused arithmetic, the order in which arguments are evaluated, and the order in which globals in different files are set up. The two memory settings expose reads of memory nobody wrote, which the standard does not allow in the first place.

`-O0` and `-O3` are left out. In the trial they produced two differences, and both were false: one slow test hit the time limit and one test was unsteady.

## Rules for a finding

1. The normal build runs its tests twice. A test that does not pass both times is left out of the comparison and listed.
2. A test that differs under a setting is run three more times, alone, in both builds. It counts only if the normal build passes every time and the other build fails every time.
3. A test that finishes quickly in the normal build and runs into the time limit every time under a setting is reported as a hang. A test that was already slow is reported as too slow, which is not a finding.
4. If the project's own flags come later on the command line and cancel a setting, the setting is reported as not applied.
5. A setting that does not configure or build is reported as such, with the first error.
6. A file that compiles normally and stops the build under `unsigned-char` or `signed-char` is a finding. Under other settings a failed build is only mentioned.
7. Flags that the user passes come after the flags of a setting, so they win.
8. Anything that was not checked is never called passed.
9. A test that fails where part of the setting's build is missing is listed and not counted, unless it passes in a copy of the normal build that lacks the same files. A test that ends with SIGKILL, or whose program finds no shared library, is not counted either. Under `other-library`, neither is one whose program loads both libraries.
10. Under `other-machine`, a test counts only if it also passes three times in a cross build for the machine at hand, run in QEMU. If the system can't start programs of the other machine, a test that starts another program is not counted. Neither is one whose program has the checks of `-fsanitize=vptr`.

The exit code is 1 when there is at least one finding.

## The trial behind this plan

Measured on 25 December 2026 with a throwaway script, on x86-64 Linux with GCC 13.3 and Clang 18.1.

- 118 open source projects, 3,620 tests that passed in the normal build.
- 26 projects were picked by hand, 92 by a fixed search rule. The last 52 of those were numerical projects with no ARM job in their CI. Their lists were fixed before the first finding.
- 3 projects had a real problem in their current version. Each one was traced to a cause, and the failing tests passed once that cause was taken away. All three came from the last group of 52.
- One problem was in library code. The other two were in tests.
- 3 false alarms, all among the first 66 projects: the two from `-O0` above, and one build failure caused by the script passing flags through the wrong CMake variable.
- Building and testing every setting took 6.4 times as long as one normal build and test run.

The projects and their problems are not named here. Their owners have not been told yet.

The three problems were to be run again with version 0.2.0. That was skipped, because the trial data was not available any more where the tool is developed.

### What the trial does not show

- Most candidates could not be used. In the last group, 113 of 169 listed projects failed to configure, were too slow, or had no passing test, and 3 were not reached.
- 3 out of 52 is a small number. The true rate for similar projects could be well below or above it.
- The first 66 projects were tested without a check that the project had not cancelled a setting. A later check found several where a setting reached only some files, and one where Clang was not used at all.
- Only x86-64 Linux was measured. Two of the three problems were also reproduced in an ARM build under emulation.

## The tool against the script

On 26 December 2026 version 0.1.0 was run on 53 projects: the last group above and one from the first. For each project and setting, the tests it reported were compared with the ones the script had found.

- All 318 results agree: the same 3 problems in the same tests, and nothing else.
- In one project the normal build has one passing test fewer than under the script. That test only exists when `NDEBUG` is defined, and the tool leaves it undefined.
- A complete run took 5.9 times as long as the normal build with its two test runs.
- The match shows that the tool does what the script did. It does not show that either of them sees every problem.

## Version 0.2.0 on other projects

On 26 December 2026 the tool ran on 23 open source C and C++ projects, picked by hand for having a CMake test suite and building in minutes. It reported no difference in any of them. The list of the first trial was not at hand, so some projects may be in both. With a rate like the 3 in 118 of the first trial, 23 projects without a finding are nothing unusual.

- 20 projects were checked in full. The report named the gaps in the other three. In one, a warning that only Clang has was turned into an error, and 108 of 189 tests did not run with `other-compiler`. The other two use `-ffp-contract=off` themselves, one everywhere and one in 44 of 64 files.
- 8 projects ran five times: plain, with `--fast`, with `--ccache` twice, and with both. The results agree. One comparison did not at first: `--fast` counted programs that a test had left in the build folder as not linked by LLD. That is fixed and has a test.

| Mode | Time, plain run = 100% | Times the normal build and its tests |
|---|---|---|
| plain | 100% | 5.3 |
| `--ccache`, empty cache | 84% | 4.4 |
| `--ccache`, second run | 27% | 1.4 |
| `--fast` | 52% | 2.7 |
| `--fast --ccache`, empty cache | 51% | 2.7 |

With an empty cache only `reverse-init` gains from ccache, because the other settings change the compiler flags and so miss the cache. `--fast` already folds `reverse-init` into the shared build, which leaves ccache nothing to save.

## Known bugs, before and after their fix

Version 0.2.0 found nothing in 23 projects, which does not show that it finds real mistakes. This trial asks that directly: does it report bugs that others have already found and fixed? The rule and the predictions below were written on 26 December 2026, before the first project was built.

### Where the bugs come from

Debian keeps every version of its packages, with a changelog that says why a change was made and with most changes as separate patches. All 3,386 source packages in Debian unstable that build with CMake were searched, in their changelogs and patches, for fixed words about the sign of `char`, fused or imprecise arithmetic, unset memory, evaluation and initialisation order, `NDEBUG`, optimisation and Clang.

An entry is on the list if

1. it says that a build or a test failed, or that a program misbehaved, on another architecture, compiler or compiler flag,
2. the change is one patch or one flag that can be taken out on its own,
3. it is about something other than 32-bit x86 arithmetic, byte order, 32-bit words, timing or a mere warning,
4. the source archive is small enough to build here.

The matches were read by hand and 28 entries from 28 projects were taken. More would qualify, mostly large desktop programs. The list was fixed before measuring. Names stay out of this file, but the SHA-256 of the list is `5bc804b288c4f903f1cb7159f1d7ca9b94980024e78197f39398664ded6078c3`.

### How it is measured

Each project is taken in the version of the entry. "Before" is that version without the one patch or flag, "after" is with it. Both are checked with every setting on x86-64 with GCC 13 and Clang 18. Libraries come from Ubuntu 24.04.

A project is left out, with the reason counted, if it does not configure or build here, has no CTest suite, or if the test in question does not pass in the normal build. Old code may get flags that only let a newer compiler accept it. Such a flag is given to both versions.

- Caught: "before" has a finding that "after" does not have, in the test or for the cause that the entry names. If the fix is a flag that cancels the setting, "not applied" counts as gone.
- Named: the report shows the problem for the right setting, but not as a finding. A build that fails only under that setting is such a case.
- Missed: anything else.

### Predictions

| Kind | Entries | Prediction |
|---|---|---|
| sign of `char` | 10 | 6 caught, 3 named because they fail to build, 1 missed because no test starts the program |
| arithmetic | 10 | caught if usable, though a tolerance raised for some other machine may not show here |
| unset memory | 2 | caught |
| optimisation | 4 | missed, there is no setting for it |
| assertions switched off | 2 | missed, there is no setting for it |

If nothing is caught, that is the result and the rule stays as it is.

### Result with version 0.2.0

16 of the 28 projects could be used. All runs used `--fast`.

| Kind | Used | Caught | Found before and after the fix | Missed |
|---|---|---|---|---|
| sign of `char` | 6 | 5 | 1 | 0 |
| arithmetic | 5 | 1 | 2 | 2 |
| unset memory | 2 | 0 | 0 | 2 |
| optimisation | 1 | 0 | 0 | 1 |
| assertions switched off | 2 | 0 | 0 | 2 |
| all | 16 | 6 | 3 | 7 |

So the tool caught 6 known bugs, each in the test that the entry is about. The prediction was too high for arithmetic and unset memory. It was too low for one of the build failures, where failing tests gave the bug away.

Found before and after the fix, and therefore not counted as caught:

- The changelog of the next version of one project says that the fix had not worked, and the tool said the same. With the later fix the finding is gone.
- One project raised a tolerance, but not far enough for fused arithmetic on x86-64.
- One fix is a compiler flag given from outside. The tool put its own flag after it and so undid the fix. That was a mistake in the tool.

Missed:

- Three fixes help a machine that was not there. Two raise a tolerance or change a flag for one other architecture only, and one bug needs 32-bit integers.
- One entry is about a compiler version, and its tests already use every instruction of the CPU, so `fused-math` had nothing to add. The report said so.
- One is about memory whose lifetime has ended. It has no visible effect with the compilers used here.
- Two are about builds without asserts, for which there was no setting.

Left out, 12:

| Reason | Projects |
|---|---|
| no CTest suite, or the test in question is not part of it | 5 |
| tests need a build target of their own, which the tool could not build | 3 |
| does not compile with current libraries | 1 |
| no CMake files in the archive | 1 |
| more than 15 minutes for one build | 1 |
| the test in question already fails in the normal build | 1 |

Three projects also showed differences that have nothing to do with their entry and that are the same before and after. They are not named here and nobody was told.

### What changed because of it

Each change started with a test that failed.

- `no-asserts` is a new setting. It catches one of the two missed entries: a test failed because work was done inside an `assert`. It never shares a build with `--fast`, because without asserts the tests would no longer notice the other settings.
- `--target` builds a separate test target, and the tool says so when test programs are missing. One of the three projects above was then checked in full and showed no difference: its fix raises a tolerance for 32-bit ARM. Another takes so long to build that it was not finished, and the third was not tried again.
- The user's own flags come last now. The entry fixed by a flag is reported as "not applied" after the fix, which makes it caught.
- A build that fails only where `char` has the other sign counts as a finding.
- The report gives the reason when a test dies, such as SEGFAULT. Some of the findings above had no output at all.

With these changes 8 of the 16 are caught. That number is not a blind result, since the changes were made after looking at these projects.

A setting for `-O0` or `-O3` was not added. The two entries about optimisation were also built by hand with both, and nothing changed.

## A second list, with version 0.3.0

The 8 of 16 above were counted after looking at the projects. This list has only new entries, so its first result is blind again. Rule and predictions were written on 26 December 2026, before any of these projects was built.

The source is the same: Debian's package history. This time packages of the five Debian releases from 10 to unstable were searched, 3,802 that build with CMake, without the 28 of the first list. The fixed words are the same, with four more searches: entries that name a 64-bit architecture other than x86-64 together with a failing test, `-ffp-contract` or `-fsigned-char` in the build rules, patches that turn an exact comparison in a test into one with a tolerance, and patches that turn `char` into `signed char` or `int`.

An entry is on the list if

1. it says that a build or a test failed, or that a program misbehaved, on another architecture, compiler or compiler flag, or it takes out an exact floating point comparison, a read of unset memory or undefined behaviour,
2. the change is one patch or one flag that can be taken out on its own,
3. it is about something other than 32-bit x86 arithmetic, byte order, 32-bit words, timing or a mere warning,
4. the CMake files register tests with CTest and the libraries it needs are in Ubuntu 24.04, going by the source and the package lists and not by a trial build.

The fourth point is new, because the lack of a CTest suite cost the first list five entries. The matches were again read by hand. 23 entries from 22 projects were taken. The SHA-256 of the list is `3459bdfc5a53b6e226f8f03b547e998b85723c8fb03318e594b27fdf37412510`.

Measuring works as before, with `--fast`. The words caught, named and missed keep their meaning. A helper package that Ubuntu lacks and that holds only CMake files is taken from Debian.

| Kind | Entries | Prediction |
|---|---|---|
| sign of `char` | 3 | 3 caught |
| arithmetic | 13 | 11 caught, 2 missed because the raised tolerance names no machine |
| unset memory | 2 | 1 caught, 1 missed because only a memory checker had noticed it |
| undefined behaviour and optimisation | 4 | missed, there is no setting for it |
| asserts | 1 | missed, the normal build is the one that breaks |

No entry was found about the order of arguments or of globals, so this list says nothing about `other-compiler` and `reverse-init`.

### Result of the second list

14 of the 23 entries could be used at first. Three were measured later and have their own section below. "Used" and "caught" are for version 0.3.0 as it was released.

| Kind | Used | Caught | Missed |
|---|---|---|---|
| sign of `char` | 3 | 3 | 0 |
| arithmetic | 9 | 2 | 7 |
| unset memory | 1 | 0 | 1 |
| undefined behaviour and optimisation | 1 | 0 | 1 |
| all | 14 | 5 | 9 |

All five are in the test or file that the entry is about, and all five are gone after the fix. Two of the three `char` entries were caught as files that no longer compile, which version 0.2.0 would not have counted.

The prediction for arithmetic was far too high, as it was for the first list. Over both lists the tool caught 8 of 9 `char` entries and 3 of 14 arithmetic ones.

Missed:

- Six arithmetic entries relax an exact comparison, a tolerance or an expected text, or switch such a test off. The tests pass here with fused arithmetic as well, before the fix and without it. Two of the six had been predicted as missed. Whatever made them fail elsewhere was something other than fusing, or a machine this trial does not have.
- One arithmetic entry was never checked, because the project switches testing on in a subfolder and version 0.3.0 said that there were no tests.
- The unset memory is read when a text can't be parsed. No test of the project does that. The failure had shown up in another project that uses it.
- The undefined behaviour has no visible effect with the compilers used here.

Left out, 6:

| Reason | Entries |
|---|---|
| the test in question already fails in the normal build | 2 |
| the test in question, or the whole project, does not compile with current libraries | 2 |
| needs another version of a library than Ubuntu 24.04 has | 1 |
| registers no tests with CTest after all | 1 |

Three more were not measured, because the disk filled up when it was their turn: two about arithmetic and one about unset memory.

Three things differ from the plan. In four projects a few lines of source or CMake were changed as well, the same way in both versions, because flags were not enough for the new compiler: `-Werror` and `-ansi` were taken out, the C++ standard was raised, a missing `#include` was added, and one type conversion was written out. "After" was only run where "before" had a finding, since nothing else can count as caught. And the largest project was checked with `fused-math` alone, the setting its entry is about, because one build takes about 18 minutes. Its two finished trees and a half-finished one took 47 GB.

One project also showed a difference that has nothing to do with its entry and is the same before and after. It is not named here and nobody was told.

### The three left over

They were measured on 27 December 2026, again with version 0.3.0 and only under the settings their entries are about. None of them was caught.

- Arithmetic: 459 tests were compared under `fused-math`, among them the two that the entry is about. All pass before the fix. Predicted as caught, so another miss. Part of the code behind those two is Fortran, which the tool leaves as it is. Built by hand with the same flags for Fortran, they pass as well.
- Unset memory: 126 tests were compared under `dirty-heap` and `stack-pattern` without a difference. The test does read a variable that nobody set, but it only asks whether the value differs from one particular number. Any pattern does. Predicted as missed. One missing `#include` was added in both versions.
- Arithmetic: left out, because the project does not compile with the library version in Ubuntu 24.04.

That makes 16 used, 5 caught and 11 missed for the second list, and 7 left out. Over both lists it is 3 of 15 for arithmetic and 0 of 4 for unset memory. With the changes of version 0.4.0 below it is 6 of 16.

### What changed because of it

Both changes started with a test that failed.

- The tool finds the folder that `ctest` has to start from when a project calls `enable_testing()` only further down. The entry that was never checked is then caught, by `other-compiler`: the test compared numbers that belong to different inputs. That made 6 of the first 14, which is not a blind number.
- A test that fails in the normal build and passes under a setting is named. One entry was about a test that only works without asserts, and version 0.3.0 had nothing to say about that kind of mistake. In that project itself the test also fails without asserts here, because of something else, so the change is only shown by the tool's own tests.

Nothing was added for the missed arithmetic entries. No flag is known that would make those tests fail on x86-64.

## False findings, with version 0.5.0

The two lists above ask what the tool misses. This trial asks how often it reports something that is not there. The rule and the prediction were written on 27 December 2026, before any of these projects was built.

### Which projects

The projects are source packages of Ubuntu 24.04, taken by rule and not by hand. A package is a candidate if it builds with CMake, has at most 12 build dependencies and an archive of at most 3 MB, and needs no desktop, GPU, Python, Java or MPI packages. That leaves 793. Another 41 went out because an earlier trial had used them or their names appear in its notes. The list of the first trial is only partly preserved, so an overlap can't be ruled out completely.

The candidates were put in the order of the SHA-256 of `rsOtherBuild 0.5.0 ` followed by the package name. The first 30 with a `CMakeLists.txt` at the top and a call to `add_test` or a `discover_tests` function make up the list. Its SHA-256 is `d86e6d02815603d78e4f8797b3ea6776ddc09357bbda685fa15dbd1c097baa55`.

Every option of the top `CMakeLists.txt` with TEST in its name is switched on. If the project does not configure that way, it gets a second try without options. A project is left out, with the reason counted, if it still does not configure, if no test passes twice, or if the normal build and its two test runs take more than 8 minutes on two cores. The list is worked through until 12 projects have been checked. If it ends with fewer than 8, it goes on in the same order.

### What counts as false

All seven settings run, without `--fast`. Every finding is traced to its cause by hand. It is false if

1. the test also fails in a fresh normal build, or passes under the setting in a fresh build,
2. the cause is the tool or the machine: a time limit, the load, the disk, the memory, the name or place of the build folder, or a flag the setting should not have changed,
3. the cause is a library that was compiled before, so that a machine of the other kind would not have the problem.

It is right if the project or its test leans on something the compiler may choose, reads memory nobody wrote, or works inside an `assert`. A test that is too strict counts as right, because the README says so. A finding whose cause stays unknown is counted on its own and not as right.

A wrong statement in the report without a finding, such as "no difference" where a setting never reached the code, is counted separately. Time and the most disk space in use at once are noted for each project.

### Prediction

Between 0 and 3 findings in all, none of them false. Most of these packages are also built for 64-bit ARM, where `char` is unsigned and arithmetic is fused, so most mistakes of that kind should be gone already.

### Result

12 of the 30 projects could be used, with 310 tests that pass twice.

| Left out because | Projects |
|---|---|
| no test is registered with CTest, with the options or without | 12 |
| it does not configure | 3 |
| the normal build is too slow | 2 |
| no test passes twice | 1 |

In 10 projects there was no finding. The other two had 21:

- 20 false ones in one project, all with `reverse-init` and all from one cause. The project uses `-flto`, and LLD can't link what GCC makes with it, so the program was never built. The tests are shell scripts that start this program. They ran, did not find it and failed three times out of three.
- 1 with `other-compiler` whose cause stays unknown. A comparison of rounded numbers fails with Clang 18, 19 and 20 where AVX-512 is on, and passes with GCC. The address and undefined behaviour checkers say nothing, and the same steps written out by hand give the right result with Clang. The failure is real, but it was not settled whether the project or the compiler is to blame.

The prediction said that nothing would be false, and it was wrong.

No wrong statement turned up in the reports. That was only checked by reading them and by the number of files each setting had reached. Three settings were "same as normal" and rightly so: two projects build with `-march=native`, one defines `NDEBUG` itself.

A run took between 7 seconds and 26 minutes, half of them less than 5, and in the middle 5.7 times as long as the normal build with its two test runs. The most disk space in use at once was between 2 MB and 1.2 GB. The machine had other work to do at the same time, so the times are only good for a rough idea.

One option was written in capital letters and the script that switches options on missed it. That project was run again the way the rule says.

### Other causes of the same kind

After that, the ways in which a build or a test can go wrong without a fault in the code were tried on purpose with version 0.5.0.

| What went wrong | Version 0.5.0 | Now |
|---|---|---|
| a program could not be built, a test that starts it fails | finding | listed, not counted |
| `--build-timeout` stopped the build, a test misses a file | finding, and no reason given | listed, not counted, with the reason |
| memory runs out because `dirty-heap` fills a block the test never touched | finding | listed as killed, not counted |
| the disk is full while the tests run | not counted, because the repeats in the normal build fail too | the same |

The memory case was a program that asks for 600 MB, run with a limit of 400 MB.

### What changed because of it

Each change started with a test that failed.

- A failing test is not counted if part of that setting's build is missing. This also hides a right finding if another file of the project does not compile with the setting. It is still listed.
- `reverse-init` is "not available" if GCC builds everything with `-flto`.
- A test ended by SIGKILL is not counted.
- When the normal build has errors too, the report names the first error that is new under the setting.

Version 0.6.0 ran again on 10 of the 12 projects. The 20 false findings are gone, the one without an explanation is still there, and the other eight have none as before. This is not a blind result.

## False findings again, with version 0.6.0

Version 0.6.0 was changed after looking at the 12 projects above, so its result on them is not blind. This trial goes on in the same order where the list of 30 ended. Rule and prediction were written on 27 December 2026, before any of these projects was built.

The next 45 projects that fit the rule are fixed. The SHA-256 of their list is `b279206ac355590b9a49734f82a40d349754489413e3476b1e2a815af3d96117`. They are worked through until 12 have been checked. Everything else stays as it was: the options, the limit of 8 minutes, what counts as false, and all seven settings without `--fast`. The script that switches options on now reads `option` in capital letters too.

Tests that are listed as "missing parts" or "killed" are traced as well. For each of them it is noted whether a right finding was hidden.

### Prediction

Between 0 and 3 findings, and none of them false. If one is false, its cause will be a new one. One or two projects will have a setting whose build is incomplete, most likely under `other-compiler`, and no right finding will be hidden there.

### Result

33 of the 45 projects were looked at before 12 had been checked. 13 are counted here, with 222 tests that pass twice. One of them had been left out by mistake, because a library was missing on the machine, and was made up for at the end.

| Left out because | Projects |
|---|---|
| no test is registered with CTest, with the options or without | 15 |
| it does not configure | 3 |
| the normal build is too slow | 1 |
| no test passes twice | 1 |

11 projects had no finding. The other two had one each:

- One is right. With `unsigned-char` a test hangs. The project has a type for signed bytes that is a plain `char`. In a copy where that type is `signed char`, the test passes under the setting.
- One is false. With `other-compiler` a program does not start, because a shared library is not found. The project builds its programs without a search path for its own library, and 120 of its 121 tests fail in the normal build for that reason. This one passes there because it does not use the library and GCC on Ubuntu leaves out what is not used. Clang does not.

So the prediction was wrong again about "none of them false", and right that the cause would be a new one.

Two statements in the reports were wrong without a finding:

- `reverse-init` said "no difference" for a project that links nothing.
- `fused-math` was "not applied" in a project that builds without optimisation, which is true, but the report blamed `-std=c++11`.

Two projects had an incomplete build with `other-compiler`. No test was listed as "missing parts" or "killed", so nothing right was hidden.

A run took between 36 seconds and 22 minutes, and in the middle 7 times as long as the normal build with its two test runs. The most disk space in use at once was between 2 MB and 1.7 GB.

Version 0.7.0 ran again on 12 of the 13 projects, one of them with the two settings in question only. The right finding is still there, the false one is listed as "not started", and the other ten have none as before. This is not a blind result.

A mistake in the script first counted the whole run against the limit of 8 minutes instead of the normal build. The four projects it had left out for that reason ran again. Three of them could be used.

### When part of the build is missing

Since version 0.6.0 a failing test was not counted if part of that setting's build was missing. That also hides right findings. The question was whether some of them can be told apart safely.

Looking at the program of the test is not enough, because a script can start other programs. So the tool tries it out. It copies the normal build, leaves out every file that the other build lacks, and runs the whole suite there. A test that still passes, in the suite and three more times on its own, does not need the missing files. It fails because of the setting, and it counts.

Three things would make that wrong, and each has a test:

- A test reads what an earlier test left behind. The whole suite runs in the copy, so the earlier test fails there too.
- A build that was stopped by a time limit, a full disk or a crash can hold files that are half written. Nothing is concluded then.
- A test starts a build of its own and makes the missing files in the copy. Nothing is concluded then either.

This was measured on eight projects from both lists. The "other compiler" was GCC again, behind a script that refused one source file, a different one each time. Nothing else differed, so every finding would have been false. In 47 such builds 126 tests failed because of the gap, 110 of them scripts that start one program. None was counted. The first version of the change did count one test in one project, in all 8 builds that were tried. That test installs the project first, which is how the third point got on the list.

The other direction was tried on two more projects. One file was refused, and the script also made a few other programs end as soon as they start. 15 tests failed because of that, 7 of them scripts. All 15 were counted. With version 0.6.0 none of them would have been.

One way to be wrong was left: a build step that fails but still leaves a finished file with the wrong content. It was tried on 27 December 2026 with version 0.7.0, on three such steps that go wrong with the other compiler. One stops half way through a file, one does the same and hides its failure, one spoils a program after it was linked. All three tests were counted, and all three findings were false.

Version 0.8.0 treats such files like missing ones. These are the files that a failed step should have made, and every file of data that differs from the one in the normal build by more than the name of the build folder. All three tests are now listed and not counted. A test in the same project that goes wrong because of the setting is still counted, and so are 6 of 6 such tests in one of the projects above. The price: if a file of data differs because of the setting itself and a test fails because of that, it is not counted either where the build has gaps.

What is still left is a step that spoils a program or a library and hides its failure. Programs always differ between two builds, so this can't be seen from outside.

### What else changed

All of this started with a test that failed.

- A test whose program can't start because a shared library is not found is listed as "not started" and not counted.
- `reverse-init` is "not applied" if nothing is linked, and `fused-math` names missing optimisation as the reason.
- While the wrong statements were looked into, a worse one turned up. If a project puts its programs into its source folder, each build overwrites the programs of the last one. The repeats of the normal build then ran the wrong program, so a right finding was called unsteady. A program that did not build was replaced by an older one, and its test was counted as passed. None of the 75 projects of the two lists does this in its top `CMakeLists.txt`. Each build now gets its own copy of the source folder in that case.
- The message about missing tests names the project's options for tests that are off.

## Programs in the source folder, with version 0.7.0

Version 0.7.0 gives each build its own copy of the source if a project puts its programs there. So far that was only shown on the small projects of the test suite and on one project whose setting was changed for it. Rule, measure and prediction were written on 27 December 2026, before any of these projects was built.

### Which projects

Of 945 CMake packages in Ubuntu 24.04 with an archive of at most 10 MB, four put something they build into the source folder and also register tests. That is too few, so the projects come from GitHub's code search: `CMakeLists.txt` files that contain `add_test` and set `RUNTIME_OUTPUT_DIRECTORY` to a source folder, first five pages, and the same for `EXECUTABLE_OUTPUT_PATH`, first two pages. That gave 141 projects.

A project stays if it has a `CMakeLists.txt` at the top, at most 100 MB of files, and both lines outside of comments. 69 do. They are put in the order of the SHA-256 of `rsOtherBuild 0.7.0 ` followed by owner and name, each at the commit of that day. The SHA-256 of the list is `e9fc75101399f89547e7b37f04f2c6fe7e175d9589ad2000934b17a2807b29e0`.

Test options are switched on as in the trials above, and the reasons to leave a project out are the same. A project for which the tool makes no copies is counted on its own, because it does not show anything here. The list is worked through until 10 projects have been checked with copies. If it ends before that, the number is what it is.

### What is measured

1. Findings are traced to their cause and called right, false or unknown, as above.
2. Nothing in the original source folder may change after the normal build that finds the programs there. Every file that is new or has a later time is a failure.
3. Each build has to use its own programs. The programs in the copy for `other-compiler` have to come from Clang, those of the normal build must not.
4. A mistake is planted, to see whether it is found: every source file gets a start-up function that ends the program if `char` is unsigned. Each test that starts a program of the project then has to be reported under `unsigned-char`. Versions 0.6.0 and 0.7.0 are both run on this.

### Prediction

About one in four projects can be used, the rest does not configure or has no test that passes. Points 2 and 3 hold everywhere. Version 0.7.0 finds the planted mistake in every test that starts a program of the project, and version 0.6.0 finds it nowhere. Between 0 and 4 findings without the plant, at most one of them false.

### Result

40 of the 69 projects were looked at before 10 had been checked with copies, with 143 tests that pass twice. Two more could be checked but got no copies. The rest was left out: 19 do not configure, 7 have no test that passes twice, 2 are too slow.

1. **Findings:** one, and it is right. With `unsigned-char` a test fails, because the project keeps -1 as "missing" in a plain `char`. The test says so itself, it counts no missing values any more.
2. **Source folder:** in none of the ten did anything change after the first normal build.
3. **Own programs:** true for every program that CMake builds. In one project a Python script builds two modules with a compiler it picks itself, and `other-compiler` does not reach those. The number of tests that pass in the copies was compared with an ordinary build in place for nine projects, five of the seven without a passing test among them. It was the same every time.
4. **Planted mistake:**

| Project | Tests | 0.6.0 | 0.7.0 | 0.8.0 |
|---|---|---|---|---|
| 1 | 2 | 0 | 2 | 2 |
| 2 | 1 | 0 | 1 | 1 |
| 3 | 6 | 4 | 6 | 6 |
| 4 | 11 | 0 | 0 | 11 |
| 5 | 54 | 0 | 54 | 54 |
| 6 | 19 | 0 | 14 | not run |
| 7 | 2 | 0 | 2 | 2 |
| 8 | 45 | not run | 36 | 45 |
| 9 | 2 | 0 | 1 | 1 |
| 10 | 1 | 0 | 1 | not run |

In project 6 three of the five missing tests only use the Python modules, and the other two are scripts that go on when a program crashes. In project 9 the missing test builds the project anew with flags of its own. So version 0.7.0 missed the mistake for two reasons that are its own:

- Project 4 overwrites `CMAKE_CXX_FLAGS` and chooses the build type `Debug` whatever it is asked for. The flags of four settings got lost, and the report said "not applied".
- In project 8 some tests use up a file that another test makes, and name that test under `DEPENDS`. CTest does not run it along when a test is repeated alone. So nine tests failed in the normal build too and were called unsteady.

Both are fixed in version 0.8.0, each after a test that failed. Its column is not a blind result. Without the plant, version 0.8.0 ran again on eight of the ten and reports the one right finding and nothing else.

The plant had to be changed once. At first it also stopped small programs that CMake or a configure script runs to try out the compiler, so projects 5 and 8 could not be built with it. The numbers for these two are from the second plant.

The prediction was right about the number of projects, about point 2 and about the findings. It was wrong about the plant in both directions. Version 0.7.0 did not find it everywhere, and version 0.6.0 did find it in four tests of project 3, whose programs are not in the source folder.

## Projects with flags of their own, with version 0.8.0

Two changes of version 0.8.0 came from one project each: settings also reach a project that overwrites `CMAKE_CXX_FLAGS` and picks its own build type, and tests named under `DEPENDS` run along when a test is repeated. This trial asks whether they hold on projects that were not looked at while they were written. Rule, measure and prediction were written on 31 December 2026, before any of these projects was built.

### Which projects

They come from GitHub's code search, the first five pages each for a top `CMakeLists.txt` with `add_test` and one of these: `set_tests_properties` with `DEPENDS`, `set(CMAKE_CXX_FLAGS "-`, `set(CMAKE_BUILD_TYPE`. That gave 297 projects. A project is out if Ubuntu 24.04 has a source package of its name or one that names it as its home page, or if it puts its programs into its source folder. The trials above took their projects from there. Those of the very first trial can't all be ruled out, because its list is only partly preserved. Archives over 100 MB are out too, and the second of two projects with the same name.

What the search found is then checked outside of comments. That leaves two lists:

- **depends**, 25 projects: a test names another one under `DEPENDS`.
- **own flags**, 68 other projects: `CMAKE_CXX_FLAGS` is set without its old value, or `CMAKE_BUILD_TYPE` is set whatever the user asked for.

Each list is in the order of the SHA-256 of `rsOtherBuild 0.8.0 ` followed by owner and name, at the commit of that day. The SHA-256 of the lists are `2ba2edc60c6a0c6951ea7e76e29143579b1761e6822e2db96cb170aed7bb3f38` and `2c347b4af05121071979c691231ab8241be4ec60cfb724ecff4dec3d274a02a5`. Both are worked through until 6 projects each have been checked, or to the end. Test options and the reasons to leave a project out are the same as above.

### What is measured

1. All seven settings run, without `--fast`. Findings are traced to their cause and called right, false or unknown, as above.
2. A mistake is planted, as in the last trial: every C and C++ file gets a start-up function that ends the program if `char` is unsigned. It comes in through a script in front of the compiler, since these projects throw flags away. Every test that starts a program of the project has to be reported under `unsigned-char`. Each one that is not is looked at by hand.
3. The report must not say "no difference" for a setting that did not reach the code. The planted mistake shows this for `unsigned-char`. For the other settings the compiler commands are read.
4. Nothing in the project's own source folder may change because of the tool. A project that writes there in an ordinary build too is noted.

### Prediction

About one in four projects can be used, so the first list may end before 6. There are between 0 and 4 findings, none of them false. The planted mistake is found in every test that starts a program, except in one or two projects that build something in a way of their own.

### Result

41 of the 93 projects were looked at: 17 of the first list and 24 of the second. 13 could be checked, 6 and 7, with 379 tests that pass twice. The seventh had been left out because a library was missing on the machine, and was made up for at the end. 19 do not configure and 9 have no test that passes twice.

1. **Findings:** one, and it is right. With `stack-pattern` a test fails, because it leaves members of a settings object unset that the program then reads. Valgrind reports the same read in the normal build. With the object set to zero the test passes under the setting. One more test was listed as unsteady, and it is: it also failed once in a normal build.
2. **Planted mistake:** found in 374 of 378 tests. The other four are marked as expected to fail and only compare files, so they are right to pass. The unsteady test is not in this count.
3. **Reach:** each of the five settings that change flags or the compiler was on every command for C and C++ files, although 7 of the 13 projects throw away `CMAKE_CXX_FLAGS`. Every program in the `reverse-init` builds was linked by LLD.
4. **Source folder:** two projects had changes there. One writes two files each time it configures, also without the tool. In the other a Python script of its tests left its cache.

The prediction was right about the findings. Rather more projects could be used than one in four.

The trial did not test the first of the two changes. None of the 13 projects overwrites the flags and also ignores the build type that it is asked for. The other 52 projects were then only configured, to look for some that do. One does, and it has no tests. Three more ignore only the build type, and none of the three had a test that passes twice. So that change is still only shown on the project it came from and in the test suite. The same goes for `DEPENDS`: no test here used up a file that another one makes.

### What changed because of it

The projects that were left out showed more than the ones that were checked. Each change started with a test that failed.

- **Ninja:** three projects had no passing test because Ninja refused the whole plan. In two an input was missing, in one two steps make the same file. Ninja then builds nothing or stops early, where Make builds whatever it can. The tool now uses Make in that case. Two of the three can be checked with it, without a finding.
- **Build folder:** one project's test passes with plain CTest and never did with the tool. It opens a file in `..`, which only works if the build folder lies in the source folder. If no test passes at first, each build now gets its own copy of the source and is done inside it. The project can be checked now, without a finding. If only some of the tests need this, they are still listed as failing in the normal build.
- **Report:** a line said "no difference in 0 tests" where no test was left to compare. And the reason was empty when Ninja stopped over the plan.

These results are not blind. The whole test suite was also run without Ninja. One test expected a file that Make deletes after a failed step, and it now allows for that.

## The two changes the last trial could not test

The trial above found no project for the two changes of version 0.8.0 that it was meant for. This one looks for such projects on purpose. The rule was written on 31 December 2026, before any of them was built.

- **type and flags:** GitHub's code search for a top `CMakeLists.txt` with `add_test` or `enable_testing` that sets `CMAKE_BUILD_TYPE` and `CMAKE_CXX_FLAGS` to fixed values. 94 projects. One counts if a test build type and a test flag given on the command line reach none of its compile commands.
- **used up:** the same for `set_tests_properties` with `DEPENDS` and a test that removes or renames files. 57 projects. One counts if a test passes in the whole suite of a plain build, and fails when CTest repeats it alone in the same build.

Projects of the list above, Ubuntu packages and projects that put their programs into the source folder are out, as before. The order is again that of the SHA-256 of `rsOtherBuild 0.8.0 ` and the name. The SHA-256 of the lists are `76379b2b81b01d5e9530256dfcc66bc7d8bfe21884e29b24cdae26b526f0d314` and `c41dd5c22df8393d8894bac1cc310e586d6a3643fef24ef072df19c4546531c9`. Each is worked through until three projects have been checked, or to the end. Everything is measured as in the last trial.

Prediction: every setting reaches the projects of the first list, and the planted mistake is found in every test that starts a program. In the second list no test is called unsteady because it was repeated alone.

### Result

**type and flags:** 32 of the 94 projects count, 49 do not configure. The first four that count were tried, and three of them could be checked, with 22 tests that pass twice.

- In one project all settings reach the code, and the planted mistake was found in both of its tests.
- One names Clang as its compiler itself. The flags reach it. The first report said "no difference" for `other-compiler`, though Clang built both times. That was wrong and is fixed in version 0.8.0. The planted mistake stopped this build, because the project runs its test programs while it builds to ask them for their tests. It has errors in the normal build too, so the report says "did not build" and there is no finding.
- One also sets the flags of its build type. No flag gets through there, and the report says "not applied" for five settings. The prediction was wrong here.

**used up:** two of the 57 projects count.

- In the first, one test fails every time if CTest repeats it alone, and passes every time if the tests under its `DEPENDS` run along, as the tool does it. The planted mistake could not show more, because the test is a script that goes on when a program crashes.
- In the second, the planted mistake was reported for 66 of the 74 tests that ran, among them the one that CTest can't repeat alone, and for the build itself. The other eight only make or delete folders. The other tests of the project did not run, since the test programs crash when they are asked for their list.

No test of the two was called unsteady for being repeated alone. There were no findings without the plant. The second project was run without it for `dirty-heap` only, because its tests take three minutes.

## Rounds of checks

The first round was on 31 December 2026. All source files, the action and the commands of the README were gone through. Each mistake was shown by a test before it was fixed.

- The tool could delete or overwrite files that are not its own: if the project was a copy kept in the work folder, or if there was a link in the work folder.
- With `.` in `PATH`, a file in the current folder ran in place of `cmake` or a compiler.
- Two runs in the same work folder deleted each other's builds.
- Links in a project could lead out of the copies and back into the project.
- Messages of the linker in another language were not understood.

The parts that read XML, JSON, compile commands and logs ran on 7.3 million random inputs with the address and undefined behaviour checkers, without a crash. The test suite ran with these checkers too. These were also tried: an empty, a broken and a random 5 MB `CMakeLists.txt`, folder names with spaces, quotes and semicolons, a test that prints 600 MB, 3000 failing tests, and a test that deletes its own build folder. The tool used 1 GB of memory for the 600 MB test, everything else was as it should be.

A round only counts if it finds nothing, so this one does not count.

The second round was on the same day, with version 0.8.1. It read all of the source again and looked for every way in which the tool can change a file of the user's. It does not count either. These could change files outside of the work folder:

- `-B`, `-S` or a folder among the arguments for CMake made the tool build in that folder.
- The normal build replaced programs that the user had built into the source folder.
- A link in the project that uses a second name of the project's folder still led out of the copies.

And these gave a wrong result or stopped the run:

- links that leave the project and come back, or whose project is itself named over a link
- a link named `build` that leads nowhere
- the project's name inside another path among the arguments, and `link/..` in the path of the project
- a read-only folder left behind by a test, if part of the build was missing
- `nohup`, and a parent process that ignores its children
- `-G "Unix Makefiles"`
- finished libraries in the source folder, under `reverse-init`
- the report of the action, if it is used twice in a job

The test suite has 7 new cases for these. It passes as an ordinary user with Ninja and with Make, and with the address and undefined behaviour checkers. Four projects from GitHub were checked with the changed program, and it changed nothing in their folders. The CMake file of one of them renames a header of its own there.

The third round followed at once and found two more, so it does not count:

- With a semicolon in the path of the work folder, CMake takes the part before it for a path of its own. A file of that name was replaced. The tool now refuses such a folder.
- Steps that Ninja had started ran on after `--build-timeout` or an interrupted run.

It tried 17 unusual names for the project folder, about 50 command lines with wrong or extreme values, and runs that were stopped in the middle. If the tool itself is killed with SIGKILL, what it has started runs on, and a new run in the same work folder can mix with it. That was left as it is.

The fourth round copied 79,000 made-up projects with random links and compared where each link leads. A few still led back into the project, always over a second link or a folder that does not exist. Such paths are now followed step by step, and none of the 79,000 fails any more. A link that can't lead anywhere, whatever is built, is left out of the copy. 1,500 of these projects are part of the unit tests. So this round does not count either.

The fifth round was done with version 0.8.2 and found nothing. It is the first one that counts.

- The code that is new since 0.8.1 was read again.
- Six sample projects ran with six sets of options each (none, `--fast`, `--drop-objects`, `--ccache`, these three together, `--keep`). The findings were the same every time, and the project folders were unchanged.
- With a work folder on a full disk of 700 KB, every setting that could not be built was listed as such.
- On two projects from GitHub, versions 0.8.1 and 0.8.2 gave the same result. A third could not be compared, because the library for its tests was missing, and a fourth was too slow for the time limit of this trial.
- The archives for x86-64 and ARM were tried with the commands of the README, the one for ARM under emulation.
- The workflow `example.yml` used the action by its public name on a free standard runner.

The sixth round, on version 0.8.2, found more, so the count starts again at zero. This time the question was only what a run leaves behind. 17 sample projects were checked with a list of every file, its content, rights and date before and after: the project, the folders next to it, the home folder and `/tmp`. Each was run with Ninja and with Make, with and without `--fast`, `--drop-objects`, `--ccache` and `--keep`, apart from the one that never stops printing, which ran without these options. Version 0.8.2 failed in these ways:

- Files that a project writes to its source folder from its CMake files, from a custom command or from a test were written there by the changed builds too, with their flags in them.
- Programs in a folder outside of the project were replaced.
- `export(PACKAGE)` listed the builds in the home folder.
- With a backslash in the path, CMake worked in another folder.
- A test that never stops printing used up the memory of the machine.
- Ctrl+\ left the build running, and interrupted runs left files in `/tmp`.
- If a copy failed because the disk was full, the whole run ended.

Each has a test that failed before the change. Instead of watching for more ways in which a project can write to its own folder, every build now gets a copy of it. The same 17 projects now leave nothing behind, apart from the cache of ccache when `--ccache` is given.

Also tried with the changed program:

- read-only projects, links that lead out of the project, and 11 unusual names for the project and for the work folder, among them ones with a space, a semicolon, a line break, quotes and `$(...)`
- a disk that gets full at different points of a run, and 136 runs that were stopped at a random moment by one of four signals: no process and no file was left
- 1500 command lines put together at random from options and odd values: no crash and no run without an end
- all programs that a run starts and all files it opens, recorded with strace, in a project that holds files named `cmake`, `ninja`, `g++` and so on: none of them ran, and there was no network connection
- five projects from GitHub with all settings, and with Make for two of the settings: the results are the same as with 0.8.2, and none of their folders changed. With 0.8.2, the tests of one of them had left nine files in its folder

Not tried then: other file systems than ext4 and tmpfs, a real power cut, and a project that needs more than 2 GB for a copy. What a project's own code does outside of its folder is still not held back, and the README says so.

The seventh round was done on the code of version 1.0.0, on 31 December 2026. It found these before the release, so it does not count:

- `--json` among the `options` of the action made the job fail after a check without a finding. This was wrong in earlier versions too.
- The new search did nothing with Ninja at first, because Ninja compiles an object again if its date is newer than the one it has noted. With a library that has a version in its name, it linked nothing new.
- A file was named that only left a pattern on the stack for another one to read. Both had to be told apart by compiling the suspects once more with zeros in place of the pattern.
- An answer from an earlier test was taken over for a test that needed only a part of it.

After that, 13 sample projects were run with Ninja and with Make and with six sets of options each: none, `--fast`, `--drop-objects`, `--ccache`, these three together, and `--keep`. The list of files, their content, rights and dates was the same before and after in the project, in the folder next to it and in the home folder in all 156 runs, and `/tmp` held nothing new. Also tried:

- a read-only project, links that lead out of the project, back into it and nowhere, and 11 unusual names. With a quote or `&` in the path, Ninja compiles everything again each time, so the search ends without a result and says so. Three of the names can't be configured by CMake.
- disks of 17 sizes from 1.1 to 10 MB. Where there was no room for the search, only the names of the files were missing.
- 25 runs stopped at a random moment during the search by one of four signals. No process and no temporary file was left, the project was unchanged, and the next run was complete.
- strace, in a project with files named `cmake`, `ninja`, `g++` and so on: none of them ran, there was no network connection, and nothing was written outside of the work folder and `/tmp`
- eight odd sets of inputs for the action

The number of rounds in a row that found nothing was still zero, so the code of 1.0.0 needed one more round.

The test suite passed as an ordinary user with Ninja, with Make, and with the address and undefined behaviour checkers. Not tried: the search on file systems other than ext4 and tmpfs, on a build of more than a few hundred files, and with C++20 modules.

The eighth round was also on 31 December 2026, for the search of version 1.0.0. It was done on an ARM machine. It found two mistakes, so it does not count. Both concern findings of `stack-pattern` where more than one file makes the test fail, and where a file is compiled once more with zeros. The report then said that nothing was found.

- With C++20 modules, that compilation wrote the interface of the module again. The build then compiled everything that uses the module, and stopped.
- Clang refused precompiled headers and modules made without the flag for the zeros, and GCC refused one of its own options for modules.

Each has a test that failed before the change. The fixes are in version 1.0.1.

Mistakes that don't stop the program were planted too. A `return` was drawn at random from the source files of 14 projects from GitHub, and under one setting it gives back a wrong number or the opposite answer. A mistake was used if some test noticed it.

| | Number |
|---|---|
| Planted mistakes | 49 |
| of these, in code that the build can show | 47 |
| of these, reported as a finding | 47 |
| Findings with a search | 139 |
| the right file was named, or a file that includes the right header | 138 |
| a wrong file was named | 0 |
| no file was found | 1 |

- The one without a file is a mistake in a header that 43 files of the test include. The tool stops after five separate causes. The message now says that a header can be the reason.
- One of the two mistakes left out was in code that is not used. The other changed a file whose arithmetic was already as the setting makes it, so its tests failed in the normal build.
- The largest project has about 1400 compile commands and 289 tests. Two mistakes were tried there. A run with one setting took 11 and 33 minutes on two processors, and named the right file.

The comparison of files before and after a run was repeated with projects from GitHub: 11 of them without a planted mistake, and 4 with one, so that the search ran. Every run used one of the option sets of the seventh round, with Ninja or with Make. Nothing changed in the project, next to it, in the home folder or in `/tmp`, apart from the cache of ccache. None of the 11 had a finding of its own.

The test suite passed as an ordinary user with Ninja, with Make, and with the address and undefined behaviour checkers. Not tried: modules on x86-64 outside of the test suite, header units, and `import std`.

The ninth round was done on the code of version 2.0.0, on 31 December 2026, and found nothing. It is the first one that counts for this code.

- All code that is new since 1.0.1 was read again.
- The test suite passed as an ordinary user with Ninja, with Make, and with the address and undefined behaviour checkers.
- The files before and after a run were compared for 10 sample projects with Ninja and Make and the six option sets of the seventh round, 120 runs, and for 10 projects from GitHub, 20 runs. Nothing changed in the project, next to it, in the home folder or in `/tmp`, apart from the cache of ccache. The same was true for a read-only project.
- Disks of 12 sizes from 0.7 to 6 MB: a build that did not fit was listed as such, and there was no false finding.
- 18 runs stopped at a random moment by one of four signals left no process and no temporary file, and the next run was complete.
- strace, in a project with files named `cmake`, `ninja`, `clang++`, `ldd` and so on: none of them ran, there was no network connection, and nothing was written outside of the work folder and `/tmp`.
- 9 unusual names for the project and the work folder. The one with a semicolon is refused, as before.

This round ran on an ARM machine. On x86-64, only the test suite and the archive were run, on a GitHub runner. The action has not changed since the seventh round, so its odd inputs were not tried again.

## Schedule

Changed on 31 December 2026. The versions 1.0.0, 2.0.0 and 3.0.0 come one after the other, and each has one large new feature that a user notices. Fixes, checks and documentation go into versions with a small number.

| Version | Content |
|---|---|
| 0.9.0 | the fixes of the sixth round |
| 1.0.0 | name the source files behind a finding, see below. Released on 31 December 2026 |
| 1.0.1 | the fixes of the eighth round |
| 2.0.0 | a new setting, `other-library`, see below |
| 3.0.0 | a new setting, `other-machine`, see below |
| 3.0.1 | two corrections, see [further down](#version-301) |
| 3.1.0 | corrections only, see [further down](#version-310) |
| 3.2.0 | corrections only, see [further down](#version-320) |

Each of the three is released when its feature has been tried on real projects, when its tests pass on x86-64 and ARM, when the archive has run in a clean folder, and when the comparison of files before and after a run has been done again with it. Since 1 January 2027 no more full rounds of checks are asked for before 3.0.0. One round came with 3.1.0, and one more after it. What stops a release is harm to anyone's files or computer, a security hole, or a wrong result of the main feature.

## The feature of version 1.0.0: which file is it

Today a finding ends with the name of a test. In a project with hundreds of files that leaves the longest part of the work to the reader, who has to find out where in the program a `char` or an unset variable makes the difference. Nothing else in the tool takes a user more time, so this comes first.

The idea is well tried. FLiT finds the files behind a changed floating point result by linking object files of two builds together ([paper](https://arxiv.org/abs/1811.05618)). LLVM has a script for miscompiled files ([abtest.py](https://github.com/llvm/llvm-project/blob/main/llvm/utils/abtest.py)), and so has Android's toolchain. Each of them wants a test program or a link script that is written for it. This tool already has both builds, the test and the command that repeats it, so it can do the search without anything from the user.

What was planned:

- For a failing test, take the normal build and the build of the setting, put objects of the second into a copy of the first, link again, and run the test. Halve the set until as few files as possible are left that make the test fail together. More than one file can be needed.
- It applies to `unsigned-char`, `stack-pattern`, `fused-math`, `no-asserts` and `other-compiler`. `dirty-heap` and `reverse-init` do not change object files.
- The result is only reported if the test fails every time with the changed files, and passes every time with all the others changed and these left alone. Otherwise the report says that no answer was found, and why.
- It is written to the text, the JSON and the job summary.

Risks to look at: inline functions and templates that exist in several objects, where the linker keeps one of them, precompiled headers, `-flto`, static libraries, generated files, and the time it takes.

### Result

A mistake was planted in 11 open source projects from GitHub, one at a time. File and place were drawn at random among functions that a test runs, one time in four in a header, and so was the setting. A script compared the answer with the place. For a header, every file that is named had to include it.

| | Number |
|---|---|
| Planted mistakes | 41 |
| of these, reported as a finding | 40 |
| Findings with a search | 78 |
| the right file was named | 78 |
| a wrong file was named | 0 |
| no file was found | 0 |

- One more mistake was wrong in an early version of the search: it named a second file next to the right one, because of what that file had left on the stack. That was changed, and the same mistake then gave the right file. 9 of the 41 ran with that early version and were not repeated.
- The one that was not reported made its tests fail too, but a library of Clang was missing there and part of the build with it. So the tests were listed as not counted.
- Up to 91 files were searched for one finding.
- The planted mistakes stop the program at once. A mistake that changes a number which is compared much later is harder, and was tried only in the sample projects.
- The files that the real findings of the earlier trials come from were not looked for, because the data of those trials is gone.

The test suite has samples with two files that are only wrong together, two that are each enough, a program that is started by another program, a source file that is written by a program, and a cause that is in no object file. For the last one the search says that it found nothing.

## The feature of version 2.0.0: another standard library

The tool changes the compiler, but both compilers use the same standard library, libstdc++. The standard leaves a lot to the library: the order of elements in `std::unordered_map`, the order in which `std::sort` leaves equal elements, what a string holds after a move, the numbers that `std::uniform_int_distribution` gives, and which headers include which. A test that relies on one of these passes on every Linux machine and fails on macOS, on FreeBSD and on Android, which use libc++. None of the seven settings shows that.

What was planned: a new setting `other-library` builds the project with Clang and libc++. The program has to be compared with a build with Clang and libstdc++, or a difference between compilers would be blamed on the library. A project that links a finished C++ library which was built with libstdc++ can't be linked, and has to be listed as such and not as a finding.

### What it does

- If Clang makes the normal build, that build is what the new one is compared with. If GCC does, the build of `other-compiler` takes its place, or an extra one if that setting is left out. A test counts only if it passes there three times and fails three times with libc++.
- A test that does not pass with Clang and libstdc++ can't be compared. The report gives the number, and the first error of that build if it had one.
- A finished library with a `std::string` in its interface can't be linked. The tests that need it are listed as missing parts. If the string is hidden inside a struct, the program links and goes wrong, because the two libraries lay the struct out differently. So for a test that fails, the tool asks `ldd` whether its program loads both libraries, and does not count it then.
- A project that does not compile with libc++ is only mentioned. That can be a missing `#include`, but also something that this version of libc++ does not have yet.

There is no search for the source file. It needs object files of both builds in one program. A function with a standard type among its parameters has another name with libc++, so most C++ files of the two builds don't fit together, and for the rest nothing would warn of a struct with two layouts.

What is not noticed: a finished library that a program loads while it runs, and a test script that starts a program under a name that does not appear in its command.

### Result

Mistakes were planted in 9 open source projects from GitHub, one at a time. A `return` was drawn at random, and it gives back a wrong value if a hash table, a sort, a random number or the size of a string is not as in libstdc++. As a counter-check, some gave a wrong value under Clang with any library.

| | Number |
|---|---|
| Planted mistakes that depend on the library | 24 |
| of these, reported as a finding | 21 |
| of these, in a test that could not be compared | 3 |
| Mistakes that depend on the compiler only | 9 |
| of these, blamed on the library | 0 |

- The three are from one project, whose test programs did not link with Clang there because a library of Clang was missing. The report said that these tests were not compared, but not why. It does now.
- 12 projects were checked without a planted mistake. None had a difference. So this trial says nothing about how often a real project has such a mistake.
- Not tried on real projects: finished C++ libraries that were built with libstdc++. Only the samples of the test suite have them.

## The feature of version 3.0.0: another machine

`unsigned-char` and `fused-math` imitate two properties of ARM. The rest of the machine is not imitated: other digits of `long double`, other results when a number does not fit into an integer, and code that has a separate branch for each kind of machine. Version 3.0.0 builds a project for the other kind of machine with a cross compiler, runs its tests in QEMU, and compares them as before.

An earlier version of this section also named the weaker order of memory accesses on ARM. That was wrong. The emulated program runs on an x86-64 processor, which keeps the stricter order, so QEMU does not show it.

### What it does

- With GCC, the build uses `aarch64-linux-gnu-g++`, or `x86_64-linux-gnu-g++` on ARM, in the version of the normal compiler if there is one. With Clang, it uses the same Clang and `--target`. CMake gets `CMAKE_SYSTEM_NAME`, `CMAKE_SYSTEM_PROCESSOR` and `CMAKE_CROSSCOMPILING_EMULATOR`.
- Before anything is built, a small program is tried in QEMU for both machines. If it does not run, or if anything is printed next to its own output, the setting is not available.
- The first test that differs starts a control build: the compiler of the normal build, set up as a cross build for the machine at hand. A script takes the place of each program there and starts it in QEMU, so that programs which a test starts are emulated too. A test that does not pass three times there is not counted, because the emulator or the cross build may be the reason. The control also shows how slow the emulator is, which decides between a hang and a slow test.
- The time limit for tests is five times as long as for the other settings.
- Without an entry in `binfmt_misc`, a program in QEMU can't start another one of its kind. For a test that fails, the tool then has QEMU list the system calls, and does not count the test if it starts a program, or if it is a script. This list is read as it is written and not stored.
- A test that fails with another setting too is reported with the name of that setting.

There is no search for the source file, since object files for two kinds of machine don't fit together.

What is not noticed: a mistake of QEMU that it makes for one of the two machines only.

### Result

Tried on 1 January 2027, on an x86-64 machine with GCC 13.3 and QEMU 8.2.2. Mistakes were planted in 9 open source projects from GitHub, one at a time, and `other-machine` was the only setting. A `return` was drawn at random, and it gives back a wrong value if `char` is unsigned, if a number that does not fit into an `int` or is no number comes out as on ARM, or if `long double` has other digits. As a counter-check, some gave a wrong value if a system call is missing that QEMU does not have on any machine.

| | Number |
|---|---|
| Planted mistakes that depend on the machine | 35 |
| of these, reported as a finding | 35 |
| Mistakes that depend on the emulator only | 12 |
| of these, blamed on the machine | 0 |

17 projects were checked without a planted mistake, with 406 tests that pass in the normal build.

- The first version reported two tests of one project, and both were false. They are built with `-fsanitize=undefined`. Ubuntu links the C++ library for its cross compilers without `-Bsymbolic-functions`. The checks of `-fsanitize=vptr` then call each other until the stack is full. With the library from the ARM packages of the same Ubuntu, a small program with these checks runs. Such tests are not counted any more, and the project was checked again after that.
- In one project the only test was too slow in the emulator and was listed as such. In another, one of three tests did not run.
- There was no other difference. So this trial says nothing about how often a real project has such a mistake.

The files before and after a run were compared for 10 sample projects with Ninja and Make and four sets of options, for a read-only one, and for 7 projects from GitHub, 95 runs in all. Nothing changed in the project, next to it, in the home folder or in `/tmp`, apart from the cache of ccache. 23 runs that were stopped at a random moment left no process and no temporary file. With disks of 12 sizes there was no false finding.

Not tried: real projects on an ARM machine, where the tests run as x86-64 programs. Only the test suite and the archive run there, on a GitHub runner. Real projects with Clang as the normal compiler, and on other distributions than Ubuntu 24.04.

## Version 3.0.1

Two corrections, each with a test that failed before.

- `--json` wrote over any file. It now refuses one that is not a report of this tool, before anything is built and once more when the report is written.
- `stack-pattern` adds `-flifetime-dse=1` for C++ if every C++ compiler of the project takes it, which means GCC. Without it, GCC drops the pattern in members that a constructor forgets. To see whether the flag causes false findings, the setting was run on 17 projects from GitHub with 406 tests, all with GCC 13.3 on x86-64 and no planted mistake. There was no finding. One test was unsteady and not counted.

## Version 3.1.0

All of the code was read once more, from the first file to the last, and the known gaps of 3.0 were gone through. What turned out to be a mistake has a test now that fails with 3.0.1. [CHANGELOG.md](CHANGELOG.md) lists them. There were no open issues.

Since the control build of `other-machine` changed, a part of its trial was done again on x86-64: 7 planted mistakes that depend on the machine, in 5 projects, were all reported, and 6 that depend on the emulator were not. The comparison of files before and after a run was repeated as for 3.0.0, with the same result.

Two of the gaps stay, because closing them would be a new feature. README.md names both:

- A test whose program is built with `-fsanitize=undefined` is never counted under `other-machine`, even if it fails for another reason.
- The cross compiler can't be named on the command line.

## Version 3.2.0

After 3.1.0 the tool was started in about 50 unusual ways: with variables set that change what CMake, CTest, Make and Ninja do, with closed inputs and outputs, with presets and toolchain files, with options that contradict each other, and on small projects with fixtures, unity builds, versioned libraries and files in another language than their name says. Five mistakes turned up, and each has a test now. [CHANGELOG.md](CHANGELOG.md) lists them. The test suite was also run with a build of the tool that checks its memory accesses and undefined behavior.

This is the last planned version. What the tool can't do is in README.md.
