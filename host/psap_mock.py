#!/usr/bin/env python3
"""MOCK emergency centre (PSAP) for the Lifeline demo. Not connected to any real emergency service.

- TCP 9000: receives one JSON emergency record per line from ecall on QNX, replies {"ack": <record_id>}.
- HTTP 9080: http://localhost:9080 shows the records, a map pin (OpenStreetMap, needs internet; coordinates
  are shown either way) and a clear MOCK label.
Records are also appended to recordings/psap_records.jsonl with the receive time.

Usage: python host/psap_mock.py [--port 9000] [--http 9080] [--no-ack]   (--no-ack tests ecall's retries)
Allow it in Windows Firewall for Private networks only when asked.
"""
import argparse
import json
import socketserver
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
LOG = REPO / "recordings" / "psap_records.jsonl"
RECORDS = []
LOCK = threading.Lock()
ARGS = None

PAGE = """<!doctype html><html><head><meta charset="utf-8"><title>MOCK emergency centre</title>
<style>body{font-family:system-ui,sans-serif;margin:0;background:#101418;color:#e8eef2}
header{background:#b00020;padding:12px 20px;font-size:20px;font-weight:700}
main{display:grid;grid-template-columns:1fr 1fr;gap:16px;padding:16px}
.card{background:#1b2228;border-radius:8px;padding:14px}
table{width:100%;border-collapse:collapse}td{padding:3px 6px;border-bottom:1px solid #2a333b;vertical-align:top}
td:first-child{color:#9fb0bd;width:40%}iframe{width:100%;height:360px;border:0;border-radius:6px}
.none{color:#9fb0bd}.ev{font-family:monospace;font-size:13px}</style></head><body>
<header>MOCK emergency centre &mdash; research demo, not a real PSAP, no emergency service is contacted</header>
<main><div class="card"><h3>Latest emergency record</h3><div id="rec" class="none">waiting for a record&hellip;</div></div>
<div class="card"><h3>Position (simulated)</h3><div id="map" class="none">no position yet</div></div>
<div class="card" style="grid-column:1/3"><h3>Driver-state events in the last 30 s</h3><div id="ev" class="ev none">-</div></div></main>
<script>
let shown = -1;
async function poll(){
  try{
    const r = await (await fetch('/records.json')).json();
    if(r.length && r.length !== shown){
      shown = r.length; const x = r[r.length-1]; const k = x.record;
      const rows = [['Record ID',k.record_id],['Received (host time)',x.received],['Activation',k.activation],
        ['Reason',k.reason],['UTC (vehicle)',k.utc],['Position',k.position.lat.toFixed(6)+', '+k.position.lon.toFixed(6)+' (simulated)'],
        ['Heading',k.heading_deg+'\\u00b0'],['Speed',k.speed_kmh+' km/h'],['Vehicle ID (fake)',k.vehicle_id],
        ['Propulsion',k.propulsion],['Occupants',k.occupants],['Hazard lights',k.hazards],['Doors unlocked',k.doors_unlocked],
        ['Driver state',k.driver_state],['Stopped',k.stop_location||'-'],['Test record',k.test]];
      document.getElementById('rec').className=''; document.getElementById('rec').innerHTML =
        '<table>'+rows.map(([a,b])=>'<tr><td>'+a+'</td><td>'+b+'</td></tr>').join('')+'</table>';
      const lat=k.position.lat, lon=k.position.lon, d=0.004;
      document.getElementById('map').className=''; document.getElementById('map').innerHTML =
        '<iframe src="https://www.openstreetmap.org/export/embed.html?bbox='+(lon-d)+','+(lat-d)+','+(lon+d)+','+(lat+d)+
        '&layer=mapnik&marker='+lat+','+lon+'"></iframe><div>'+lat.toFixed(6)+', '+lon.toFixed(6)+'</div>';
      document.getElementById('ev').className='ev'; document.getElementById('ev').innerHTML =
        (k.events_last_30s||[]).map(e=>e.t_s.toFixed(1)+' s  '+e.event).join('<br>') || '-';
    }
  }catch(e){}
  setTimeout(poll, 500);
}
poll();
</script></body></html>"""


class RecordHandler(socketserver.StreamRequestHandler):
    def handle(self):
        peer = self.client_address[0]
        line = self.rfile.readline(65536)
        if not line:
            return
        try:
            rec = json.loads(line)
            rid = int(rec["record_id"])
        except (ValueError, KeyError, TypeError) as e:
            print(f"[{time.strftime('%H:%M:%S')}] invalid record from {peer}: {e}")
            return
        entry = {"received": time.strftime("%Y-%m-%d %H:%M:%S"), "peer": peer, "record": rec}
        with LOCK:
            RECORDS.append(entry)
        LOG.parent.mkdir(parents=True, exist_ok=True)
        with open(LOG, "a", encoding="utf-8") as f:
            f.write(json.dumps(entry) + "\n")
        pos = rec.get("position", {})
        print(f"[{entry['received']}] EMERGENCY RECORD {rid} from {peer}: {rec.get('reason')} at "
              f"{pos.get('lat')}, {pos.get('lon')} ({len(rec.get('events_last_30s', []))} events)", flush=True)
        if ARGS.no_ack:
            print("  --no-ack: not acknowledging", flush=True)
            time.sleep(3)
            return
        self.wfile.write((json.dumps({"ack": rid}) + "\n").encode())


class Web(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/records.json":
            with LOCK:
                body = json.dumps(RECORDS).encode()
            ctype = "application/json"
        elif self.path in ("/", "/index.html"):
            body, ctype = PAGE.encode(), "text/html; charset=utf-8"
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *a):
        pass


def main():
    global ARGS
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, default=9000)
    ap.add_argument("--http", type=int, default=9080)
    ap.add_argument("--no-ack", action="store_true")
    ARGS = ap.parse_args()
    socketserver.ThreadingTCPServer.allow_reuse_address = True
    rec = socketserver.ThreadingTCPServer(("0.0.0.0", ARGS.port), RecordHandler)
    web = ThreadingHTTPServer(("127.0.0.1", ARGS.http), Web)
    threading.Thread(target=web.serve_forever, daemon=True).start()
    print(f"MOCK emergency centre: records on TCP {ARGS.port}, view at http://localhost:{ARGS.http}", flush=True)
    try:
        rec.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    sys.exit(main())
