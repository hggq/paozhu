# Configuration examples in conf/ · [server.conf](../../conf/server.conf) `[default]`
- Threads: threadmax=1024, threadmin=5, cothreadnum=8 (coroutines). Ports: httpport=80, httpsport=443.
- Primary mainhost=www.hggq.com, certificate_chain_file=www.hggq.com.pem, private_key_file=www.hggq.com.key, DH file dh4096.pem.
- Source paths: modelspath=./models, viewpath=./view, controlpath=./controller.
- Runtime paths: temppath=./temp, logpath=./log, wwwpath=./www/default (web root).
- http2_enable=1, debug_enable=1, deamon_enable=0 (daemon). Upload limit upload_max_size=16777216 (16 MiB).
- Renewal switch acme_auto=0, daily hour acme_every_day=7, OCSP update interval ocsp_intv_time=14400 seconds.
- session_type=1 (0 file, 1 memory, 2 Redis per config, though serverconfig.cpp maps 2 to 0).
- static_file_compress_cache=1 controls only compressed L2 disk storage. At 0 still send br/gzip without touching temp/.
- send_compress_enable=1 controls compressed responses. At 0 static files always go out raw.
## [orm.conf](../../conf/orm.conf) sections name the tag for `paozhu_cli orm <tag>`, `model.dbtag` and generated `orm::db_conn("cms")`
- type=main (primary) or second (replica), dbname, user, password, pretable (prefix), maxpool=5 (cap), charset=utf8mb4.
- mysql (host=127.0.0.1, port=3306): default benchmarks (world, fortune, fk_parent, fk_child), cms system, docs documentation.
- Tests: pg (dbtype=postgresql, port=5432), lite (dbtype=sqlite, host=./docs/sqlite_lite.db, empty port).
- Optional ssl=ON, sslverify=ON for chain verification, sslhost for certificate domain.
## [acme.conf](../../conf/acme.conf) · `[info]` requires email. Work acme_path=./acme, cert_path=./conf, days_remain=10 days before expiry
- `[zerossl]` server_url=https://acme.zerossl.com/v2/DV90, eab_kid (key ID), eab_hmac_key (HMAC key).
