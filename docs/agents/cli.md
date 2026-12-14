# `./bin/paozhu_cli` commands · see also [view compilation](views.md) and [ORM generation](models.md)
- `json` scans libs/ for structs annotated `//@reflect json to_json from_json` and generates reflection code.
- `dbconvert cms pg` migrates cms to pg. Append `force` to overwrite existing tables.
- `dbdump-schema cms ./schema.sql` exports table structures.
- `dbdump-all cms ./dump.sql` includes data. Either export accepts optional `-target=pg` or `-target=mysql` for SQL dialect.
