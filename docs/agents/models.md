<!-- source: 810-811 -->
## V. ORM Usage Guide
<!-- /source -->

<a id="s5-1"></a>

<!-- source: 812-849 -->
### 5.1 Generating ORM Code

Use the CLI tool to automatically generate ORM code from a live database:

```bash
# One command per DB tag (the tag is the section name in conf/orm.conf)
./bin/paozhu_cli orm default   # MySQL tables of [default]   -> orm/include/,   models/include/
./bin/paozhu_cli orm cms       # MySQL tables of [cms]       -> orm/cms/include/, models/cms/
./bin/paozhu_cli orm pg        # PostgreSQL tables of [pg]   -> orm/pg/include/,  models/pg/
./bin/paozhu_cli orm lite      # SQLite tables of [lite]     -> orm/lite/include/, models/lite/
```

**The templates are not compiled.** `vendor/httpserver/include/mysqlorm.hpp`,
`sqliteorm.hpp` and `postgresqlorm.hpp` are code-generation templates: `paozhu_cli orm`
reads them as text and copies the whole class body into every generated `_opsql.h`.
Editing a template therefore changes **nothing** at build time — the generated files keep
the body they were generated from. After any change to a template, or to `orm_common.h`,
regenerate every tag you use and rebuild; otherwise queries built through the new API
silently keep the old behaviour (typically returning 0 rows).

### 5.2 Model File Composition

Each table corresponds to these files (`{tag}` is the DB tag; omitted for `default`):

- `orm/{tag}/include/{table}_base.h` – field metadata, `cols` enum, row `meta` struct
  (auto-generated, do not modify manually)
- `orm/{tag}/include/{table}_opsql.h` – SQL operation layer: a full copy of the template
  body plus the per-table column switch and the generated per-field DSL
  (auto-generated, do not modify manually)
- `orm/{tag}/{table}_opsql.cpp` – only for tables with foreign keys: out-of-line
  specializations of the `oneXXX` / `manyXXX` accessors
- `models/{tag}/ModelName.cpp` + `models/{tag}/include/ModelName.h` – the concrete model
  class that binds the two templates above, e.g.
  `class Fortune : public fortune_opsql<Fortune, fortune_base>`

`orm/orm.h` includes the models of every tag, so one `#include "orm.h"` gives access to
`orm::Fortune`, `orm::cms::Article`, `orm::pg::Fortune` and `orm::lite::Fortune`.
<!-- /source -->

<!-- source: 1627-1640 -->
### 6.2 ORM Generation

```bash
# Generate ORM code for one DB tag (section name in conf/orm.conf)
./bin/paozhu_cli orm default
./bin/paozhu_cli orm cms
./bin/paozhu_cli orm pg
./bin/paozhu_cli orm lite
```

Always re-run this for every tag after editing `vendor/httpserver/include/{mysql,sqlite,
postgresql}orm.hpp` or `orm_common.h`: the generated `_opsql.h` files embed a copy of the
template body, so an unregenerated tree keeps compiling the old code ([§5.1](#s5-1)).
<!-- /source -->

<!-- source: 1998-2005 -->
### 10.2 Adding a New Database Model

1. Create the table in the database.
2. Run `./bin/paozhu_cli orm <tag>` to generate ORM code.
3. Add business logic to `models/<tag>/ModelName.cpp`.
4. Access data in controllers via `orm::<tag>::ModelName()` (`orm::ModelName()` for the
   default tag).
<!-- /source -->

<!-- source: 2030-2041 -->
## XI. Frequently Asked Questions

**Q: How can I add a new database connection?**  
Add a new section in `conf/orm.conf`, run `./bin/paozhu_cli orm <tag>` to generate its
models, then use the matching namespace (`orm::<tag>::ModelName`) in your code.

**Q: Can ORM code be modified manually?**  
The `_base.h` and `_opsql.h` files are auto‑generated and should not be manually
modified. Business logic belongs in the model classes under `models/`. Changing the
shared behaviour instead means editing the templates under `vendor/httpserver/include/`,
and that requires regenerating every tag afterwards — see [§5.1](#s5-1).
<!-- /source -->
