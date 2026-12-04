#!/usr/bin/env python3
"""libretro_fetch.py -- download Libretro thumbnails to a local PC cache (only when YOU start it).

Source: the official Libretro thumbnail server, https://thumbnails.libretro.com/<System>/<Kind>/
(the same server RetroArch's thumbnail downloader uses; plain directory listings of PNG files
named after the No-Intro / Redump game names, with &*/:`<>?\\| replaced by "_").
<Kind> is Named_Boxarts, Named_Snaps or Named_Titles; <System> comes from systems.json.

Files land in <cache>/<system id>/<Kind>/<Game>.png -- the same folder names luaport_artpack.py
reads, so the cache IS the artwork folder for the pack. Files already in the cache (and valid
images) are reused, never downloaded again. Each download is written to <name>.png.part and
renamed only after it verifies as an image. Failures are retried (3 attempts, growing back-off)
and listed at the end; nothing else is affected.

Usage rights: the thumbnails are the games' publishers' artwork collected by the Libretro
project for use with emulators; they come with no licence to redistribute. Download them only
for your own console and do not share the resulting packs. LUAp0rt ships no artwork.
Automatic fallback: when the server's file list is unavailable (HTTP 404, outage), the same
images are listed and downloaded from Libretro's official GitHub repositories,
https://github.com/libretro-thumbnails/<repo> (repo name per system: systems.json "github").
Listing uses GitHub's public API (2 + one per image type requests per system; the anonymous
limit is 60 per hour); images come from raw.githubusercontent.com. Git symlinks are followed.

This module never touches a USB drive and never contacts a PS5."""
import html, http.client, io, json, os, posixpath, re, sys, threading, time, urllib.error, urllib.parse, urllib.request
from concurrent.futures import ThreadPoolExecutor, as_completed
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import imgsafe

BASE = os.environ.get("LUAPORT_LIBRETRO_BASE", "https://thumbnails.libretro.com")   # tests point this at a local server
UA = "LUAp0rt-artpack/1.0 (user-initiated thumbnail download)"
TIMEOUT = 60
GH_API = os.environ.get("LUAPORT_GITHUB_API", "https://api.github.com")             # tests point these at a local server
GH_RAW = os.environ.get("LUAPORT_GITHUB_RAW", "https://raw.githubusercontent.com")
GH_ORG = "libretro-thumbnails"

_tls = threading.local()                                                             # one kept-alive connection per thread and host
KEEPALIVE = os.environ.get("LUAPORT_KEEPALIVE", "1") != "0"

def _get_plain(url, timeout=TIMEOUT):
    req = urllib.request.Request(url, headers={"User-Agent": UA})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()

def _get(url, timeout=TIMEOUT):
    """GET with a kept-alive connection per thread and host (P2: thousands of small images no longer pay a new
    TLS handshake each). Anything unusual (redirect, dropped connection) falls back to a plain request, which
    also produces the usual urllib errors."""
    if not KEEPALIVE: return _get_plain(url, timeout)
    u = urllib.parse.urlsplit(url)
    if u.scheme not in ("http", "https"): return _get_plain(url, timeout)
    conns = _tls.__dict__.setdefault("conns", {})
    key = (u.scheme, u.netloc)
    path = (u.path or "/") + ("?" + u.query if u.query else "")
    for attempt in (0, 1):
        c = conns.get(key)
        try:
            if c is None:
                c = (http.client.HTTPSConnection if u.scheme == "https" else http.client.HTTPConnection)(u.netloc, timeout=timeout)
                conns[key] = c
            c.request("GET", path, headers={"User-Agent": UA, "Connection": "keep-alive"})
            r = c.getresponse(); body = r.read()
            if r.status == 200: return body
            if r.will_close: conns.pop(key, None); c.close()
            if 300 <= r.status < 400: break                         # a redirect: let urllib follow it
            raise urllib.error.HTTPError(url, r.status, r.reason, r.headers, io.BytesIO(body))   # the server's answer, asked once
        except urllib.error.HTTPError:
            raise
        except (http.client.HTTPException, OSError):
            conns.pop(key, None)
            try: c.close()
            except Exception: pass                                  # noqa
            if attempt: break                                       # a second failure: plain request (raises the real error)
    return _get_plain(url, timeout)

