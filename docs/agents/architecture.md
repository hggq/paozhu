<!-- source: 23-110 -->
## II. Directory Structure

```
paozhu/
├── conf/                          # Configuration files
│   ├── server.conf                # Main server configuration
│   ├── orm.conf                   # Database connection settings
│   ├── acme.conf                  # ACME certificate settings
│   └── ...                        # Other configuration and SQL files
│
├── controller/                    # Controller layer
│   ├── include/                   # Controller headers (auto-generated from controller/src at build time; do not edit)
│   │   ├── admin/                 # Admin controllers
│   │   └── test*.h               # Functional test controllers
│   └── src/                       # Controller implementations
│       ├── admin/                 # Admin implementations
│       └── test*.cpp              # Functional test implementations
│
├── models/                        # Data model layer (one tree per DB tag)
│   ├── cms/                       # CMS-related models (MySQL)
│   ├── pg/                        # PostgreSQL models
│   ├── lite/                      # SQLite models
│   └── include/                   # Models of the default DB tag
│
├── orm/                           # ORM layer (auto-generated)
│   ├── cms/include/               # CMS ORM operation classes
│   │   ├── *_base.h               # Base field definitions (auto-generated)
│   │   └── *_opsql.h              # SQL operation intermediate layer (auto-generated)
│   ├── pg/include/                # PostgreSQL variants of the same layout
│   ├── lite/include/              # SQLite variants of the same layout
│   ├── include/                   # Generated files of the default DB tag
│   ├── {table}_opsql.cpp          # Out-of-line oneXXX/manyXXX bodies for FK models
│   └── orm.h                      # ORM unified entry (includes every dialect)
│
├── view/                          # View templates (HTML)
│   ├── admin/                     # Admin views
│   ├── home/                      # Home views
│   └── ...                        # Other views
│
├── viewsrc/                       # Compiled view artifacts (C++ sources)
│   ├── include/                   # View registration headers
│   └── view/                      # View implementations
│
├── vendor/                        # Third‑party / internal libraries
│   ├── httpserver/                # HTTP server core
│   │   ├── include/               # Server headers
│   │   │   ├── request.h          # HTTP request handling
│   │   │   ├── httppeer.h         # HTTP request/response handler
│   │   │   ├── router.h           # URL routing
│   │   │   └── ...               # Other headers
│   │   └── src/                   # Server implementations
│   ├── httpcli/                   # CLI tools (code generators)
│   ├── pzexcel/                   # Excel read/write
│   ├── pzword/                    # Word document generation
│   ├── pzzip/                     # ZIP compression/decompression
│   ├── pzimage/                   # Image processing (JPG/PNG)
│   ├── pzcharts/                  # SVG chart generation
│   ├── webpdf/                    # HTML to PDF conversion
│   ├── sms/                       # SMS sending
│   └── webpay/                    # WeChat / Alipay payments
│
├── libs/                          # Business utility libraries
│   ├── img/                       # Image upload handling
│   ├── markdown/                  # Markdown to HTML conversion
│   ├── pinyin/                    # Chinese to Pinyin conversion
│   ├── ipdata/                    # IP geolocation lookup
│   ├── rbac/                      # RBAC runtime: catalog load + grant cache + route hook
│   └── types/                     # Common type definitions
│
├── common/                        # Common definitions
│   ├── autorestfulpaths.hpp       # RESTful path registration
│   ├── reghttpmethod.hpp          # HTTP method registration
│   ├── autocontrolmethod.hpp      # Controller method registration (auto-generated from controller/src at build time; do not edit)
│   └── ...
│
├── sockets/                       # Socket extensions
├── websockets/                    # WebSocket support
├── startup/                       # Program entry points
│   ├── main_dev.cpp               # Development mode entry
│   ├── main_daemon.cpp            # Daemon mode entry
│   └── main_docker.cpp            # Docker entry
│
├── www/                           # Web static file root
├── docs/                          # Example resources (images, fonts, etc.)
├── CMakeLists.txt                 # CMake build configuration
└── AGENTS.md                      # This document
```
<!-- /source -->

[Generated file ownership](../../AGENTS.md#generated-files)

<!-- source: 115-117 -->
---
<!-- /source -->
