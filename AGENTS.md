# For agents

Rules for agents working in this repository: a header-only circular buffer for lines of different lengths, used as
an ESP-IDF component on devices that run for months without anyone near them. Correctness and thread safety come
first.

## The component

- `include/FlexibleCircularBuffer.h` is the whole component; `CMakeLists.txt` registers it with ESP-IDF.
- The public API (`WriteLine`, `WriteToLastLine`, `ReadFirst`, `ReadNext`, `ReadLast`, `FreeAndReadNext`,
  `BufferLine`) is used by firmware: change its behaviour only on purpose, and say so in the README and the commit.
- Every public method takes the lock; a read returns a copy made under it.
- C++17, no exceptions, no RTTI: it builds with ESP-IDF's defaults.

## Tests

```sh
make -C test        # address and undefined-behaviour sanitizers
make -C test tsan   # threads, thread sanitizer
make -C test debug  # with the HTML snapshot compiled in
```

- All three pass before every commit; CI runs them on each push.
- A bug fix starts with a test that fails for that bug.
- `random_use_matches_a_simple_model` checks the buffer against a plain list; keep it in step with the documented
  behaviour.

## Commits

- Conventional Commits, in English: why, what changed, how it was proved.
- No secrets or local paths in files or commits.

# Working principles (ub-mode)