class ServerListingError(RuntimeError):
    """the server answered but has no listing (404): retrying or checking the connection will not help"""

def list_kind(system_name, kind_folder, retries=3):
    """[(game name, size text)] of one folder of the server, sorted by name."""
    url = f"{BASE}/{urllib.parse.quote(system_name)}/{kind_folder}/"
    last = None
    for attempt in range(retries):
        try:
            page = _get(url).decode("utf-8", "replace"); break
        except urllib.error.HTTPError as e:                         # C5: the server answered -- not a connection problem
            if e.code == 404:
                raise ServerListingError(f"the Libretro server has no file list at {url} (HTTP 404). The server may be down or "
                                         f"reorganised -- try again later, or use your own artwork folder instead.")
            last = e; time.sleep(1.5 * (attempt + 1))
        except Exception as e:                                      # noqa
            last = e; time.sleep(1.5 * (attempt + 1))
    else:
        raise RuntimeError(f"could not read the Libretro listing {url}: {last}")
    out = {}
    for m in re.finditer(r'<a href="([^"]+\.png)">[^<]*</a>\s*</td>\s*<td[^>]*>[^<]*</td>\s*<td[^>]*>\s*([^<\s]*)', page):
        out[urllib.parse.unquote(html.unescape(m.group(1)))[:-4]] = m.group(2)
    if not out:                                                     # plain listing variant: names only
        for m in re.finditer(r'href="([^"?/]+\.png)"', page):
            out.setdefault(urllib.parse.unquote(html.unescape(m.group(1)))[:-4], "")
    return sorted(out.items(), key=lambda t: (t[0].lower(), t[0]))

class GitHubListingError(RuntimeError):
    """GitHub answered, but the list cannot be used (missing repository, rate limit, incomplete list)"""

class SourcesUnavailable(RuntimeError):
    """neither the Libretro server nor the GitHub fallback could list this folder"""

def github_repo(sysentry):
    """repository name under github.com/libretro-thumbnails for a systems.json entry"""
    return sysentry.get("github") or sysentry["libretro"].replace(" ", "_")

def _gh_json(url):
    req = urllib.request.Request(url, headers={"User-Agent": UA, "Accept": "application/vnd.github+json"})
    try:
        with urllib.request.urlopen(req, timeout=TIMEOUT) as r:
            return json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        if e.code == 429 or (e.code == 403 and e.headers.get("X-RateLimit-Remaining") == "0"):
            raise GitHubListingError("GitHub's limit for anonymous file lists has been reached (60 per hour). "
                                     "Try again in about an hour; images already downloaded stay in the cache.")
        if e.code == 404:
            raise GitHubListingError(f"not found on GitHub (HTTP 404): {url}")
        raise

_gh_roots = {}
def list_kind_github(repo, kind_folder, retries=3):
    """([(game name, size text)] of <repo>/<kind_folder>/*.png, sorted by name; branch).
    A folder the repository does not have gives []. An incomplete (truncated) list is an error, never used."""
    last = None
    for attempt in range(retries):
        try:
            if repo not in _gh_roots:
                q = urllib.parse.quote(repo)
                branch = _gh_json(f"{GH_API}/repos/{GH_ORG}/{q}").get("default_branch") or "master"
                root = _gh_json(f"{GH_API}/repos/{GH_ORG}/{q}/git/trees/{urllib.parse.quote(branch)}")
                _gh_roots[repo] = (branch, {e["path"]: e for e in root.get("tree", [])})
            branch, top = _gh_roots[repo]
            node = top.get(kind_folder)
            if not node or node.get("type") != "tree": return [], branch
            t = _gh_json(f"{GH_API}/repos/{GH_ORG}/{urllib.parse.quote(repo)}/git/trees/{node['sha']}")
            if t.get("truncated"):
                raise GitHubListingError(f"GitHub returned an incomplete list for {repo}/{kind_folder}; a partial collection is never built.")
            out = {}
            for e in t.get("tree", []):
                n = e.get("path", "")
                if e.get("type") != "blob" or not n.lower().endswith(".png") or "/" in n: continue
                out[n[:-4]] = "" if e.get("mode") == "120000" else str(e.get("size", ""))   # symlink: its size is the link text
            return sorted(out.items(), key=lambda t: (t[0].lower(), t[0])), branch
        except GitHubListingError:
            raise
        except Exception as e:                                      # noqa: network trouble -> retry
            last = e; time.sleep(1.5 * (attempt + 1))
    raise RuntimeError(f"could not reach GitHub for {repo}/{kind_folder}: {last}")

