# Changelog

## 3.2.0

Only corrections again, from a second look at 3.1.0.

- If `--only` and `--skip` left no setting over, the run ended with "No test failed" and exit code 0. Now it stops with exit code 2 before it builds anything.
- An empty value, as in `--json=` or `--cxx=`, was taken for an option that was not given. Now the run stops and names the option.
- Started from a makefile, the tool passed `MAKEFLAGS` on to the builds. With `-n` in it nothing was built again and a difference was missed, and with `-i` errors of the build were not seen.
- A `.c` file that the project compiles as C++ counted as C. A project with no others was listed as having no C++ files under `other-library`.
- If the tool was started with its input or output closed, its text could go to a file that it had opened instead.

## 3.1.0

Only corrections. They come from reading all of the code once more.

- `--markdown` added its text to whatever file it was given, a source file of the project too, and went through links. Now it writes to a new or empty file, and adds text only to an earlier summary of its own and to the job summary of GitHub, the file in `GITHUB_STEP_SUMMARY`. Anything else is left as it is, and the run stops with exit code 2 before it builds anything. If you collected other text in the same file, name a file of its own now.
- `other-machine` could blame the machine for a fault of the emulator, if the name of a test program had `.so` in the middle, or if a script started a program that no target of CMake makes. The control build now runs every program in QEMU.
- If Ninja did not answer when asked what a build writes, the check for files outside of the work folder found nothing, and the build went on. Now Make does the build, and if there is no Make, the run stops.
- If nobody read the output any more, as with `| head`, the files for `--json` and `--markdown` were not written.
- A file for `--json` or `--markdown` in a folder that does not exist was only noticed at the end of the run. The same file for both mixed two reports.
- Files ending in `.CPP`, `.cp`, `.mpp`, `.ccm`, `.cxxm` and `.c++m` were not counted as C++. A project with no others was listed as not applied.
- `--keep=no` and the like kept the builds. An option that takes no value now refuses one.
- A `/tmp` that can't be written to was reported as a missing cmake.
- `&` and `~` in the name of a test came out wrong in the job summary.

## 3.0.1

- `--json` replaced whatever file it was given, a source file of the project too, and the file behind a link. Now it only writes over a report of rsOtherBuild or an empty file. Anything else is left as it is, and the run stops with exit code 2 before it builds anything.
- With GCC and `-O2`, `stack-pattern` missed members that a constructor forgets to set, if the constructor is in the same file as the variable. GCC dropped the pattern there. The setting now adds `-flifetime-dse=1` for C++ files.
- The JSON report begins with a new line, `"tool": "rsOtherBuild"`.

## 3.0.0

There is a ninth setting, `other-machine`. It builds the project for the other kind of machine, ARM on x86-64 and x86-64 on ARM, and runs the tests in QEMU. That shows what no compiler flag can imitate: what becomes of a number that does not fit into an `int`, the digits of a `long double`, and code that has a branch of its own for each machine.

- A test is only reported if it passes in QEMU for the machine at hand as well. So what QEMU can't do, or does wrong for both, is not taken for a difference between the machines.
- If the same test fails with another setting too, such as `unsigned-char`, the report says so.
- The setting needs `qemu-user-static` and `g++-aarch64-linux-gnu`, or `g++-x86-64-linux-gnu` on ARM. Without them it is listed as not available. With `--strict` that makes the exit code 3, so install them or add `--skip other-machine`.
- Tests take many times longer in QEMU. `--skip other-machine` saves that time.
- In the JSON there are three new kinds, `beyond the emulator`, `not emulated` and `built with a sanitizer`, and for each finding `emulator_passed` and `also_with`.
- QEMU on x86-64 does not show mistakes in the order of memory accesses between threads.

## 2.0.0

There is an eighth setting, `other-library`. It builds the project with Clang and libc++, the C++ standard library of macOS, FreeBSD and Android, and shows which tests rely on something that only libstdc++ does: the order in a `std::unordered_map`, where `std::sort` leaves equal elements, the numbers of a `std::uniform_int_distribution`.

- The build is compared with one by the same Clang with libstdc++, so a difference between GCC and Clang is not taken for one between the libraries. If GCC makes the normal build, that is the build of `other-compiler`, or an extra one if you leave that setting out.
- A test that needs a finished library built with libstdc++ is listed and not counted, whether the program can't be linked or loads both libraries.
- The setting needs Clang, `libc++-dev` and `libc++abi-dev`. Without them it is listed as not available. With `--strict` that makes the exit code 3, so install them or add `--skip other-library`.
- In the JSON there is a new kind, `linked to both libraries`, a new status, `not compared`, and `tests_not_compared` for each setting.
- For findings of this setting there is no search for the source file, because object files made for two libraries can't be linked together.

