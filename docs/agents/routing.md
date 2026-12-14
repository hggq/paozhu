<a id="s4-8"></a>

<!-- source: 622-809 -->
### 4.8 Route Mask Code (`mask_code`) — the RBAC dispatch switch

A registration entry can carry one `unsigned int`. Two things depend on it:

1. **Dispatch**: `mask_code != 0` means this route is protected by RBAC, and the router runs the
   authorization hook before that entry's pre filter. `mask_code == 0` means the route is not
   part of RBAC at all — the hook is never called, no extra query, and the old
   pre-filter/session behaviour stands on its own.
2. **Delivery**: the router also writes it onto the request (`client.mask_code`) before the pre
   filter runs, so the pre filter and its handler can read the same value.

The value is **not free-form**: it must match the `maskcode` column of the `sysperms` row that
registers this urlpath (see below), otherwise every request to that route is denied.

**Spelling** — the `:name(args)` chain after the closing parenthesis:

```cpp
//@urlpath(null,maskpre/check)
std::string test_mask_pre(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    client << "pre reads mask_code=" << client.mask_code << "<br />";
    if (client.mask_code == 0)
    {
        client << "mask is 0, pre stops this request";
        return "@exit";
    }
    client << "mask is not 0, pre lets it through";
    return "@ok";
}

//@urlpath(test_mask_pre,maskpre):ratelimit(20,5)          // mask 0 → RBAC not involved
std::string test_maskcode(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    client << "handler reads mask_code=" << client.mask_code;
    return "";
}

//@urlpath(test_mask_pre,maskprehas):maskcode(1234):ratelimit(20,5)  // RBAC-gated
std::string test_maskcodehas(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    client << "handler reads mask_code=" << client.mask_code;
    return "";
}

// A coroutine controller carries the mask the same way: only the signature differs, the suffix spelling does not.
//@urlpath(test_mask_pre,comaskprehas):maskcode(1235):ratelimit(20,5):title("test name")
asio::awaitable<std::string> test_comaskprehas(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    client << "handler reads mask_code=" << client.mask_code;
    co_return "";
}
```

**Parsing rules** — extracted by `vendor/httpcli/autopickcontrolmethod.hpp`. An unknown suffix and
a missing or invalid `maskcode` / `ratelimit` argument are **fatal**: the generator prints
`[ROUTE-ERROR]` and exits non-zero, so the build fails. Only an unpaired quote in `title` is still
a warning.

| Annotation tail | Result |
|-----------------|--------|
| no colon — `//@urlpath(null,foo)` | mask `0` |
| `//@urlpath(null,foo):maskcode(1234)` | `1234` |
| `//@urlpath(null,foo):maskcode(1234):ratelimit(20,5)` | `1234`, plus `rate_time=20`, `rate_num=5` |
| `//@urlpath(null,foo):123456` (legacy digits only) | `123456` — still parsed, but no route in this repo uses it any more; write `:maskcode(123456)` |
| spaces or tabs before each `:` (including between suffixes) | parsed as if they were absent |
| `:maskcode()` / `:maskcode` | **build fails**, `[ROUTE-ERROR] invalid maskcode` |
| `:maskcode(99999999999)` (past `UINT_MAX`) | `UINT_MAX`, clamped |
| `:maskcode(12abc)` | **build fails**, `[ROUTE-ERROR] invalid maskcode` |
| `:ratelimit(20)` / `:ratelimit(20,x)` | **build fails**, `[ROUTE-ERROR] invalid ratelimit` |
| `:unknown(...)` | **build fails**, `[ROUTE-ERROR] unknown route suffix` |
| `:maskode(...)` and other `ma`-prefixed typos | **build fails**, with `did you mean ':maskcode(...)'` |

**`:title(...)`** — the same chain, but the text is kept verbatim:

