<!-- source: 118-211 -->
## III. Configuration File Reference

### 3.1 server.conf – Server Configuration

```ini
[default]
; Thread settings
threadmax = 1024          ; Maximum threads
threadmin = 5             ; Minimum threads
cothreadnum = 8           ; Number of coroutine‑running threads

; Port settings
httpport = 80             ; HTTP port
httpsport = 443           ; HTTPS port

; SSL settings
mainhost = www.hggq.com   ; Primary domain
certificate_chain_file = www.hggq.com.pem    ; Certificate chain file
private_key_file = www.hggq.com.key         ; Private key file
dh4096.pem               ; DH parameters file

; Path settings
modelspath = ./models     ; Models directory
viewpath = ./view         ; Views directory
controlpath = ./controller; Controllers directory
temppath = ./temp         ; Temporary files directory
logpath = ./log           ; Logs directory
wwwpath = ./www/default   ; Web root directory

; Feature toggles
http2_enable = 1          ; HTTP/2 switch
debug_enable = 1          ; Debug mode
deamon_enable = 0         ; Daemon mode

; ACME settings
acme_auto = 0             ; Automatic SSL certificate renewal
acme_every_day = 7        ; Hour of day to run ACME
ocsp_intv_time = 14400    ; OCSP update interval (seconds)

; Session settings
session_type = 1          ; 0=file 1=memory 2=redis
static_file_compress_cache = 1  ; L2 disk persistence of compressed bodies only (0 = still compress br/gzip and send, never touch temp/)
send_compress_enable = 1  ; Master switch for sending compressed responses (0 = static files always served raw)

; Upload settings
upload_max_size = 16777216  ; Maximum upload size (16 MB)
```

### 3.2 orm.conf – Database Configuration

```ini
[section_name]     ; Database tag, e.g. default, cms, pg, lite
type = main        ; main (primary) or second (replica)
host = 127.0.0.1   ; Database host; for dbtype = sqlite this is the DB file path
port = 3306        ; Port (MySQL: 3306, PostgreSQL: 5432); empty for sqlite
dbname = database_name  ; Database name
user = username    ; Username
password = pass    ; Password
pretable =         ; Table prefix
maxpool = 5        ; Maximum connection pool size
dbtype = mysql     ; mysql | postgresql | sqlite
charset = utf8mb4  ; Character set
#ssl = ON          ; Enable SSL
#sslverify = ON    ; Verify certificate chain
#sslhost =         ; Certificate domain
```

A section name **is** the DB tag: it is what you pass to `paozhu_cli orm <tag>`, what
`model.dbtag` holds, and what generated code passes to `orm::db_conn("cms")`.

**Database tag conventions** (in this repository):
- `default` – benchmark tables (`world`, `fortune`, `fk_parent`, `fk_child`)
- `cms` – CMS system database
- `docs` – documentation database
- `pg` – PostgreSQL test database (`dbtype = postgresql`)
- `lite` – SQLite test database (`dbtype = sqlite`, `host = ./docs/sqlite_lite.db`, `port` empty)

### 3.3 acme.conf – ACME Certificate Configuration

```ini
[info]
acme_path = ./acme         ; ACME working directory
cert_path = ./conf         ; Certificate storage directory
email = your@email.com     ; Email address (mandatory)
days_remain = 10           ; Renew certificate this many days before expiry

[zerossl]
server_url = https://acme.zerossl.com/v2/DV90  ; ZeroSSL endpoint
eab_kid =                  ; EAB Key ID
eab_hmac_key =             ; EAB HMAC Key
```

---
<!-- /source -->