## 1.0.1

Fixes in the search for the source file, for findings of `stack-pattern` where more than one file makes the test fail. The report said "not found" there although there was an answer.

- With C++20 modules, a cross-check changed the compiled interface of a module and the build stopped.
- With Clang and precompiled headers, or with GCC and modules, a file could not be compiled for the cross-check.
- If a test fails for more than five separate reasons, the message now says that a header is a likely cause.

## 1.0.0

The report now names the source file behind a finding. Before, it ended with the name of the test, and finding the place in the code was up to you.

- For each test that fails only under `unsigned-char`, `stack-pattern`, `fused-math`, `other-compiler` or `no-asserts`, the tool links object files of both builds together and narrows them down to the ones that make the test fail. It names a file only if the test fails every time with it and passes every time with all the others changed. Otherwise it says why nothing was found.
- Several files are named if the test fails only when they are changed together, or if each of them is enough.
- The files are in the text, in the job summary, and in the JSON as `source_files`, with `source_files_note` for the reason if there are none and `files_searched`.
- A run with findings takes longer than before. `--search-time` limits the search, by default to ten minutes for each setting, and `--search-time 0` turns it off. With `--drop-objects` there is no search.
- The action no longer fails after a check without a finding if `--json` is among its `options`.

## 0.9.0

This version is about leaving your files alone. Everyone who uses an earlier version should update, also those who only use the action.

- Every build now has its own copy of the source folder. Before, only some projects got copies, and a project that writes to its source folder at another moment did so in yours, with the flags of each setting in turn. That could be a header made by `configure_file`, the link to `compile_commands.json`, a file from a custom command or the output of a test. Projects that can't be built in a copy are built where they are, and the run stops if they change their folder.
- A project that puts its programs outside of its own folder is refused. Before, every build replaced the programs there.
- `export(PACKAGE)` no longer lists the builds in `~/.cmake/packages`. Before, other projects could find them there and use a build with changed flags.
- A folder with a backslash in its path is refused. CMake takes it for a slash and worked in another folder.
- A test that never stops printing is killed. CTest keeps what a test prints in memory, and could use up all there was.
- Ctrl+\ stops the build that is running, as Ctrl+C does, and an interrupted run leaves no temporary files behind.
- The action builds itself in a folder of its own, so files of the checked project no longer get in the way. What a test prints is not taken for a command to GitHub.
- A line break in the name of a test no longer splits a line of the report.

## 0.8.2

- `-B`, `-S` and a folder among the arguments for CMake are refused. Before, `-- -B build` or `-- build` made the tool configure and build in that folder, which could be one of yours.
- Programs that you have built into the source folder yourself are no longer replaced by those of the normal build. Projects that put programs there are now noticed before the first build and not after it.
- A work folder with a semicolon in its path is refused. CMake takes the part before the semicolon for a path of its own, and could replace a file of that name.
- Steps of a build that Ninja had started are stopped too when `--build-timeout` is over or the run is interrupted. Before, they ran on.
- More links of a project are followed properly where each build has its own copy: links that go out of the project and back in, links over a second name of its folder or over another link, and a link named `build` that leads nowhere yet. Before, builds could write to the place behind such a link, or a file was not found.
- A project folder among the arguments for CMake is replaced by the copy if it stands at the end, and no longer inside another path that contains the same names.
- The normal build is put back after a test has left a folder in it that is read-only. Before, the run ended there.
- A run under `nohup` goes on when the terminal closes.
- If the parent process ignores its children, as some services do, failed builds are noticed.
- A project named as `link/../project` is found where the shell finds it.
- `-- -G "Unix Makefiles"` works, `-D NAME=value` with a space counts like `-DNAME=value`, and other generators are refused.
- Finished libraries that lie in the source folder are not counted under `reverse-init`.
- If a project can't be copied, the message names the file or folder.
- The action gives each report a file of its own. Before, a second use in the same job overwrote the first report.

## 0.8.1

- A second run in a work folder that is in use stops at once. Before, it deleted the builds of the first one.
- Where each build has its own copy of the source folder, links of the project that lead into that folder now lead into the copy. Before, such builds could overwrite each other's programs in the project itself. Links that lead out of the folder go on working.
- Compilers and linkers are asked for English messages, and colours in their output are ignored. The tool looks for certain words there, so it could miss the reason for a failed build in another language.
- Control characters in the names of tests are left out of the report.