| Annotation tail | `title` stored on the entry |
|-----------------|-----------------------------|
| `//@urlpath(null,foo):title(test name)` | `test name` |
| `//@urlpath(null,foo):title("test name")` | `test name` — one wrapping pair of double quotes is stripped |
| `:title("name with spaces,and commas")` | kept as written; inner spaces and commas survive, because the title is read from the raw argument text, not from the comma-split args `maskcode`/`ratelimit` use |
| leading/trailing spaces or tabs around the text | trimmed |
| `:title(name")` / `:title("name)` | kept as written, plus `[ROUTE-WARN] title has an unpaired double quote` |
| `:title()` / `:title` | empty, no warning |
| two `:title(...)` suffixes | the last one wins, like `:maskcode(...)` |
| `:title(name (with a paren)):maskcode(1234)` — a `)` inside the text | title stops at the **first** `)` (leaving `name (with a paren`), the chain stops on the leftover text, and `:maskcode(1234)` is dropped with no warning — see below |

A `)` always ends the argument (same rule as the other suffixes), so a title cannot contain a
closing parenthesis — and it ends at the **first** one. Whatever follows that `)` must read as the
next `:name(args)` suffix; in the shape above the parser finds text where a `:` was expected, so
the suffix chain simply stops. Everything written after the title is then dropped silently, with no
`[ROUTE-WARN]` — and that tail is not harmless: a dropped `:maskcode(1234)` registers the route with
mask `0`, which means the route is not part of RBAC at all (see the dispatch switch above), and a
dropped `:ratelimit(20,5)` removes the traffic limit. Keep `)` out of a title.

The text is escaped into a C++ string literal when the table is written, so a quote or a backslash
inside a title is safe: `:title(he said "yes" twice)` and `:title(a name with a backslash \ in it)`
land in `reg_raw()` verbatim, with no warning as long as the text does not *start* or *end* with
`"`. Escaping is one-way: `:title("he said \"yes\"")` strips only the wrapping pair, so the
backslashes stay in the name.

**As an RBAC feature**: `:title(...)` is how a protected route names itself for the permission
directory, so the granted item reads the name written on the annotation instead of the raw path
`/admin/addproductpost`. The quote
form and the bare form are the same feature — the wrapper is gone before the value leaves the
generator, so nothing downstream has to know which spelling was written.

**Where the title goes**: `bin/paozhu_pre` emits it as the 10th argument of `reg_raw()` →
`reg_methold_mid_t::title` (`vendor/httpserver/include/httppeer.h`) →
`rbac::route_entry::title` (`libs/rbac/route_catalog.cpp`) → `/superadmin/registerfunc` shows it and,
when it first inserts a `sysperms` row, writes it into `sysperms.name` (falling back to the urlpath
when the route has no title). It is display-only: nothing in the router or the RBAC judgement reads
it, `urlname` stays the urlpath, and a row that already exists keeps the name an administrator set
on `/superadmin/rbac/perm`. Hand-written registrations get `""` — it is the default argument of
`reg_raw()`, and the `REG_*` macros do not pass one.

**How it reaches the request**: the annotation → `bin/paozhu_pre` emits it as the trailing
arguments of `reg_raw(site, path, pre_sync, co_pre, reg_sync, co_reg, mask_code, rate_time,
rate_num, title)` in `common/autocontrolmethod.hpp` → `reg_methold_mid_t::mask_code`
(`vendor/httpserver/include/httppeer.h`) → `router::resolve()` / `router::co_resolve()` assign
`peer->mask_code = h.mask_code;` at the top of every dispatch step, then — only when that value
is non-zero — call the hook. Hand-written registrations get `0`: it is the default argument of
`reg_raw()`, and the `REG_*` convenience macros do not pass one.

