#ifdef ARDUINO
#include "service_wifi.h"

#include <Update.h>

namespace svc {

// Sends what is printed into it as one chunked HTTP response.
class ChunkPrint : public Print {
   public:
    ChunkPrint(WebServer& s, Host& h) : server_(s), host_(h) {}
    ~ChunkPrint() { flush(); }
    size_t write(uint8_t c) override { return write(&c, 1); }
    size_t write(const uint8_t* data, size_t len) override {
        for (size_t i = 0; i < len; i++) {
            buf_[used_++] = (char)data[i];
            if (used_ == sizeof(buf_)) flush();
        }
        return len;
    }
    void flush() override {
        if (!used_) return;
        server_.sendContent(buf_, used_);
        used_ = 0;
        host_.keepAlive();
    }

   private:
    WebServer& server_;
    Host& host_;
    char buf_[1024];
    size_t used_ = 0;
};

static const char PAGE_HEAD[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Garden node</title>
<style>
body{font-family:system-ui,sans-serif;margin:0;padding:16px;max-width:760px;margin:auto;background:#f4f6f1;color:#1c2518}
h1{font-size:1.3em;margin:0 0 4px}h2{font-size:1.05em;margin:0 0 8px}
section{background:#fff;border:1px solid #d5dccd;border-radius:8px;padding:12px;margin:12px 0}
pre{overflow-x:auto;font-size:.8em;margin:0;white-space:pre}
textarea{width:100%;height:14em;box-sizing:border-box;font-family:monospace;font-size:.8em}
button,input[type=submit]{font-size:1em;padding:8px 14px;margin:6px 6px 0 0;border-radius:6px;border:1px solid #6b7a5e;background:#e7eede}
.danger{background:#f7d9d4;border-color:#a8473a}.small{font-size:.85em;color:#55604c}#msg{font-weight:600}
</style></head><body>
)HTML";

static const char PAGE_BODY[] PROGMEM = R"HTML(
<section><h2>Status</h2><pre id="st">loading...</pre>
<button onclick="st()">Refresh</button>
<button class="danger" onclick="post('/stop','').then(st)">Stop all watering</button></section>
<section><h2>Data log</h2>
<a href="/log.csv?n=1440">last day</a> &middot; <a href="/log.csv?n=10080">last week</a> &middot; <a href="/log.csv">everything</a>
<p class="small">CSV, one record per line. The whole log can take a minute to download.</p></section>
<section><h2>Settings</h2><textarea id="cfg" spellcheck="false"></textarea>
<button onclick="save()">Save settings</button><button onclick="cfg()">Reload</button>
<p class="small">One JSON object. Only the keys present are changed; values outside their range are skipped.</p></section>
<section><h2>Watering programs</h2><textarea id="prg" spellcheck="false"></textarea>
<button onclick="psave()">Save programs</button><button onclick="prg()">Reload</button>
<p class="small">One per line: <code>n: zone HH:MM litres [days] [skip %]</code> or <code>n: off</code>.
Days are hex, bit 0 = Sunday (7F = every day, 3E = Monday to Friday). Skip: do not water when the
zone's soil moisture is at or above this. Nothing is saved if a line is wrong.</p></section>
<section><h2>Firmware update</h2>
<input type="file" id="fw" accept=".bin"><br><button class="danger" onclick="up()">Upload and restart</button>
<p class="small">File: <code>.pio/build/node/firmware.bin</code>. Watering is stopped during the upload.
If the upload fails the node keeps running the current firmware.</p></section>
<p id="msg"></p>
<script>
const $=i=>document.getElementById(i),msg=t=>$('msg').textContent=t;
const post=(u,b)=>fetch(u,{method:'POST',body:b}).then(r=>r.text()).then(t=>(msg(t),t));
const st=()=>fetch('/status.txt').then(r=>r.text()).then(t=>$('st').textContent=t);
const cfg=()=>fetch('/settings.json').then(r=>r.text()).then(t=>$('cfg').value=t.replace(/,"/g,',\n"'));
const save=()=>post('/settings',$('cfg').value).then(cfg);
const prg=()=>fetch('/programs.txt').then(r=>r.text()).then(t=>$('prg').value=t);
const psave=()=>post('/programs',$('prg').value).then(prg);
function up(){const f=$('fw').files[0];if(!f)return msg('choose a firmware file first');
 if(!confirm('Upload '+f.name+' and restart the node?'))return;
 const d=new FormData();d.append('firmware',f);const x=new XMLHttpRequest();
 x.upload.onprogress=e=>msg('uploading '+Math.round(100*e.loaded/e.total)+' %');
 x.onload=()=>msg(x.responseText);x.onerror=()=>msg('upload interrupted');
 x.open('POST','/update');x.send(d);}
st();cfg();prg();setInterval(st,5000);
</script></body></html>
)HTML";

bool ServiceWifi::start(uint32_t nowMs, uint16_t minutes) {
    if (!minutes) return false;
    if (!window_.active()) {
        WiFi.persistent(false);
        WiFi.mode(WIFI_AP);
        // Channel 1, visible, at most 2 clients: this is one person next to the box.
        if (!WiFi.softAP(ssid_, pass_, 1, 0, 2)) {
            WiFi.mode(WIFI_OFF);
            return false;
        }
        if (!routesSet_) {
            routes();
            routesSet_ = true;
        }
        server_.begin();
    }
    window_.open(nowMs, minutes);
    return true;
}

void ServiceWifi::stop() {
    if (!window_.active() && WiFi.getMode() == WIFI_OFF) return;
    window_.close();
    server_.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
}

void ServiceWifi::poll(uint32_t nowMs) {
    now_ = nowMs;
    if (!window_.active()) return;
    server_.handleClient();
    if (window_.expired(nowMs)) stop();
}

void ServiceWifi::page() {
    server_.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server_.send(200, "text/html", "");
    server_.sendContent_P(PAGE_HEAD);
    String title = String("<h1>Garden node ") + ssid_ + "</h1><p class=\"small\">firmware " + host_.version() +
                   " &middot; this network switches itself off when it is not used</p>";
    server_.sendContent(title);
    server_.sendContent_P(PAGE_BODY);
    server_.sendContent("");
}

void ServiceWifi::routes() {
    server_.on("/", HTTP_GET, [this]() {
        window_.touch(now_);
        page();
    });
    server_.on("/status.txt", HTTP_GET, [this]() {
        // Polled by the open page: deliberately does not restart the time, or a
        // phone left in a pocket would keep the network up for ever.
        server_.setContentLength(CONTENT_LENGTH_UNKNOWN);
        server_.send(200, "text/plain", "");
        {
            ChunkPrint out(server_, host_);
            host_.status(out);
            out.printf("\nservice wifi: off in %u s unless used\n", (unsigned)window_.secondsLeft(now_));
        }
        server_.sendContent("");
    });
    server_.on("/settings.json", HTTP_GET, [this]() {
        window_.touch(now_);
        server_.setContentLength(CONTENT_LENGTH_UNKNOWN);
        server_.send(200, "application/json", "");
        {
            ChunkPrint out(server_, host_);
            host_.settingsJson(out);
        }
        server_.sendContent("");
    });
    server_.on("/settings", HTTP_POST, [this]() {
        window_.touch(now_);
        char note[96] = "";
        const char* err = host_.importSettings(server_.arg("plain").c_str(), note, sizeof(note));
        String body = err ? String("NOT saved: ") + err : String("settings saved");
        if (note[0]) body += String(" (") + note + ")";
        server_.send(err ? 400 : 200, "text/plain", body);
    });
    server_.on("/programs.txt", HTTP_GET, [this]() {
        window_.touch(now_);
        server_.setContentLength(CONTENT_LENGTH_UNKNOWN);
        server_.send(200, "text/plain", "");
        {
            ChunkPrint out(server_, host_);
            host_.programsText(out);
        }
        server_.sendContent("");
    });
    server_.on("/programs", HTTP_POST, [this]() {
        window_.touch(now_);
        char err[96] = "";
        const char* why = host_.importPrograms(server_.arg("plain").c_str(), err, sizeof(err));
        server_.send(why ? 400 : 200, "text/plain", why ? String("NOT saved: ") + why : String("programs saved"));
    });
    server_.on("/log.csv", HTTP_GET, [this]() {
        window_.touch(now_);
        uint32_t n = server_.hasArg("n") ? (uint32_t)server_.arg("n").toInt() : host_.logRecords();
        server_.sendHeader("Content-Disposition", "attachment; filename=\"garden-log.csv\"");
        server_.setContentLength(CONTENT_LENGTH_UNKNOWN);
        server_.send(200, "text/csv", "");
        {
            ChunkPrint out(server_, host_);
            host_.logCsv(out, n);
        }
        server_.sendContent("");
        window_.touch(millis());
    });
    server_.on("/stop", HTTP_POST, [this]() {
        window_.touch(now_);
        host_.stopWatering();
        server_.send(200, "text/plain", "all valves closed");
    });
    server_.on(
        "/update", HTTP_POST, [this]() { uploadDone(); }, [this]() { uploadChunk(); });
    server_.onNotFound([this]() { server_.send(404, "text/plain", "not found"); });
}

// Called for every piece of the uploaded file. The main loop does not run
// while a request is being received, so the valves are closed first and the
// watchdog is fed from here.
void ServiceWifi::uploadChunk() {
    HTTPUpload& up = server_.upload();
    host_.keepAlive();
    if (up.status == UPLOAD_FILE_START) {
        host_.stopWatering();
        window_.hold();
        uploading_ = true;
        updateError_[0] = 0;
        if (!Update.begin(UPDATE_SIZE_UNKNOWN)) snprintf(updateError_, sizeof(updateError_), "%s", Update.errorString());
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (!updateError_[0] && Update.write(up.buf, up.currentSize) != up.currentSize)
            snprintf(updateError_, sizeof(updateError_), "%s", Update.errorString());
    } else if (up.status == UPLOAD_FILE_END) {
        // end(true) checks the image before it is made the one to boot.
        if (!updateError_[0] && !Update.end(true)) snprintf(updateError_, sizeof(updateError_), "%s", Update.errorString());
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        Update.abort();
        snprintf(updateError_, sizeof(updateError_), "upload interrupted");
    }
}

void ServiceWifi::uploadDone() {
    window_.release(millis());
    if (!uploading_) {
        server_.send(400, "text/plain", "no file received");
        return;
    }
    uploading_ = false;
    if (updateError_[0]) {
        if (Update.isRunning()) Update.abort();
        server_.send(500, "text/plain", String("update FAILED: ") + updateError_ + ". The node keeps its current firmware.");
        return;
    }
    server_.send(200, "text/plain", "update stored, the node restarts now. This network disappears; switch it on again from the panel if needed.");
    restartAt_ = millis() + 1500;
    if (!restartAt_) restartAt_ = 1;
}

}  // namespace svc
#endif  // ARDUINO
