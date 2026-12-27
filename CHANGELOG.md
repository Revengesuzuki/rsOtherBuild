# Changelog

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
