/* web.c -- see web.h. Compiled only in the Emscripten build. */
#include "web.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include "app.h"
#include "filedlg.h"
#include "cfg.h"
#include "os.h"
#include "app_remote.h"
#include <sys/stat.h>
#include "sokol_app.h"

/* Settings are not kept in the browser: a stale file from an older build (or another
   browser profile) once hid the floor and shadows, so every page load starts from the
   defaults. What an earlier build stored in localStorage is removed. */
EM_JS(void, web_settings_forget, (void), {
    try { localStorage.removeItem('ccxview.ini'); } catch (e) {}
});
EM_JS(void, web_set_title, (const char* title), {
    try { document.title = UTF8ToString(title); } catch (e) {}
});
EM_JS(void, web_download, (const char* path), {
    var p = UTF8ToString(path), data;
    try { data = FS.readFile(p); } catch (e) { return; }
    var a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([data]));
    a.download = p.substring(p.lastIndexOf('/') + 1);
    a.click();
    setTimeout(function() { URL.revokeObjectURL(a.href); }, 10000);
});
/* The picker takes several files at once, so a .frd can come with its .dat /
   .inp / .sta siblings. kind (CV_DLG_*): 0 a model (an .stl too), 1 an STL to
   import, 2 the .frd to compare with. Module.cvPick: 1 running, 2 done, 0 cancelled. */
EM_JS(void, web_pick_start, (int kind), {
    if (Module.cvPickHost && kind != 1) { Module.cvPick = 1; Module.cvPickHost(kind); return; }
    var inp = document.getElementById('cv_open');
    if (!inp) {
        inp = document.createElement('input');
        inp.type = 'file'; inp.multiple = true; inp.id = 'cv_open';
        inp.style.display = 'none';
        document.body.appendChild(inp);
        inp.addEventListener('cancel', function() { Module.cvPick = 0; });
        inp.addEventListener('change', async function() {
            var files = Array.from(inp.files);
            inp.value = "";
            if (!files.length) { Module.cvPick = 0; return; }
            try { FS.mkdir('/open'); } catch (e) {}
            var rank = Module.cvPickKind == 1 ? { stl: 0 } : Module.cvPickKind == 2 ? { frd: 0 } : { frd: 0, inp: 1, fbd: 2, dat: 3, stl: 4 };
            var best = null, bestRank = 9;
            for (var f of files) {
                var buf = new Uint8Array(await f.arrayBuffer());
                FS.writeFile('/open/' + f.name, buf);
                var ext = f.name.split('.').pop().toLowerCase();
                if (ext in rank && rank[ext] < bestRank) { best = '/open/' + f.name; bestRank = rank[ext]; }
            }
            Module.cvPickPath = best;
            Module.cvPick = best ? 2 : 0;
        });
    }
    Module.cvPickKind = kind;
    inp.accept = kind == 1 ? '.stl' : kind == 2 ? '.frd' : '.frd,.inp,.dat,.fbd,.sta,.cvg,.stl,.cel,.nam';
    Module.cvPick = 1;
    inp.click();
});
EM_JS(int, web_pick_state, (void), { return Module.cvPick === undefined ? -1 : Module.cvPick; });
EM_JS(int, web_pick_path, (char* out, int n), {
    if (!Module.cvPickPath) return 0;
    stringToUTF8(Module.cvPickPath, out, n);
    Module.cvPick = -1;
    return 1;
});

void cv_web_init(void) { web_settings_forget(); }

/* A blocking read from the extension's server (vscode/fieldhttp.js): nothing else runs
   meanwhile, so the heap does not move under `out`. */
EM_JS(int, web_read, (const char* what, double from, char* out, double nbytes, char* err, int errn), {
    out >>>= 0;
    var why = 'this page has no server to read fields from';
    if (Module.cvFields) try {
        var t0 = performance.now();
        for (var at = 0; at < nbytes; ) {
            var x = new XMLHttpRequest();
            x.open('GET', Module.cvFields.url + UTF8ToString(what) + '/' + (from + at) + '/' + (nbytes - at), false);
            x.overrideMimeType('text/plain; charset=x-user-defined');
            x.send();
            var s = x.responseText;
            if (s.charAt(0) !== 'K') { why = s.substring(1) || 'the field server refused'; break; }
            var n = s.length - 1;
            if (!n || at + n > nbytes) { why = 'a field of the wrong size'; break; }
            for (var i = 0, h = HEAPU8, p = out + at; i < n; i++) h[p + i] = s.charCodeAt(i + 1) & 255;
            at += n;
        }
        if (at >= nbytes) {
            if (Module.print && nbytes > 1e6) Module.print('read ' + UTF8ToString(what) + ': ' + (nbytes / 1e6).toFixed(1) + ' MB in ' + Math.round(performance.now() - t0) + ' ms');
            return 1;
        }
    } catch (e) { why = 'cannot reach the field server: ' + e.message; }
    stringToUTF8(why, err, errn);
    return 0;
});
bool cv_web_read(const char* what, size_t from, float* out, size_t nbytes, char* err, size_t errn) {
    return web_read(what, (double)from, (char*)out, (double)nbytes, err, (int)errn) != 0;
}

