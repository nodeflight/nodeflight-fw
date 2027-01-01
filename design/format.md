# Format of requirements and designs

Requirements and designs are Markdown files with blocks of KDL. The text explains, the blocks are checked by a tool. [Example: motors off](example_motors_off.md) shows the format in use.

## Files

```
design/
  system_management_plan.md   Process
  format.md                   This format
  system/
    requirements.md           Requirements on NodeFlight
    design.md                 Use cases, system model, breakdown
    verification.md           Verification plan: reasons and analyses
  <subsystem>/
    requirements.md           Requirements on the subsystem
    design.md                 Use cases, system model, breakdown
    verification.md           Verification plan of the subsystem
    <component>.md            Requirements and design of one component
```

- **A file exists only when it has content.** The work starts with `system/`, and a subsystem gets its directory with its first requirement.
- **A requirement is in the file of the part that fulfils it**, not of the part that asks for it. The report computes the list for each breakdown.
- **The verification plan has the reasons, not the intended tests.** Each requirement names its test itself. The plan explains why the tests and analyses together are sufficient, and how a board test is done.
- **Reports are generated** to the output of the build, and are not in the repository. A release contains its report.

## Blocks

A tool reads the blocks with the tag `{nfreq}` in `design/`, and skips all others. An example or other KDL can therefore stand in the same file:

````
```kdl {nfreq}
part nodeflight prefix=nffw
```
````

