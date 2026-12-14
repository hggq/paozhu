<!-- source: 1615-1616 -->
## VI. CLI Tool Usage
<!-- /source -->

For compilation and generation, see [view templates](views.md) and [ORM models](models.md).

<!-- source: 1641-1671 -->
### 6.3 JSON Reflection Generation

```bash
# Scan the libs directory and generate reflection code for structs annotated with [//@reflect json to_json from_json]
./bin/paozhu_cli json
```

### 6.4 Database Migration

```bash
# Migrate from cms to pg
./bin/paozhu_cli dbconvert cms pg

# Force migration (overwrite existing tables)
./bin/paozhu_cli dbconvert cms pg force
```

### 6.5 SQL Export

```bash
# Export table structures
./bin/paozhu_cli dbdump-schema cms ./schema.sql
./bin/paozhu_cli dbdump-schema cms ./pg.sql -target=pg      # Export as PG syntax

# Export structure + data
./bin/paozhu_cli dbdump-all cms ./dump.sql
./bin/paozhu_cli dbdump-all cms ./mysql.sql -target=mysql
```

---
<!-- /source -->