/* a host of the page (the VS Code extension) reloads the model and takes files written
   beside it; without one these say no */
EM_JS(int, web_ask_reload, (void), { if (!Module.cvReload) return 0; Module.cvReload(); return 1; });
bool cv_web_ask_reload(void) { return web_ask_reload() != 0; }
EMSCRIPTEN_KEEPALIVE void cv_web_reload(void) { app_reload_now(); }
EM_JS(int, web_beside, (const char* path), {
    if (!Module.cvBeside) return 0;
    var p = UTF8ToString(path);
    var send = function(f) {
        Module.cvBeside(f.indexOf("/ccx/") == 0 ? f.substring(5) : f, FS.readFile(f));
        FS.unlink(f);
    };
    try {
        if (FS.isDir(FS.stat(p).mode)) FS.readdir(p).forEach(function(n) { if (n != "." && n != "..") send(p + "/" + n); });
        else send(p);
    } catch (e) { console.warn("export: " + p + ": " + (e.message || e.errno || e)); }
    return 1;
});
bool cv_web_beside(const char* path) { return web_beside(path) != 0; }

/* from the page's script, before main: a file it read into the heap itself */
EMSCRIPTEN_KEEPALIVE int cv_web_file(const char* path, char* data, size_t size, int once) {
    return cv_map_hold(path, data, size, once != 0);
}

void cv_web_set_title(const char* title) { web_set_title(title); }
void cv_web_exported(const char* path) { web_download(path); }

void cv_web_pick_start(int kind) { web_pick_start(kind); }

int cv_web_pick_poll(char* out, size_t n) {
    int s = web_pick_state();
    if (s == 1) return CV_DLG_RUNNING;
    if (s == 2) return web_pick_path(out, (int)n) ? CV_DLG_DONE : CV_DLG_CANCELLED;
    if (s == 0) return CV_DLG_CANCELLED;
    return CV_DLG_IDLE;
}

/* Dropped files arrive one asynchronous fetch each; they are opened once the
   last one is in (app_open_files: the model, its siblings already beside it, then
   the STLs as its imported geometry). */
enum { DROP_N = 24 };
static struct { int pending, n; char path[DROP_N][1024]; } drop;

static void drop_fetched(const sapp_html5_fetch_response* r) {
    const char* name = (const char*)r->user_data;
    if (r->succeeded && drop.n < DROP_N) {
        char* path = drop.path[drop.n];
        snprintf(path, sizeof drop.path[0], "/drop/%s", name);
        FILE* f = fopen(path, "wb");
        if (f) { fwrite(r->data.ptr, 1, r->data.size, f); fclose(f); drop.n++; }
    }
    free((void*)r->buffer.ptr);
    free((void*)name);
    if (--drop.pending == 0 && drop.n) {
        const char* p[DROP_N];
        for (int i = 0; i < drop.n; i++) p[i] = drop.path[i];
        app_open_files(p, drop.n);
    }
}

void cv_web_fetch_drops(void) {
    int n = sapp_get_num_dropped_files();
    if (n <= 0 || drop.pending) return;
    mkdir("/drop", 0777);
    drop.n = 0; drop.pending = n;
    for (int i = 0; i < n; i++) {
        uint32_t size = sapp_html5_get_dropped_file_size(i);
        void* buf = malloc(size ? size : 1);
        const char* p = sapp_get_dropped_file_path(i);
        const char* base = strrchr(p, '/');
        char* name = strdup(base ? base + 1 : p);
        if (!buf || !name) { free(buf); free(name); drop.pending--; continue; }
        sapp_html5_fetch_dropped_file(&(sapp_html5_fetch_request){
            .dropped_file_index = i, .callback = drop_fetched, .buffer = { .ptr = buf, .size = size }, .user_data = name });
    }
}
#endif