## 0.8.0

- A test that fails where part of the build is missing could still be a false finding: a failed build step had left a file behind that was there but not right. Such files now count as missing.
- Settings also reach projects that overwrite `CMAKE_CXX_FLAGS` and choose their own build type. Before, four of the seven were "not applied" there.
- When a test is repeated alone, the tests that it names under `DEPENDS` run along. Before, a test that uses up what another one makes was called unsteady.
- A project in which no test passes at first is tried again with each build inside its own copy of the source. Before, tests that look for their files in `..` could not be checked at all.
- If Ninja refuses a project, for example because one input is missing, the project is built with Make. Ninja builds nothing in that case.
- The tool refuses to run if the project lies inside the work folder. Before, checking a copy that an earlier run had kept could delete that copy.
- It also refuses if there is a link in the work folder. Before, such a link could make it delete or overwrite files somewhere else.
- `.` and other relative entries in `PATH` are ignored, so a file in the current folder can't run in place of `cmake` or a compiler.
- Folders that a test has made read-only are deleted too. Before, they stayed and mixed with the next run. The same happened to every folder if `--work` ended in a slash.
- `other-compiler` is "same as normal" for a project that names that compiler itself. Before, it said "no difference". The report also names the compiler that such a project really uses.
- The report no longer says "no difference in 0 tests", and it gives the reason if Ninja or Make stops over the build plan.
- PLAN.md has two new trials, one on projects that put their programs into the source folder and one on projects with compiler flags of their own.

## 0.7.0

- A test that fails where parts of the build are missing counts again if the missing parts are not the reason. The tool runs the suite in a copy of the normal build that lacks the same files. A test that passes there fails because of the setting.
- Projects that put their programs into the source folder are checked properly. Every build used to overwrite the programs of the normal build, so a test that failed only under a setting was called unsteady. A program that did not build was replaced by the one from another build. Now each build gets its own copy of the source.
- A test whose program can't start because a shared library is not found is no longer a finding. It is listed as "not started".
- `fused-math` names the reason if a project builds without optimisation. Before, it named another flag.
- `reverse-init` is "not applied" if the build links nothing. Before, it said "no difference".
- PLAN.md has a second trial on false findings: 13 projects, 2 findings, one of them false.
- If CTest finds no tests, the message names the project's options for tests that are off.

## 0.6.0

- A test that fails under a setting is no longer a finding if part of that build is missing, for example because the other compiler stopped at one file or `--build-timeout` was over. It is listed as "missing parts".
- A test that was killed by the system is no longer a finding. That happens when `dirty-heap` makes a large block of memory real that the test never touched. It is listed as "killed".
- The report says so when a build was stopped by `--build-timeout`. Before, it gave no reason.
- A crash of the compiler is no longer a finding of `unsigned-char`.
- `reverse-init` is not tried if GCC builds everything with `-flto`, because LLD can't link that.
- PLAN.md has a trial on false findings: 12 projects, 21 findings, 20 of them false.
- `--strict` gives exit code 3 if a test was listed and not counted.

## 0.5.0

- `--drop-objects` deletes object files after each build, so a check needs less disk space.
- A build that stops because the disk or the memory is full is no longer reported as a finding of `unsigned-char`. Before, the full disk was named as a file that does not compile.
- If more tests than `--max-repeat` allows pass only under a setting, the report says how many were left out.
- PLAN.md has the results of the three entries that were missing from the second trial.

## 0.4.0

- A test that fails in the normal build and passes every time under a setting is named in the report, with the setting. It doesn't count as a finding.
- Projects that switch testing on only in a subfolder can be checked. Before, the tool said that there were no tests.
- PLAN.md has a second trial on known bugs, run blind with version 0.3.0.

## 0.3.0

- `no-asserts` is a new setting. It finds work that is done inside an `assert` and gets lost in a release build.
- `--target` builds a separate test target. The report says so when test programs were not built.
- A file that compiles normally and fails only where `char` has the other sign counts as a finding, so the exit code can be 1 where it was 0.
- Flags given by the user win over the flags of a setting.
- The report says when a test was killed, for example by SEGFAULT.

## 0.2.0

- 64-bit ARM Linux works as well as x86-64, with a ready-made program for both. `signed-char` and `split-math` take the place of `unsigned-char` and `fused-math` there.
- `--fast` tries the settings that only add flags in one build first.
- `--ccache` compiles through ccache.
- When a link fails, the report names the linker's reason.
- `example` holds a small project to try the tool on.

## 0.1.0

First version, with six settings, on x86-64 Linux.