LIST_MAX_AGE_H = float(os.environ.get("LUAPORT_LIST_MAX_AGE_H", "12"))               # 0 = always ask the servers

def _list_cache_path(cache, sysentry, kind_folder):
    return os.path.join(cache, "_lists", f"{github_repo(sysentry)}__{kind_folder}.json")

def list_kind_auto(sysentry, kind_folder, cache=None):
    """The Libretro server first; its GitHub repository automatically if the server's list is unavailable.
    Returns (entries, src, note): src goes to download(); note is None or a one-line explanation.
    With `cache` (the download cache folder) a list fetched less than LIST_MAX_AGE_H hours ago is reused, so
    adding a few games later costs no listing requests (GitHub allows 60 per hour without an account)."""
    lp = _list_cache_path(cache, sysentry, kind_folder) if cache else None
    if lp and LIST_MAX_AGE_H > 0 and os.path.exists(lp):
        try:
            d = json.load(open(lp, encoding="utf-8")); age = time.time() - d["t"]
            if 0 <= age < LIST_MAX_AGE_H * 3600 and d.get("repo") == github_repo(sysentry):
                return [tuple(e) for e in d["entries"]], d["src"], f"using the file list saved {max(1, int(age // 60))} minute(s) ago"
        except Exception:                                           # noqa: unreadable -> fetch again
            pass
    ents, src, note = _list_kind_live(sysentry, kind_folder)
    if lp:
        try:
            os.makedirs(os.path.dirname(lp), exist_ok=True)
            tmp = lp + ".tmp"
            with open(tmp, "w", encoding="utf-8") as f: json.dump({"t": time.time(), "repo": github_repo(sysentry), "src": src, "entries": ents}, f)
            os.replace(tmp, lp)
        except OSError:
            pass
    return ents, src, note

def _list_kind_live(sysentry, kind_folder):
    try:
        return list_kind(sysentry["libretro"], kind_folder), {"type": "server"}, None
    except Exception as e1:                                         # noqa
        why = "HTTP 404" if "404" in str(e1) else "not reachable"
    repo = github_repo(sysentry)
    try:
        ents, branch = list_kind_github(repo, kind_folder)
    except Exception as e2:                                         # noqa
        raise SourcesUnavailable(f"the Libretro thumbnail server's list is unavailable ({why}), and the GitHub backup "
                                 f"(github.com/{GH_ORG}/{repo}) failed too: {e2}")
    return ents, {"type": "github", "repo": repo, "branch": branch}, \
        f"the Libretro server's list is unavailable ({why}); using Libretro's official GitHub repository {GH_ORG}/{repo} instead"

def size_estimate(entries):
    """bytes, from the listing's size column (e.g. '52K', '1.2M'); None if the server gave none"""
    tot, seen = 0, 0
    for _, s in entries:
        m = re.match(r"^([\d.]+)([KMG]?)$", s or "")
        if not m: continue
        tot += float(m.group(1)) * {"": 1, "K": 1024, "M": 1024 ** 2, "G": 1024 ** 3}[m.group(2)]; seen += 1
    return int(tot / seen * len(entries)) if seen else None

def safe_name(name):
    return re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", name).rstrip(" .")

def _valid_image(path):
    """the picture decodes -- strictly, or after ignoring damaged OPTIONAL PNG data as browsers do (imgsafe)"""
    return imgsafe.check_image(path)[0]

def _sweep_part(folder):
    for fn in os.listdir(folder):
        if fn.endswith(".part"):
            try: os.remove(os.path.join(folder, fn))
            except OSError: pass

def _is_image_bytes(b):
    return b[:8] == b"\x89PNG\r\n\x1a\n" or b[:3] == b"\xff\xd8\xff"

