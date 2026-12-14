from pathlib import Path
import subprocess

baseline = "aa32bb4519d2b4c8e329eca7343402a00a27f328"
src = subprocess.check_output(["git", "show", f"{baseline}:AGENTS.md"]).decode().splitlines()
def extract(*ranges):
    return "\n\n".join("\n".join(src[a-1:b]).strip("\n") for a,b in ranges)
def write(folder, name, content):
    path = Path(".context-lab",folder,name+".md")
    path.parent.mkdir(exist_ok=True,parents=True)
    path.write_text(content+"\n", encoding="utf-8",newline="\n")
root = extract((1,22),(111,114),(1927,1980),(1226,1237))
for variant in ["a","b"]:
    if variant == "a":
        routes = [
            ("controllers","Controllers, requests, route registration, filters, themes, coroutines and RBAC",[(212,809),(1984,1997),(1715,1735)]),
            ("orm","ORM usage and API, including asynchronous queries",[(810,1225),(1238,1614),(1736,1926)]),
            ("views","View templates, rendering, variables and compilation",[(1672,1714),(1617,1626),(2006,2012)]),
        ]
    else:
        routes = [
            ("controllers","Add or change a controller, route, pre-filter or request handler (§4.1–4.4, 8.1, 10.1)",[(212,321),(1984,1997),(1715,1735)]),
            ("views","Render a page, configure a tenant theme or compile views (§4.5, 6.1, VII, 10.3)",[(322,370),(1672,1714),(1617,1626),(2006,2012)]),
            ("crud","Complete CRUD controller example (§4.6)",[(371,462)]),
            ("async","Write coroutine handlers or async ORM operations (§4.7, 5.12)",[(463,621),(1423,1446)]),
            ("routing","Route annotations, titles, limits, mask codes, RBAC and grants (§4.8)",[(622,809)]),
            ("models","Generate models or change templates (§5.1–2)",[(810,849)]),
            ("queries","Query, group conditions, paginate or borrow connections (§5.3–5)",[(850,1013)]),
            ("writes","Insert, update or delete records (§5.6)",[(1014,1144)]),
            ("sql","Raw SQL and transaction details (see also Transactions above, §5.7)",[(1145,1225),(1238,1245)]),
            ("prepared","Bind parameters and execute prepared statements (§5.8)",[(1246,1299)]),
            ("relations","Joins, foreign keys and dialects (§5.9–11)",[(1300,1422)]),
            ("cache","Cache query results (§5.13)",[(1447,1614)]),
            ("api","Look up ORM chainable methods (§8.2)",[(1736,1926)]),
        ]
    nav = ["## Project guidance","", "Read the matching guidance for each part of the task. For a route rendering a template, combine controllers and views. For a database-backed handler, combine controllers and the relevant ORM guidance.",""]
    if variant=="b":
        nav += ["| Task | Guide |","| --- | --- |"]
    for name,label,ranges in routes:
        write(variant,name,extract(*ranges))
        link = f"[{name}]({name}.md)"
        nav.append(f"- {link} — {label}" if variant=="a" else f"| {label} | {link} |")
    write(variant,"AGENTS",root+"\n\n"+"\n".join(nav))

