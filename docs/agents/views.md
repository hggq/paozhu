# HTML views
Create templates by function under `view/` (admin, home, login). Controllers pass `client.val` as `obj`.
Set `client.val["title"]` or `client.val["user"]["name"]`. For `auto &list = client.val["list"];` call `list.set_array()`, then `list.push(item)`.
Run `./bin/paozhu_cli view` for changed templates or append `force` for all. C++ goes to `viewsrc/`.
Then render `view/admin/main.html` with `client.view("admin/main")`, independent of theme.
Embed C++ as `<%c echo<<obj["title"].to_string(); %>` or `<%c echo<<obj["user"]["name"].as_string(); %>`.
The documented `as_string()` default is escaped text (no `raw` syntax). In `vendor/httpserver/src/request.cpp`, strings pass through unchanged.
Include a sub-template with `<%c include_sub("home/header",obj); %>`.
## Tenant themes (`vendor/httpserver/include/httppeer.h`)
In each domain section like `[saas1.example.com]`, set `themes = saas1` and `themes_url = /saas1/`.
Use `peer->theme_view("front/producthome")` across tenants. It prepends `saas1/` here and acts like `view` without a theme.
`peer->get_theme()` returns the directory name and `peer->get_themeurl()` the static asset URL prefix, each empty if unset.
Manual prefixing before `view` is discouraged except for compatibility. Append `/` to the theme name only if nonempty.