def _src_url(src, system_name, rel):
    """rel: path below the system folder, e.g. 'Named_Boxarts/Game (USA).png'"""
    if src and src.get("type") == "github":
        return f"{GH_RAW}/{GH_ORG}/{urllib.parse.quote(src['repo'])}/{urllib.parse.quote(src['branch'])}/{urllib.parse.quote(rel)}"
    return f"{BASE}/{urllib.parse.quote(system_name)}/{urllib.parse.quote(rel)}"

def _fetch_image(src, system_name, kind_folder, name):
    rel = f"{kind_folder}/{name}.png"
    data = _get(_src_url(src, system_name, rel))
    for _ in range(3):                                              # GitHub: a git symlink arrives as its target path
        if _is_image_bytes(data) or not (src and src.get("type") == "github") or len(data) > 1024: break
        try: target = data.decode("utf-8").strip()
        except UnicodeDecodeError: break
        if "\n" in target or not target.lower().endswith(".png"): break
        rel = posixpath.normpath(posixpath.join(posixpath.dirname(rel), target))
        if rel.startswith("..") or rel.startswith("/"): raise ValueError("link points outside the repository")
        data = _get(_src_url(src, system_name, rel))
    return data

def download(system_id, system_name, kind_folder, names, cache, workers=4, retries=3, progress=None, stop=None, src=None):
    """Download names (game names, no .png) into cache/<system_id>/<kind_folder>/ from src: None or
    {"type": "server"} = the Libretro server, {"type": "github", ...} (from list_kind_auto) = GitHub.
    Every file is verified as an image before it is kept. Partial files (<name>.png.part) are removed
    on failure, on Ctrl+C, and at the start of the next run.
    Returns dict(new=, cached=, failed=[(name, reason)], folder=)."""
    folder = os.path.join(cache, system_id, kind_folder)
    os.makedirs(folder, exist_ok=True)
    _sweep_part(folder)                                             # leftovers of an earlier cancelled run
    stop = stop or threading.Event()
    res = {"new": 0, "cached": 0, "failed": [], "folder": folder}
    lock = threading.Lock(); done = [0]
    todo = []
    for n in names:
        p = os.path.join(folder, safe_name(n) + ".png")
        if imgsafe.quick_ok(p): res["cached"] += 1                   # verified when it was downloaded (P2: no second decode of every cached file)
        else: todo.append((n, p))
    total = len(todo)
    if progress: progress(0, total, res)
    def one(n, p):
        last = "?"
        tmp = p + ".part"
        for attempt in range(retries):
            if stop.is_set(): return n, "cancelled"
            try:
                data = _fetch_image(src, system_name, kind_folder, n)
                if stop.is_set(): return n, "cancelled"
                with open(tmp, "wb") as f: f.write(data)
                if not _valid_image(tmp): raise ValueError("not a valid image")
                if stop.is_set(): os.remove(tmp); return n, "cancelled"
                os.replace(tmp, p)
                return n, None
            except Exception as e:                                  # noqa
                if os.path.exists(tmp):
                    try: os.remove(tmp)
                    except OSError: pass
                last = f"{e.__class__.__name__}: {e}"
                if "HTTP Error 404" in last or "not a valid image" in last or "outside the repository" in last: break   # retrying will not help
                time.sleep(min(8, 1.0 * (2 ** attempt)))
        return n, last
    ex = ThreadPoolExecutor(max_workers=max(1, workers))
    try:
        futs = [ex.submit(one, n, p) for n, p in todo]
        for fut in as_completed(futs):
            n, err = fut.result()
            with lock:
                done[0] += 1
                if err: res["failed"].append((n, err))
                else: res["new"] += 1
                if progress: progress(done[0], total, res)
    except BaseException:                                           # Ctrl+C (or a callback error): stop cleanly, no partial files
        stop.set()
        try: ex.shutdown(wait=False, cancel_futures=True)
        except TypeError: ex.shutdown(wait=False)                   # Python 3.8
        _sweep_part(folder)
        raise
    ex.shutdown(wait=True)
    res["failed"].sort()
    return res

if __name__ == "__main__":                                          # small manual check: list counts
    for sysname in sys.argv[1:] or ["Nintendo - Game Boy Advance"]:
        for k in ("Named_Boxarts", "Named_Snaps", "Named_Titles"):
            e = list_kind(sysname, k); print(f"{sysname} / {k}: {len(e)} images, ~{(size_estimate(e) or 0) / 1e6:.0f} MB")
