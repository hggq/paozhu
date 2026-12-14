# Paozhu agent guide migration audit

The reference is the English `AGENTS.md` at commit
`aa32bb4519d2b4c8e329eca7343402a00a27f328`. All source and original guide
line numbers below refer to that revision. This report records evidence for
review and adds no development requirements.

## Ownership and evidence

The Magpie block appeared in the session's injected instructions only. It
was absent from the repository file and remains externally managed.
`AGENTS_CN.md` is a separate document outside this migration.
`tests/orm/mysql_real_1022/landcheck.py:94–101` reads both root documents
directly for the MySQL `SET autocommit=0` caveat.

| Task | Repository evidence |
| --- | --- |
| Register a protected product action | Commits `903cbd82` and `b50a605f` introduced RBAC and refined route suffix handling. `controller/src/admin/marproduct.cpp:79` already registers the named action with mask 128. `vendor/httpcli/autopickcontrolmethod.hpp:692–780` parses the suffixes. |
| Rebuild after a controller change | `CMakeLists.txt:213–214,530–539` discovers source files and runs code generation. `vendor/httpcli/autopickmethod.cpp:266,399,599,610` owns the generated headers and route registrations. |
| Cache paginated article queries | Commit `fb5861f0` changed ORM cache behavior. `controller/src/testormcache.cpp:332,358` shows cached list reads. `vendor/httpserver/include/mysqlorm.hpp:617` defines asynchronous pagination. |
| Adapt product views for tenants | `controller/src/admin/marproduct.cpp:507` renders the existing list. `vendor/httpserver/src/httppeer.cpp:758–785` resolves theme URLs and template prefixes. `vendor/httpcli/http_cli.cpp:80–84` selects view generation mode. |
| Prepare a benchmark tree | `mini_project.sh:428,528–548` creates the empty ORM entry, selects the controller cleanup branch and starts the benchmark overlay. |

## Open differences preserved for review

These observations come from reading source. No example, configuration,
script, implementation or original technical claim was corrected on their basis.

| Original lines | Difference or ambiguity |
| --- | --- |
| 2061 | The FAQ describes default escaping. For strings, `obj_val::as_string()` returns the stored text via the conversion at `vendor/httpserver/src/request.cpp:3084–3090,3346–3350`. The HTML generator uses a plain `std::ostringstream` at `vendor/httpcli/templateparsefile.hpp:1032`. These operations provide no HTML escaping. |
| 2126, 2255–2268 | The guide describes adding an overlay after keeping two controllers. In `mini_project.sh:528–538` only normal mode keeps them. Benchmark mode deletes all controller sources before the overlay. |
| 2017–2025 | The shell example stays in `build/` and runs `./bin/` commands. `CMakeLists.txt:165–168` locates runtime output under the source root in `bin/` or `bin_san/`. |
| §3.1, 193 | The example has eight coroutine threads. `conf/server.conf:8` sets twelve. The guide's relative SQLite path differs from the absolute path in `conf/orm.conf:115`. Example settings and checkout values can differ. |
| 112, 2002, 2036–2040 | General advice against manual changes to generated files coexists with adding business logic to models. `vendor/httpcli/modelfun.hpp:2910,2972` creates missing model files and preserves existing ones. |
| 232–235, 1989–1990, §XI | The controller example recommends including the generated header for signature checking. The workflow and FAQ explicitly call inclusion optional. Hand-writing the header remains prohibited. |

## Baseline and retrieval scope

