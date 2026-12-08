# Paozhu Module Understanding Guide — Document Index

> Generated: 2026-12-08
> Audience: New users of paozhu, developers who need to extend or troubleshoot the framework
> Goal: Understand the **directory structure** and **design intent** — not an API reference

Paozhu is a C++20 monolithic full-stack web framework. This document set is organized by module. Each document answers three questions:

1. **What problem does this module solve** (design intent)
2. **What parts does it consist of and how do they cooperate** (structure)
3. **How do you use it, where do you extend it, and what are the pitfalls** (usage and boundaries)

---

## Document List

| # | Document | Topic | Read it first if… |
|---|---|---|---|
| 00 | This document | Index and reading paths | You want to build a mental map first |
| 01 | `paozhu-guide-01-structure.md` | Project structure and three-phase runtime model | You want to know how directories are organized and how the program starts |
| 02 | `paozhu-guide-02-http-core.md` | HTTP core and concurrency model | You want to understand how requests are received, scheduled, and written back |
| 03 | `paozhu-guide-03-http2.md` | Custom-built HTTP/2 protocol stack | You want to understand h2 flow control, HPACK, and known boundaries |
| 04 | `paozhu-guide-04-orm.md` | ORM and data layer | You want to understand three-tier code generation, transactions, and caching |
| 05 | `paozhu-guide-05-view-config.md` | Template engine and configuration system | You want to write pages, modify configs, or do hot reload |
| 06 | `paozhu-guide-06-longconn.md` | Long-connection protocol family | You want to use WebSocket / MQTT / Socket / Redis |
| 07 | `paozhu-guide-07-build-test-deploy.md` | Build, test, and deployment | You want to compile, strip features, add tests, or go live |
| Overview | `2026-12-08-paozhu-architecture-analysis.md` | Complete architecture and system analysis | You want a comprehensive deep read with full line-number references |

---

## Suggested Reading Paths

**Newcomers (1 hour to build mental model)**
```
01 Structure & Runtime Model → 02 HTTP Core → 04 ORM → 05 Templates & Config
```

**Modifying internals (protocol / performance)**
```
02 HTTP Core → 03 HTTP/2 → 07 Build & Test → Risk section of the overview doc
```

**Writing business features**
```
01 (annotation routing section) → 04 ORM → 05 Templates & Config → 06 Long Connections (as needed)
```

**Troubleshooting production issues**
```
03 (h2 boundaries) → 04 (cache invalidation & transactions) → 05 (config hot reload) → Tradeoff table in overview
```

---

## Three Design Threads Running Through the Entire Project

When reading any module, keeping these three threads in mind helps understand the author's tradeoffs:

1. **Code generation in exchange for developer productivity**
   `controller/include/`, `orm/`, `models/`, `viewsrc/` are all generated artifacts. Annotations `//@urlpath`, schema DDL, and HTML templates are the "sources"; C++ code is the "product". Modifying products directly will be overwritten on the next build.

2. **Connection-level serialization in exchange for concurrency correctness**
   Each connection binds one `io_context` and one `strand`. All stream / protocol coroutines run on the same strand, while write operations are handled by a single writer coroutine. Locks are only retained at a few cross-thread dispatch points.

3. **Compile-time feature stripping in exchange for zero-dependency deployment**
   Roughly 20 `ENABLE_*` switches determine which capabilities get compiled in. The output is a single executable. The tradeoff is a more complex build phase, and generated-artifact consistency must be enforced through process.

---

## Common Conventions (applies to all modules)

- **Path references**: `path:line` in documents are paths and line numbers relative to `/Users/hzq/paozhu`.
- **Read-only analysis**: This document set is based on static source reading. No source files were modified.
- **Source of truth**: `AGENTS_CN.md` (development specification, 111 KB) and 345 audit documents under `docx/` are the project's own authoritative descriptions. This document set is a structured distillation for users.
- **Version baseline**: 2026-12-08. Known HTTP/2 boundaries, ORM cache limitations, etc. are based on the code and documents as of this date.