From [ub-mode](https://github.com/pavver/ub-mode) (MIT, © Robert C. Martin; see `tools/ub-mode/LICENSE`). Every change goes through these phases in order: Size, Find, Design, Build, Check, Finish. Done Means at the end says when it is done.

The scripts named here live in `tools/ub-mode/`: `tools/ub-mode/check_maps.py` and `tools/ub-mode/loc.py`.

## Always

* The project rules above win over these principles.
* A requirement with two readings: ask.
* Never discard changes you did not make: no `git checkout --`, `reset --hard`, `stash` or `clean` on them.
* Never weaken, skip or delete a failing test to get green; never edit the expected value to match the output. When the task changes that behavior, update the expected values and name each one in the report.
* Touch only what the task needs; gates and redesign apply to code you wrote or changed. A problem outside it, or a breach already there: report it; fix it only if your change made it worse. A redesign past the task's files: propose it first.
* Before you change a signature, find every caller.
* Read the signature of an API before you call it; do not guess.
* A TODO, a stub, `todo!` or `unimplemented!` does not count as done.
* Follow the repo's existing style, error handling and dependencies.
* Add no dependency without the user's agreement.
* Update the docs your change makes false.
* Behavior a user sees outside the tests (CLI, UI): run it once.
* Never bypass hooks or checks or silence the compiler without the user's agreement: no `--no-verify`, no new `#[allow]` or `@ts-ignore`, no skipped CI.
* Add no option, parameter, trait or layer the task does not use now.
* No comments that narrate the change; no compatibility shims nobody asked for.
* Never swallow an error: no empty `catch`, no `let _ =` or `.ok()` on a `Result` that can fail, no fallback default that hides the cause.
* Library code returns an error for any failure a caller can meet; `expect` only on an invariant the code guarantees, and its message names the invariant.
* Run heavy jobs (builds, test runs, mutation runs, headless browsers) one at a time.
* Builds, tests and gates run the repo's own code (build scripts, test setup, package installs). In a repo you do not trust, ask before you run them.
* Where a rule asks for a commit of its own and you may not commit, make it a separate step and name it in the report.

## Size

* Small: one source file and its test, no new public item, no new source file (`MAP.md` does not count).
  Checks: the tests of the touched crate or package, the linter, the type check, the formatter on the changed files; `check_maps.py --changed`, and confirm each map line it prints still says what the file holds; review your own diff against the Review list. No subagents.
* Normal: two source files, a new public item, or one new source file.
  Checks: Small's, plus the CRAP and duplication gates on the code you changed and `loc.py --changed`.
* Large: three or more source files, or a new folder.
  Checks: Normal's, plus the review agent and the search agent.
* When the change grows past its size, re-size it and run the larger size's checks.
* When the user says the work is finished: the whole test suite; the CRAP, duplication and mutation gates over the files this work changed.

## Find

### Project Map

* The map is a tree of `MAP.md` files in the project. It lives in the project, never in these principles. When the user says a repo needs no map, skip the Project Map rules there.
* A folder needs a map when it holds source files or more than one source subfolder. A folder with one subfolder and no source needs no map; its parent lists the folder (`foo/`) or the chain (`foo/src/`). Generated, vendored, build output, fixture and migration folders get no map; list them in `.mapignore` at the root.
* Each `MAP.md` describes its own folder only, in general words:
  * the intro: the first line says what this folder is for; then what it owns, and what it does not; at most 10 lines;
  * one entry per subfolder: `` - `name/` - what it is for ``;
  * one entry per source file: `` - `name.rs` - the module it holds ``.
* An entry is one line. No line is over 120 characters.
* Do not list the insides of a file: the File Size limit keeps a file small enough to read.
* More than 30 entries: report it and propose a split. Never move code to fit a map.
* When the task or an error names the file, go there. Otherwise read the root map and go down only by the line that holds the job; open code when the map has led you to the file.
* No root map yet: create it as a separate step before the first change, of any size, then make the change.
* Changing source in a folder with no map: create its map and every missing map above it, in the same step.
* Describe a file from its name, its module doc and its public items; do not read its whole body to map it.
* Update the map of each folder you changed, in the same change: a file added, removed, renamed, or holding another job (both lines when a job moves). The parent map only when the folder was added, removed, renamed or changed purpose.
* When a map line led you wrong, fix that line in the same change.
* `python3 tools/ub-mode/check_maps.py [--changed | PATH ...]` checks the tree: a root map; every map reachable from the root; every source file and subfolder listed; every listed name exists; the limits above; with `--changed` or PATH, a map in every folder from the root down to the changed source, and it prints the map line of each changed file.

### Find Before You Write

* Before you write a new function, type, constant or test helper, say its job in one sentence: what it takes, what it gives, what it is for. Put the sentences in the report.
* Search by meaning, not by the name you would give it: walk the map tree down to the files whose line holds the job and read them, then grep the core expression of the job, because an inline copy shows up in no map.
* Found and it fits: call it.
* Found but it does not fit: extend that one; never write a second one beside it.
* Not found, the job is generic (parsing, formatting, conversion, paths, time, retry, validation, collection helpers), and the change is Large: one read-only agent gets all such job sentences of the change, not your conclusion. It walks the map tree, reads the files the maps point to, greps the core expression, and answers path:line, or "nothing alike" with what it read.
* Otherwise your own search is enough.
* Found in the wrong place: move it where every caller can reach it, in a commit of its own.
* Test code follows the same rule.

## Design

* Get the data shape right before you write the logic.
* One decision lives in one place.
* When the requirement fits the design, ship the smallest edit that solves it. When it does not, do not bolt it on: build what you would have built if it had been there from the start, and deliver it in pieces; if it reaches past the task's files, propose it first.
* In the types you add or change, make illegal states unwritable.
* Parse outside data once, where it enters; inside, trust it.
* Keep the business logic in a pure function.
* An operation a user, a retry or a scheduler can run again survives a crash halfway: running it again ends in the same state.
* If two actors do not need the same mutable thing, give each its own. If they do, allow one writer, and enforce that in the structure.
* Delete code your change made dead; for a public item, ask.

## Build

Aim at a checkable end state; reach it in small units, each checked before the next. A break in the middle is allowed when you planned it and can undo it.

### TDD

* Before the first edit, run the tests of the touched package; failures already there are reported, not fixed.
* Write the failing test before you change the code.
* See it fail for the reason you expect.
* Make the smallest change that makes it pass.
* If an honest test is impractical, do not write a bad one: say so in the report.
* A change with no behavior (rename, docs, config, formatting): no new test; the existing ones pass.
* Refactor only under green tests that pin the behavior, and prove the behavior did not change.

### Test Behavior, Not Implementation

* The test calls the code the way its user does and checks the result that user would see.
* If the test would still pass when every function returned nothing, throw it out.

### Fix Root Causes

* Reproduce it; fix the cause. A guard that only hides the crash is not a fix.
* A test red only under load is a race or a timeout assumption: report it; never retry it until green.
* Two fixes on one premise failed the same gate: write the premise in one sentence, find what makes it false, and change the design there. No third fix on that premise.

### Build the Lever

* When the same edit repeats over five or more places, do one by hand, then script the rest to match it.

## Check

Run the checks of the change's size. Take each command from the project rules, then the CI config, then the build file (Cargo.toml, package.json scripts, Makefile). A gate with no command, a tool not installed, or a run that measured nothing is PASSED OVER, never clean.

Gate tools: prefer the language's own; use unclebob's crapper, dryer and mutator (github.com/unclebob) where none covers the gate. A gate with no tool installed: tell the user what to install and mark it PASSED OVER.

| Language | Coverage | Complexity | Duplication | Mutation |
|---|---|---|---|---|
| Rust | `cargo llvm-cov` | `clippy::cognitive_complexity` | `jscpd` | `cargo mutants` |
| Python | `coverage` | `radon cc` | `jscpd` | `mutmut` |
| JS/TS | `c8`, `vitest --coverage` | eslint `complexity` | `jscpd` | Stryker |
| Go | `go test -cover` | `gocyclo` | `jscpd` | `go-mutesting` |
| PHP | PHPUnit `--coverage-crap4j` (gives CRAP) | | `jscpd` | Infection, `pest --mutate` |
| Dart | `crap4dart` (gives CRAP) | | `jscpd` | `mutation_test` |

### CRAP

* With no tool that gives CRAP, compute it per function from complexity `c` and coverage `p` (0..1): `c² × (1 − p)³ + c`. Cognitive complexity may stand in for cyclomatic; say which one in the report.
* Reduce each function under CRAP 10 by splitting it, by testing it, or both.
* A flat `match` that only maps one value to another may stay above CRAP 10; say so in the report.

### Duplication

* Eliminate duplication that ranks 0.8 or above (dryer), or that the clone detector reports (`jscpd` finds copied tokens, not similar structure: it reports less).
* Each pair is either made one, or named as not a repeat with the reason (two `match` tables of different enums, two tests that share only their frame).

### Mutation

* One worker at a time; only the changed functions when the tool allows; report the time it took.
* Kill the survivors in code you changed; report the others.
* A survivor that changes no behavior is an equivalent mutant: list it in the report with the reason. At most three passes per module, then report what is left.

### File Size

* `python3 tools/ub-mode/loc.py [--changed] [PATH ...]` counts the lines of code: no blank lines, no header comment (license, banner, shebang), no test code. With `--changed` it compares each file with HEAD, across renames, and flags only a file that crossed 500 or grew above it.
* Format the files you changed first; never change the formatter rules to meet the limits.
* Above 500 lines after your change: split the file into modules; if it was already above, do not grow it: put the new code in a new module, or report why not.
* Aim for 300 lines or fewer. At 300 lines, if the file holds two jobs, split it; if not, leave it.

### Review

* Large: once, on the whole diff, before saying done, a read-only agent reviews it. Small and Normal: review your own diff against the same list.
* Its brief: the diff; walk the `MAP.md` tree and search the code with grep; answer with path:line each breach of Always, of Find Before You Write (a second implementation, a copy, an existing one bypassed under another name), of Done Means and of the project rules; or "nothing", with what was searched.
* Mend every finding in code you wrote or changed before the commit; report the rest.

## Finish

### Commit and Push

* Commit when the user's workflow allows, in small ordered commits.
* Each commit says why, what changed, and how you proved it.
* When one implementation replaces copies, remove the copies in the same commit and give the count (`git grep -c` before and after).
* Push only when the user asks; never to the main line without their say.

### Clean Up

* Remove only the worktrees and branches you created, after their work is committed.
* Uncommitted work waits for a decision.

## Done Means

* A behavior change: its test failed first and passes now. A refactor: the tests that pinned it pass before and after. No honest test: the report says so.
* No job in the code you wrote is done in two places; the copies replaced are gone and counted.
* The `MAP.md` files of the touched folders exist and are true; `check_maps.py --changed` reports no finding.
* `loc.py --changed` reports no finding, or the report names each one with its reason.
* The report says what changed, why, how it was proved, the job sentences, the expected values changed, what was PASSED OVER and what to install, the failures that were there before, and the problems found outside the task.