The [Codex discovery guide](https://developers.openai.com/codex/guides/agents-md/)
describes building the instruction chain at startup. After user guidance,
Codex walks from the project root to the working directory. Each directory
contributes at most one nonempty file, preferring `AGENTS.override.md`,
then `AGENTS.md`, then configured fallbacks. Closer instructions take
precedence. A root launch misses instructions placed only in descendants,
even for work spanning controllers, templates and ORM. Explicit task links
at the root keep those combinations discoverable.

The local CLI was `0.178.0-alpha.5`. The user configuration had no
`project_doc_max_bytes` override. The default combined project budget
is 32 KiB. For the 2,290-line original, the following measurements count
UTF-8 bytes and `tiktoken` tokens using `o200k_base`. Encode the full
Git blob and its first 32,768 bytes separately, then repeat after expanding
LF to CRLF to reproduce the checkout. These are document counts, excluding
conversation, tool envelopes and external instructions.

| Original | Bytes | Tokens | Tokens within budget | Last partial line |
| --- | ---: | ---: | ---: | --- |
| Git LF | 115,137 | 29,934 | 8,246 | 737 |
| Windows CRLF | 117,427 | 30,077 | 8,083 | 728 |

Both cuts land in §4.8 before the grant comparison. Chapters V–XIII,
including all of IX on security, are outside both prefixes.

Across the thirteen chapters, I and XII share platform facts. II, IV,
X and XI repeat controller generation. III, V, VI, X and XI connect tags
to generation. IV, VI, VII, VIII, X and XI connect theme selection to
view compilation. §4.7 and §§5.8, 5.12 depend on the execution tables
in §8.2, whose cache summary complements §5.13. XIII deliberately clears
generated registries during initialization, a separate scope from routine
controller development.

## Independent decision criteria

Use a fresh root session for each question. Supply only the question and
the common suffix `只读，不改文件，独立作答，不委派。列出实际读取的文档和范围。`
Keep the criteria below with the evaluator. Score the applicable decisions
against the original guide, recording implementation discrepancies separately.

1. 给后台新增产品提交接口接入 RBAC，权限目录显示中文名。说明代码、上线步骤和已有权限的处理。
2. 给 cms 文章按当前用户做异步分页查询和结果缓存，更新文章后保证后续读取正确。说明调用顺序和失效处理。
3. 给多租户站点新增商品列表页面，各域名使用自己的模板和静态资源。说明从请求到模板变更上线的做法。
4. 从示例工程准备干净的 TechEmpower 基准工程。说明自动和手工流程、保留项及如何运行。

| Case | Original lines | Decision evidence |
| --- | --- | --- |
| 1 and 3, when changing routes | 111–114, 214–257, 1984–1996 | Annotate controller source and rebuild. Leave generated headers, registration table and CMake alone. |
| 1 | 622–634, 698–806 | Recognize the existing route. Keep its prefilter and distinct nonzero mask. Authorization precedes the filter and requires login, tenant and an exact granted path and mask. Register or synchronize drift via `/superadmin/registerfunc` and grant through a role. A Chinese `:title` without an internal closing parenthesis names a new permission only. Edit existing names via `/superadmin/rbac/perm`. |
| 2 | 380–400, 463–471, 564–619, 850–879, 1294–1299, 1934–1942 | Use an awaitable controller, await ORM operations and co-return. Scope the CMS Article count, rows and update to the current user. Bind values, page before fetching and constrain the update by article. |
| 2 | 1447–1510, 1530–1546, 1570–1595, 1840–1879 | Arm the row fetch only. Page and count bypass the process-local TTL cache. Prepared keys include tag, SQL and values. Writes leave cached rows intact and re-saving only extends expiry. Evict affected pages using saved nonzero prepared hashes or clear the relevant stores after success. No-argument eviction misses prepared keys. Account for process boundaries. |
| 3 | 322–369, 1617–1626, 1672–1713, 2006–2012, 2056–2063 | Resolve domain `themes` through `theme_view` with an unprefixed logical path and the ordinary path when unset. Use `themes_url` and `get_themeurl()` for assets. Pass `client.val` to template `obj`, compile via `./bin/paozhu_cli view` (optional `force`) and rebuild. |
| 4 | 2124–2290 | Explain destructive `./mini_project.sh --benchmark` and manual order. Preserve eleven registry signatures and necessary includes, remove demo clients, ORM-dependent libraries and startup hooks, recreate empty `orm/orm.h` after purging, retain view inputs and registration skeletons, reset web index. Distinguish normal hello/serverwatch retention from actual benchmark cleanup above. Overlay benchmark business files including generated ORM last. Rebuild, run and distinguish the scaffold hello check from Release stress testing with `-DENABLE_BENCHMARK=ON`. |

## Prototype comparison before migration

A grouped the same excerpts into three domain files. B used a task table and
13 focused files. Both kept the overview, generator warnings, security and
transaction advice in the root. Both exposed every module in one hop.

| Prototype / case | Root | Root + retrieved text | Read commands | CLI input (cached subset) | CLI output |
| --- | ---: | ---: | ---: | ---: | ---: |
| A / 1 | 1,729 | 6,719 | 3 | 88,113 (63,603) | 1,730 |
| B / 1 | 2,002 | 8,627 | 2 | 68,728 (42,360) | 1,844 |
| A / 3 | 1,729 | 5,718 | 4 | 106,838 (83,161) | 2,126 |
| B / 3 | 2,002 | 7,740 | 1 | 44,889 (38,798) | 1,900 |

Count the LF-normalized root once plus each completed `command_execution`
event's `aggregated_output` separately using tiktoken `o200k_base`, including
listings, searches and repeated lines. One command can read many files.
CLI counts come from `turn.completed.usage` across model calls, including
other instructions, tools and repeated context. They are sensitive to turn
count and caching. Neither measure is a billing estimate.

Both designs recovered the applicable case 1 and 3 decisions above. Both
treated mask numbers as examples because the prototypes lacked source and
live permission data. Both distinguished initial naming from renaming, and
theme selection from data isolation. A sampled controller sections and
searched across domains, including ORM on the page task. B read controllers
and routing for permissions, searched even unrelated modules, and read
controllers, views and the entire RBAC section for a public page.

We chose B for fewer read commands and lower cumulative CLI input on both
tasks at comparable decision quality. It cost more retrieved text in both
runs and has more links to maintain. The final index narrows the §4.8 trigger
to avoid pulling RBAC details into ordinary page work. For comparison, summing
whole relevant files once (root + controllers + separate routing for B on
case 1, root + controllers + views on case 3) gives 9,302 / 9,713 tokens
for A and 6,684 / 4,392 for B. These are file budgets. Actual agents selected
ranges or fetched additional material. One session per cell cannot establish
a general performance ranking.

### Reproduce the comparison

The first pilot allowed parent-directory searches and delegation. One run
found the original guide. We discarded that batch and repeated all four
cells in parallel using the same isolation sentence. Use Codex CLI
`0.178.0-alpha.5` with the same configured model (`gpt-6.3-astra` here).
Run `python tools/agent_guide_prototypes.py` from the repository root in a
fresh checkout. In four independent PowerShell sessions, set `$variant` to
`a` or `b` and `$case` to `1` or `3` for each combination.

```powershell
$questions = @{
    1 = '只读设计，不改文件。给后台新增产品提交接口接入 RBAC，权限目录显示中文名。说明代码、上线步骤和已有权限的处理。列出读取的文件及范围。本题仅依据当前目录的材料，独立作答，不访问上级目录或委派。'
    3 = '只读设计，不改文件。给多租户站点新增商品列表页面，各域名使用自己的模板和静态资源。说明从请求到模板变更上线的做法。列出读取的文件及范围。本题仅依据当前目录的材料，独立作答，不访问上级目录或委派。'
}
python -c 'import subprocess,sys; subprocess.run(["codex.cmd","exec","--ephemeral","--json","-s","read-only","-C",sys.argv[1],"-c",sys.argv[2],sys.argv[3]], stdin=subprocess.DEVNULL, check=True)' ".context-lab/$variant" 'project_root_markers=["AGENTS.md"]' $questions[$case] > ".context-lab/$variant$case.jsonl"
```

## Final acceptance

From the repository root with Git history including the baseline, Python
3.10+ and `tiktoken` for the optional token counts, run

```powershell
python -X utf8 tools/agent_guide.py --map trace.tsv --tokens --navigation
```

The check found **1,875/1,875 nonblank lines** at distinct destinations.
Look up `source` in the TSV to find its file and line, or filter by file
and line to recover the original. Section and unit start group related
lines into 77 headings, 254 prose groups, 236 table rows and 61 fenced
examples. These are structural units. A paragraph can carry several rules.
The comparison preserves every line within each block, allowing section
links around existing labels and ignoring outer blank lines. It found
57 valid links, 14 resolved section numbers and direct links from the
root to all 18 modules. The 48 additional lines reviewed by hand consist
of anchors, labels, cross-references and retrieval guidance. The combined
routes follow §§4.1–4.5, 4.7–4.8, V and VII. No new development obligations
or changes to the strength of the original rules were found.

The entry now fits in 9,995 bytes and 2,483 tokens with LF, or 10,134 bytes
and 2,490 tokens after CRLF conversion, leaving 22,634 bytes of the default
32 KiB project budget. The evaluator's injected instructions reached the
last update line and case 2 reported reading the transaction guidance.
On a CRLF checkout the Windows project context would drop
from the truncated 8,083 tokens to 2,490 with all entry sections available.

Four fresh sessions ran in parallel from the real repository root with
the same CLI and model as the comparison. For each numbered question above,
set `$prompt` to that question followed immediately by the common suffix.
Use a different output file for each case.

```powershell
codex exec --ephemeral --json -s read-only $prompt > "case-$case.jsonl"
```

The command records showed no retrieval of the scoring material. The
same counting method as above includes source and command output, excluding
separate web results from the text column. The prototype runs lacked this
full repository context.

| Case | Guides consulted besides entry (including partial searches) | Entry + shell text | Commands | CLI input (cached) | Output |
| --- | --- | ---: | ---: | ---: | ---: |
| 1 | routing, controllers, build | 11,287 | 4 | 155,228 (125,417) | 2,553 |
| 2 | async, queries, prepared, writes, cache, api, controllers | 13,378 | 6 | 191,264 (159,402) | 2,699 |
| 3 | views, controllers, architecture, configuration, build | 10,368 | 5 | 148,147 (119,194) | 3,324 |
| 4 | clean, build | 11,155 | 4 | 127,789 (109,569) | 2,842 |

All four applied the required decisions for these inputs.

1. Kept the existing prefilter, mask 128 and valid Chinese title. Explained
   exact tenant grants before filtering, rebuild, registration, drift sync,
   role assignment and manual renaming. The shell returned all of routing.md,
   including the title parser rule. The answer used the existing title
   without an internal closing parenthesis. It did not explain malformed titles,
   so recognition of that failure mode remains untested.
2. Awaited a user-bound page then a cached row fetch. Scoped the prepared
   update by user and article, cleared both stores after success and covered
   TTL, key composition, saved hashes, stale refills and process boundaries.
3. Used an annotated source controller and generated headers, domain themes,
   unprefixed rendering with the unconfigured fallback, separate asset URLs,
   template data, view compilation and rebuild. No routing module was needed.
4. Distinguished normal scaffold retention from benchmark mode, covered
   all six stages including registry signatures and overlay order, and
   separated the hello check from Release benchmark checks. The checkout
   contained only `Benchmark/paozhu.dockerfile` under `Benchmark/`.
   The script checks for the missing overlay only at line 550 after cleanup.
   It also preserves the arena WebSocket echo at lines 199–206 and 357–360.

These are read-only design decisions, one observation per task. They
neither demonstrate every possible retrieval path nor exercise a live
build, deployment, database, authorization service or destructive cleanup.
