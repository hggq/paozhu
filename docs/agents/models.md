# Generate models from a live database
Add connections as sections in `conf/orm.conf`. Create the table, then run `./bin/paozhu_cli orm <tag>` per section name.
Tags include MySQL `default` and `cms`, PostgreSQL `pg` and SQLite `lite`. Omit the tag directory and namespace for `default`.
- Do not hand-edit either generated header in `orm/<tag>/include/`. Each table's `<table>_base.h` defines
  field metadata, enum `cols` and row struct `meta`. Its `<table>_opsql.h` adds SQL, a column switch and per-field DSL.
- Only foreign-key relationships generate `orm/<tag>/<table>_opsql.cpp` with out-of-line `oneXXX`/`manyXXX` specializations.
- Put business logic in `models/<tag>/ModelName.cpp`. Its `include/ModelName.h` binds both layers,
  e.g. `class Fortune : public fortune_opsql<Fortune, fortune_base>`.
- In controllers, `#include "orm.h"` (`orm/orm.h`) covers all tags. Call `orm::<tag>::ModelName()`,
  e.g. `orm::Fortune()`, `orm::cms::Article()`, `orm::pg::Fortune()` or `orm::lite::Fortune()`.
- For shared behavior edit `vendor/httpserver/include/{mysql,postgresql,sqlite}orm.hpp`. The CLI copies the full class
  body as text into each opsql header. Rebuilding alone compiles stale copies (often silently returning zero rows).
  After any template or `orm_common.h` edit, always regenerate every tag in use and rebuild.
