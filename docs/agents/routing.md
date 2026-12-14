# Route masks and RBAC
Use the same suffix chain after sync and coroutine annotations (spaces/tabs allowed before each colon).
`//@urlpath(test_mask_pre,comaskprehas):maskcode(1235):ratelimit(20,5):title("test name")`
- Use `:maskcode(n)` (unsigned int, default 0, clamps at UINT_MAX). Legacy `:123456` still parses but is unused.
- `:ratelimit(20,5)` sets rate_time=20 and rate_num=5. `vendor/httpcli/autopickcontrolmethod.hpp` requires
  decimal arguments for both suffixes. Missing/invalid values or unknown suffixes abort the build
  (`[ROUTE-ERROR]`, nonzero exit). Unknown names starting with `ma` suggest `:maskcode(...)`.
- Last mask and last title win. Bare `:title` and `:title()` silently give "". Raw `:title(text)` retains spaces
  and commas after trimming outer spaces/tabs and stripping one optional pair of double quotes.
  An unmatched edge quote stays with a `[ROUTE-WARN]`. C++ emission escapes inner quotes and backslashes
  transparently, so even input `\"` retains its backslash.
- Keep `)` out of titles. The first ends any argument list. In `:title(a (b)):maskcode(1234):ratelimit(20,5)`
  the title becomes `a (b` and unexpected text before the next colon silently drops both RBAC and throttling.
## Registration
`bin/paozhu_pre` emits `reg_raw(site,path,pre_sync,co_pre,reg_sync,co_reg,mask_code,rate_time,rate_num,title)`
in `common/autocontrolmethod.hpp`. See `reg_methold_mid_t` in `vendor/httpserver/include/httppeer.h`.
Manual calls default to mask 0 and title "" (`REG_*` omits both). Use distinct masks for separate permissions.
Duplicate nonzero masks per site only list paths in `[ROUTE-WARN]` after generation. Paths register and authorize separately.
`vendor/httpcli/autopickmethod.cpp` keys on pre, function, path, return type, mask, rates, title and header mtime.
Mask edits alone rebuild `controller/include/<name>.h` and the table next build. Touching the header invalidates too.
`libs/rbac/route_catalog.cpp` copies title into `rbac::route_entry` for display only (no routing or grant effect).
`/superadmin/registerfunc` shows it and initializes `sysperms.name` on insert (fallback urlpath). `urlname` stays urlpath.
Names from `/superadmin/rbac/perm` survive. Select flagged maskcode-drift rows to sync catalog masks from registrations.
## Dispatch
Before selection, action_pre ([co_]run_site_hooks) and static_pre (call_sync_regfun/co_call_regfun) see 0 and skip RBAC.
At each step (even jumps and flow stack pops) router::resolve/co_resolve sets `client.mask_code` for pre and handler.
`httppeer::clear()` resets it on each keep-alive request. HTTP/2 streams have separate peers.
Zero skips the hook and extra queries, preserving session/pre logic. Nonzero runs authorization before pre (absent hook → 403).
See `vendor/httpserver/include/router.h` for `route_auth_fn`, `set_route_auth_hook` and `route_auth_hook_ready`.
Routing ignores sessions, roles and DB. `startup/{main_dev,main_daemon}.cpp` install `libs/rbac/route_guard.cpp`
before run() inside paozhu-rbac:begin/end. Hook (peer,path,mask) returns 0 to allow or HTTP status (403 if denied).
- Missing session adminid → 401. Otherwise session userid (login's sysuser.companyid) 0 → 403. No global tenant.
  Ask an admin to bind the company. route_cache::allow rejects this before counting a miss or running six load queries.
- `libs/rbac/rbac.cpp` load_user_grants keeps each granted sysperms.maskcode per urlpath. A protected path needs
  one exact match via the logged-in user's role. Mismatch → 403 (maskcode drift). Never OR or test containment,
  which would let wider grants authorize subsets.
See [Chinese demo](../../controller/src/test_maskcode.cpp). /maskpre prints 0 then @exit. Adding :maskcode(1234) gates it first.
After grants, /maskprehas (1234) and /comaskprehas (1235) print the mask in pre (@ok) and again in the handler.
[/testcohandle](../../controller/src/test_co_handle.cpp) demonstrates coroutines alone, unmasked.
