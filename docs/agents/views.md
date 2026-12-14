<!-- source: 1672-1712 -->
## VII. View Template Development

### 7.1 View Template Location

View templates reside in the `view/` directory, organised into subdirectories by function:
- `view/admin/` – Admin views
- `view/home/` – Home views
- `view/login/` – Login views

### 7.2 View Rendering

```cpp
// Render views in controllers
client.view("admin/main");       // Renders view/admin/main.html
client.view("home/header");      // Renders view/home/header.html
```

### 7.3 Passing Variables to Views

```cpp
// Set view variables in controllers
client.val["title"] = "Page Title";
client.val["user"]["name"] = "John Doe";
client.val["list"].set_array();
client.val["list"].push(item);

// Use in view templates
// <%c echo<<obj["title"].as_string(); %>      - output variable
// <%c echo<<obj["user"]["name"].as_string(); %> - access nested object
// <%c ... %> - embed C++ code
```

### 7.4 Compiling Views to C++

View templates are compiled into C++ source files in `viewsrc/` via the CLI tool:

```bash
./bin/paozhu_cli view          # Incremental compilation
./bin/paozhu_cli view force    # Full compilation
```
<!-- /source -->

<!-- source: 322-370 -->
### 4.5 Themed Views (`theme_view`)

`theme_view` is a view‑rendering method that supports multi‑theme / multi‑tenant setups. Unlike `view`, it automatically adds a path prefix based on the `themes` configuration of the current domain.

```cpp
// view: renders view/front/producthome.html directly
peer->view("front/producthome");

// theme_view: if the current domain has themes = "saas1",
// it actually renders view/saas1/front/producthome.html.
// If no themes is set, it is equivalent to peer->view("front/producthome").
peer->theme_view("front/producthome");
```

**Usage examples** (the declaration of `theme_view` is in `vendor/httpserver/include/httppeer.h`):
```cpp
peer->theme_view("front/producthome");
peer->theme_view("front/productcatalogue");
peer->theme_view("front/producttopic");
peer->theme_view("front/productlist");
peer->theme_view("front/productbrand");
peer->theme_view("front/productsearch");
```

**Configuration** (in domain configuration files):
```ini
[saas1.example.com]
themes = saas1              ; Theme directory name, prepended to view paths
themes_url = /saas1/        ; Static resource URL prefix for the theme
```

**Related APIs**:

```cpp
// Get the current domain's theme name
std::string theme = peer->get_theme();     // Returns "saas1" or ""

// Manually concatenate theme path and then use view (not recommended, only for compatibility)
std::string viewfile = peer->get_theme();
if (!viewfile.empty()) viewfile += "/";
viewfile += "front/productcatalogue";
peer->view(viewfile);  // Equivalent to peer->theme_view("front/productcatalogue")

// Get the current domain's theme URL prefix (for static assets in templates)
std::string themeUrl = peer->get_themeurl();  // Returns "/saas1/" or ""
```

**Use cases**: Serving the same system to multiple tenants (SaaS) with different domains and theme template directories (e.g., `view/saas1/`, `view/saas2/`). Controllers use `theme_view` uniformly without caring about the specific theme name.
<!-- /source -->

<!-- source: 2006-2012 -->
### 10.3 Adding a New View

1. Create an HTML template under `view/`.
2. Use `<%c echo<<obj["var"].to_string(); %>` to output variables.
3. Run `./bin/paozhu_cli view` to compile the view.
4. Render it in controllers via `client.view()`.
<!-- /source -->

<!-- source: 1617-1626 -->
### 6.1 View Compilation

```bash
# Compile modified views
./bin/paozhu_cli view

# Force recompile all views
./bin/paozhu_cli view force
```
<!-- /source -->

### Template FAQ

<!-- source: 2059-2064 -->
**Q: What special tags does the view template support?**  
- `<%c echo<<obj["variable"].to_string(); %>` – variable output
- `<%c echo<<obj["variable"].as_string(); %>` – output text (escaped by default, no `raw` syntax)
- `<%c cpp_code %>` – embed C++ code
- `<%c include_sub("home/header",obj); %>` – include sub‑template
<!-- /source -->

<!-- source: 1713-1714 -->
---
<!-- /source -->