**The hook is injected by the application, not by the framework.** `vendor/httpserver/include/router.h`
declares only the contract — `using route_auth_fn = std::function<unsigned int(httppeer &, const
std::string &urlpath, unsigned int mask_code)>` plus `set_route_auth_hook()` /
`route_auth_hook_ready()` — and knows nothing about sessions, roles or databases: the return
value is the status code to write (`0` = allow, `401` = not logged in, `403` = no permission),
and the route layer never reads a session key. The implementation lives in `libs/rbac/route_guard.*`
and is installed by the entry points (`startup/main_dev.cpp`, `startup/main_daemon.cpp`, between
the `// paozhu-rbac:begin` / `// paozhu-rbac:end` sentinels) before `run()`. A masked route with
no hook installed is refused with 403 — fail-closed, never a silent allow.

**Two different refusals.** `libs/rbac/route_guard.cpp` answers `401` when the session has no
`adminid` (not logged in) and `403` when it has one but its tenant id — `session["userid"]`,
which login sets from `sysuser.companyid` — is `0`. `0` is not a reusable global layer, so such
an account is told to ask an administrator to bind it to a company rather than to log in again;
`route_cache::allow()` refuses the same shape before it counts a miss or runs the six load
queries.

**The mask is checked against `sysperms.maskcode`.** `libs/rbac/rbac.cpp::load_user_grants()`
loads the user's effective permissions as `urlpath → the maskcode of every granted row on that
path`, one value per row rather than an OR-merged mask; the request passes only when the urlpath
is in that set **and** one of those values equals the route mask exactly. So a route whose
annotation mask differs from every catalog value the user holds is a 403 with reason
`maskcode drift`. Bit containment was dropped on purpose: widening one catalog row would have
quietly granted routes whose mask is a subset of it. The `/superadmin/registerfunc` page lists
those rows (the maskcode-drift badge) and rewrites the catalog value from the registration table when you
tick them.

**It is per entry, not per request.** The assignment happens once per step of the chain, so a
jump (`return "/other/path"`) and a step popped off the flow stack re-read the mask of *their*
entry; nothing carries over from the previous step. `httppeer::clear()` zeroes the field and
runs for every keep-alive request, and each HTTP/2 stream has its own `httppeer`.

**Configuration-level hooks are not routes.** The site `action_pre` (`run_site_hooks` /
`co_run_site_hooks`) and `static_pre` (`call_sync_regfun` / `co_call_regfun`) run *before* a
route entry is chosen, so they always read `0` and are never gated by RBAC. The first step of the
dispatch chain, by contrast, is assigned before its pre filter is called.

**The mask is part of the codegen cache key**, together with the pre name, the function name,
the urlpath, the return type and the title (`vendor/httpcli/autopickmethod.cpp:234-246`) — editing
only the digits is enough to make the next build regenerate `controller/include/<name>.h` and the
registration table. The cache also stores the generated header's own mtime, so touching the `.h`
counts as a change too.

**One mask value per site, per urlpath group.** After generating the table, `bin/paozhu_pre`
groups every non-zero-mask route by `(site, mask_code)` and prints
`[ROUTE-WARN] mask_code 1234 duplicated in site *: /a, /b` when two routes in the same site share
one value. It is a warning, not an error: the routes still register, and RBAC still judges each
urlpath separately — but a shared value usually means the catalog rows were meant to be separable,
so pick distinct digits per route.

**Live demo**: `controller/src/test_maskcode.cpp` registers the three routes above (its output text,
and the `:title(...)` written on `/comaskprehas`, are Chinese strings — rendered in English in the
snippet above). `/maskpre` carries no maskcode, so RBAC never touches it and the pre prints
`mask_code=0` and stops there; add `:maskcode(1234)` to it and the same request first goes
through RBAC. `/maskprehas` carries `1234` and `/comaskprehas` carries `1235` (the coroutine
variant, same pre, same rule): each needs a `sysperms` row for its own urlpath whose `maskcode`
equals the route value, granted to a role bound to the logged-in user — after that the pre prints
the mask and the handler prints it again. `/testcohandle` (`controller/src/test_co_handle.cpp`)
carries no maskcode any more; it only demos coroutine dispatch.

---
<!-- /source -->