`kdl` gives the colours in a viewer, and the braces keep the block valid for the generator of the documentation. The syntax is the [KDL subset](../docs/module_description_format.md#kdl-subset) of the description files.

The first block of a file with requirements or designs is its header. It names the part and the [prefix](#prefix) that this file manages. All items of the file belong to both:

```
part dshot in=common-targets prefix=nffwdshot
```

| Item | Content | Children |
| ---- | ------- | -------- |
| `requirement` | Behaviour that the part shall have | `title`, `text`, one or more [sources](#sources), one or more [methods](#verification-methods), `open` |
| `assumption` | Condition that another party fulfils | `title`, `text`, `owner`, one or more sources |
| `design` | One decision of the design | `title`, `text`, one or more `meets`, `open` |
| `use-case` | Actor and goal. The steps are in the text around it | `title`, `actor`, `goal`, one or more `serves` |
| `analysis` | Argument in the text around it | `title`, one or more `shows`, one or more `uses` |
| `removed` | Identifier of a removed item, without a revision | None |

`title` is a short name of the item. The report shows it beside the identifier.

`open` states what is not defined yet. The coverage shows the requirement as not completely designed, also when the rest is present.

```
requirement safe-1 rev=1 {
    title "Stop without a permit"
    text "In each run without a valid permit, dshot shall send the stop command."
    allocated "nffwd-des-1@1"
    test on=computer
}
```

### Sources

The type of the source decides the kind of the requirement, so the kind is not written separately:

| Source | Kind | Argument |
| ------ | ---- | -------- |
| `need` | Top level | The need, in the words of the person who has it, with corrected spelling. `from` names the place: a file, or an issue as `nodeflight-fw#<id>` |
| `proposal` | Top level | A need that the author wrote and the maintainer approved, in the words of the author. `from` names the issue with the approval |
| `problem` | Top level | Issue in the tracker |
| `allocated` | Allocated | Design decision of the level above |
| `derived` | Derived | Design decision, also of the same level, and a `reason` |

The links form one chain: a design decision `meets` a requirement, and a requirement of the next level comes from the decision.

```mermaid
flowchart RL
  r2["Requirement<br/>on the part"] -->|"allocated,<br/>derived"| d["Design<br/>decision"] -->|"meets"| r1["Requirement<br/>on the system"] -->|"need, proposal,<br/>problem"| h["Source"]
  t["Test, analysis"] --> r2
  classDef spec fill:#fff3c4,stroke:#b8962e
  classDef des fill:#eaf1fa,stroke:#7a9cc6
  classDef ver fill:#eaf6ec,stroke:#7fb08a
  class r1,r2,h spec
  class d des
  class t ver
```

*Links, all written from the lower to the upper item*

### Verification methods

| Method | Evidence |
| ------ | -------- |
| `test on=computer` | Marked test case or scenario, run by the build. One in the simulation counts as well, as it is the whole firmware on the computer |
| `test on=simulation` | Marked test case or scenario in the simulation, run by the build. A test of a single part, such as a unit test in C, does not count |
| `test on=board` | Marked test case in Python, run by `tools/board_run.py`. It has to pass with each image that `builddef/board_tests.pbb` lists for its program, one for each board, with the commit of the build |
| `analysis` | `analysis` item |
| `inspection` | None. No result is stored, so the requirement stays open, and the report shows it as "open, by inspection only" |

Where a program can check the rule of an inspection, the method is a test. `tools/structure_tests.py` has those on the structure of the source.

A requirement on the system describes its verification in one sentence, before a test exists:

```
test "Two boards run the same application file." on=board
```

A test names the requirement in a comment directly above the test case:

```
/* @verifies nffwdshot-safe-1@1 */
TEST dshot_test_armed(
```

In Python, the comment is `# @verifies <identifier>@<revision>`. A test with several requirements has one mark for each.

In a file of scenarios, the tag `@<identifier>:<revision>` in a line directly above the scenario has the same meaning. The character differs, as behave finds no tag by its name that has a second `@`.

When all cases of a program together show the requirement, one mark in a comment before the first case is enough:

```
/* @program-verifies nffwfun-arm-1@1 */
```

The result is the worst one of all cases, so a skipped case also leaves the requirement without evidence. The report shows the number of cases, and each case of the source has to run.

A mark that is not directly above a test case, or above one that its program does not run, stops the build.

Code has no marks. The measurement of the executed code finds code without a requirement, and marks in the code would have to be maintained as well.

## Identifiers

An identifier is unique in the whole project, including its subprojects. It has two parts, divided by the first hyphen:

```
nffw-exec-13@7
│    │       └─ revision
│    └───────── item, unique in its file
└────────────── prefix, managed by one file
```

| Place | Form | Example |
| ----- | ---- | ------- |
| Item in its own file | Without the prefix | `requirement exec-13 rev=7` |
| Link, test mark | Complete, with the revision | `nffw-exec-13@7` |
| Text, issue, commit message | Complete | `nffw-exec-13` |

### Prefix

- One file manages one prefix, and a prefix belongs to one file.
- A prefix has lowercase letters and digits, and no hyphen.
- Each prefix starts with that of its subproject, so a new one only has to be unique in its own repository. The tool checks it there.
- The prefix of the subproject alone belongs to its `system/requirements.md`. A separate design file adds `d`, such as `nffwd`. A part adds a short name, such as `nffwdshot`.

| Subproject | Prefix |
| ---------- | ------ |
| `nodeflight-fw` | `nffw` |

This table is the list for the whole project. A new subproject gets its line before its first requirement. Its prefix does not start with that of another one, and no other one starts with it.

### Item

The second part can be any lowercase words and numbers with hyphens. By convention, it is a chapter or a type with a number:

| Item | Convention | Example |
| ---- | ---------- | ------- |
| `requirement` | Short name of the chapter | `exec-13` |
| `design`, `assumption`, `use-case`, `analysis` | `des`, `asm`, `uc`, `ana` | `des-2` |

| Rule | Reason |
| ---- | ------ |
| Unique in its file, over all types of items | A link needs no type or path |
| Never changes, also when the item moves to another chapter | Tests and issues refer to it |
| Never used again. A removed item leaves `removed <item>` in its file | An old link must not lead to another item |
| The number gives no order, and gaps are permitted | A new item does not change the others |

A different meaning is a new item with a new identifier. An item that moves to another file also gets a new one, since the prefix belongs to the file.

### Revision

Each item has a revision, and each link names the revision that it was checked against: `nffwd-des-1@1`.

1. A change of the meaning increases `rev`. A correction of the spelling or of the title does not, and neither does an open point that is added or closed while the text stays the same.
2. Every link to the old revision is now outdated, also in tests, and the report lists it.
3. The author checks each linked item, and sets the link to the new revision.

[Compare](#comparison) finds a text that changed without a new revision.

## Findings

| Finding | Effect |
| ------- | ------ |
| Syntax error, unknown item or child, missing child | Error, stops the build |
| Unknown or repeated identifier, link to a removed item or to a future revision | Error, stops the build |
| Missing or repeated prefix, or one that does not start with that of the subproject | Error, stops the build |
| Link to an item of another subproject | Listed in the report as not checked |
| Link to an old revision | The linking item is outdated |
| Links that form a circle | Error, stops the build |
| Tag that is nearly `{nfreq}`, a block of any kind without an end, or a tagged block inside another one | Error, stops the build |
| Requirement of a part with a design document, other than a component, without a design that `meets` it, or an `open` in the requirement or its design | A gap in the coverage |
| System or subsystem without a design document | One line among the gaps, see [Lowest level](#lowest-level) |
| Use case without `serves`, design without `meets` | Error, stops the build |
| Text changed without a new revision | Listed in the comparison of two commits |

## Tools

Each tool does one thing, and files connect them. The programs are in `builddef/lib/reqs/`, and the build runs them for the target `requirements`.

| Tool | Reads | Writes |
| ---- | ----- | ------ |
| Collect, `collect.py` | Blocks in `design/` | `out/requirements/master.kdl` |
| Cases, `cases.py` | Source of one test program, result of its run in `out/test/results/` | [Test report](#test-report) in `out/requirements/tests/`. It is empty if the source has no mark |
| Scenarios, `features.py` | File of scenarios, result of its run in `out/test/results/` | The same report. Without behave, each scenario has the result `none` |
| Cases on a board, `board_cases.py` | Source of one test program, or file of scenarios, of which those with the tag `@board` count, result of its run in `board_results/` | The same report, in `out/requirements/board/<board>/` |
| Verify, `verify.py` | Master file, test reports | `out/requirements/summary.kdl` |
| Report, `report.py` | Verification summary | `out/requirements/report.html`, the state of the requirements |
| Tree, `tree.py` | Verification summary | `out/requirements/tree.html`, how the requirements fit together |
| Compare, `compare.py` | Two verification summaries | A [comparison](#comparison), `out/requirements/changes.kdl` |
| Changes, `changes.py` | Verification summary, comparison | `out/requirements/changes.html`, what changed since an older version. Without one, the page says so |
| Documents, `docs_hook.py` | `design/`, verification summary | Pages of the [documentation site](../docs/install.md#documentation-site). Each block shows its items with their state, and links to the items above and below. The report, the tree and the changes are pages of the site as well |

Collect makes all checks above that stop the build, and prints every error with its file and line.

No tool of the build reads git.

### Master file

The master file has the requirements and assumptions of all files, in KDL. An entry is the block as it is written, with these additions:

| Addition | Content |
| -------- | ------- |
| Identifier | Complete, with the prefix |
| `part`, `at`, `chapter` | Part, file with line, and the heading above the block |
| `design` | One line for each decision that meets the requirement: identifier with revision, `meets` with the revision that the decision names, file with line, title, and `open` |
| `argument` | One line for each `analysis` item that shows the requirement, with `shows` and `uses` |

```
requirement nffw-exec-7 rev=1 part=nodeflight at="design/system/requirements.md:98" chapter=Scheduling {
    title "Schedules are asynchronous"
    ...
    design "nffwd-des-4@1" meets=1 at="design/system/design.md:95" title="One task and one source for each schedule" {
        text "Each schedule is a task of the kernel with one source that starts its runs: ..."
    }
}
```

A requirement on a part names the same decision in `allocated` or `derived`, which connects the two levels. The use cases and the removed items are not in the file.

Its first line has the version of the format, and a line for each file with requirements or designs follows. A link to another subproject is a line `unchecked`, with the item it comes from.

### Verification summary

The summary has everything of the master file, and the result for each requirement. No later tool calculates it again. Its first lines name each system or subsystem without a design document: `no-design platform`.

| Addition | Content |
| -------- | ------- |
| `state` | `verified`, `failed`, `outdated`, `not-tested` or `open`, see below |
| `coverage` | The five steps of the coverage, each true or false |
| `gap` | What leaves the design undefined, with the `reason`: `no-decision` for the requirement itself, `open-point` for the requirement or a decision with an `open`, `lower` for a lower requirement with a gap |
| `outdated` | A link to an old revision, from this requirement or from a decision for it |
| `missing` | A verification method without passed evidence, with its text and the `reason`, see below. A test on boards has, in place of the text, one line for each `board` that it has not passed on, with the `earlier` run if all tests of the board that are missing had one with the same commit |
| `evidence` | A test case, or all cases of a program with their number in `cases`, with its result, its environment and `board`, its place, and in `checked` the revision that it names. Its `text` and `log` are those of the test report |
| `program-log` | The `log` of a program outside of its test cases, once for each program and environment with evidence |

| State | Condition |
| ----- | --------- |
| `failed` | A test for the present revision failed |
| `outdated` | A test or an analysis names an old revision |
| `verified` | Each method has passed evidence for the present revision. A test counts only for the environment in `on`. An analysis counts while all that it uses is verified |
| `not-tested` | All that is missing are results of board tests that exist. The report shows the boards |
| `open` | All others |

The reason in `missing` follows from the evidence, and nobody writes it:

| `reason` | Condition |
| -------- | --------- |
| `no-test`, `no-analysis` | No test in the environment of the method, or no analysis, names the requirement |
| `old-revision` | All that name it name an old revision |
| `not-run` | The test on this board exists, and has no result for the commit of the build |
| `skipped`, `failed` | The worst result of the tests. On boards, of those on this one |
| `unverified-basis` | The analysis uses something that is not verified, or an old revision of it |
| `not-stored` | The method is an inspection |

The report starts with a table of the parts: how many requirements are verified, wait for a board or are open, and how many have failed or are outdated if there are any. Then it lists each requirement that is not verified with these reasons, and with the `open` points of the requirement and of its decisions. The table leads to a list for each part. It has each requirement of the part once, with its text, its state, its methods, and the tests that name it.

The tree leads from each requirement on the system over the decisions that meet it to the requirements below. Each item has its identifier, title, text and state, and its links up and down. The switch `Tests` shows the methods, the tests that name the item and what is missing. The switch `Need` shows `need`, `proposal` and `problem`. Both are off at the start. A requirement that comes from several decisions is complete below the first one, and a line with a link below the others. Without JavaScript, the page shows everything.

Both pages link to each other, and need no server and no network. They use one name for each state: verified, failed, outdated, open, and for `not-tested` "waits for a board". Beside a requirement, the states "failed" and "waits for a board" name the boards. A test that failed without a board names its environment.

| Step in `coverage` | True when |
| ------------------ | --------- |
| `design` | A decision meets the present revision |
| `closed` | The requirement has no `gap` of its own or in its decisions |
| `lower` | A requirement on another part comes from one of the decisions |
| `test` | A test or an analysis names the requirement, in any revision |
| `passed` | The state is `verified` |

#### Lowest level

The code meets a requirement on the lowest level directly, and its tests show it. Such a requirement has no gap when no decision meets it. The lowest level is:

- A component.
- A system or a subsystem without a design document, which is a file of the part with at least one `design`.

The report names each system or subsystem without a design document among the gaps, and shows "no design document" for the steps `design`, `closed` and `lower` in place of a number. With the first `design` of the part, all its requirements need a decision. An `open`, an old revision and a failed test count in the same way with and without a document.

### Test report

A test report lists the cases of one or more programs. A case without `verifies` names no requirement:

```
report format=1
program "src/common/output/test/dshot_test" on=computer {
    case "dshot_test_armed" result=pass at="src/common/output/test/dshot_test.c:120" {
        verifies "nffwdshot-safe-1@1"
    }
}
```

`result` is `pass`, `fail`, `skip` or `none`. A case that runs several times has its worst result. When a program ends with an error and without a failed case, such as by a crash, all its cases are failed.

The report of a test on a board has the name of the board, `on=board board=nucleo-f746zg`, and there is one for each board of the list. The result of a run counts only when its commit is exactly that of the build. With uncommitted changes, in the run or in the build, it never counts. Without a result that counts, and for a case that the run left out, `result` is `none`.

A result of another commit does not count either, and the report names it: `earlier` has the commit and the result of that time. It changes no state. It shows that the test has passed before, and that the requirement waits only for a new run:

```
case "A.test_line" result=none at="tools/board/serial_tests.py:40" {
    verifies "nffwtgt-drv-6@1"
    earlier "18d7018e2ca5e9832088a4c5f3b8d078a9e8dbe1" result=pass
}
```

`board_results/` keeps the last run of each program on each board, so the earlier run is the last one, passed or failed. The test itself may have changed since.

A mark for the whole program is a link of the program, with its own place:

```
program "src/fundamentals/arming/test/arming_gate_test" on=computer {
    verifies "nffwfun-arm-1@1" at="src/fundamentals/arming/test/arming_gate_test.c:22"
    case "arming_gate_test_table" result=pass at="src/fundamentals/arming/test/arming_gate_test.c:180"
}
```

`log` has what a marked case printed, or what the program printed outside of its cases:

```
program "tools/board/clock_tests" on=board board=nucleo-f746zg {
    log "one run of 60 s for all cases"
    case "ClockTest.test_load" result=fail at="tools/board/clock_tests.py:90" {
        verifies "nffwtgt-drv-1@1"
        log "test_load (__main__.ClockTest.test_load) ... FAIL\nAssertionError: 71 % of the time"
    }
}
```

`text` has the text of a scenario, which the pages always show:

```
program "scenarios/fundamentals/filter" on=simulation {
    case "A filter continues" result=pass at="scenarios/fundamentals/filter.feature:4" {
        verifies "nffwfun-calc-6@1"
        text "Scenario: A filter continues\n  Given the test case"
        log "Scenario: A filter continues\n  passed    Given the test case\nResult: passed"
    }
}
```

The details of a failure, which `unittest` prints behind all cases, are in the log of their case. A case that printed only its name and its result has no log, and the pages say "no log" for it. The log of a run with another commit is left out. The pages keep each log folded.

A failed test does not stop the target `requirements`, so that the report can show it. `build.sh` fails by the report of the unit tests.

### Comparison

`tools/compare_requirements.sh <old> [<new>]` compares two versions, or one with the working tree. Each is a commit, or the `summary.kdl` of a build, which brings the results of its tests. It writes the page with the changes to `out/requirements/comparison/changes.html`, with the report and the tree of the new version, and `changes.kdl` beside it. For the [documentation site](../docs/install.md#documentation-site), `tools/docs/site.sh <old>` compares with the present build. The file has these nodes:

| Node | Content |
| ---- | ------- |
| `comparison` | The two versions, `from` and `to`. `results` tells whether both have results of tests. If not, the page does not compare the states |
| `part` | Number of requirements, and for each step of the coverage how many have reached it, `before` and `after`. A step of the design has no number for a version without a design document of the part |
| `added`, `removed` | An item that only one version has. A requirement or an assumption has its text |
| `revised` | An item with a new revision |
| `unrevised` | A requirement or an assumption whose text, owner, verification or reason changed without a new revision |
| `open-point` | A requirement or an assumption with the same revision, whose open point was added, changed or closed |
| `relinked` | A requirement or an assumption with other sources or decisions, and the same text |
| `effect` | A requirement with another state, or with a step that it `gained` or `lost` |

A `field` has the old and the new text. `unchecked` names what still refers to the old revision. The summary has no text of a decision, so a decision that changed without a new revision is not found. For a commit, the scripts read only `design/`, so it has no results of tests. A commit without `design/` has no requirements.
