"""Plays the Copernicus Climate Data Store on this computer and runs the test of the download against it.

Usage: cds_server.py <test_weatherModel>
"""

import io
import json
import os
import subprocess
import sys
import tempfile
import threading
import zipfile
from http.server import BaseHTTPRequestHandler, HTTPServer

KEY = "secret-key"
ROWS = "".join(f"2024-03-15 00:00:00,{p}.0,{z},{q},{t},50.0,14.75\n"
               for p, z, q, t in ((1000, 400, 0.005, 285), (850, 13100, 0.003, 279), (700, 28100, 0.001, 268)))
problems = []


class Handler(BaseHTTPRequestHandler):
    case, polls = "ok", 0

    def log_message(self, *_):
        pass

    def answer(self, status, content, kind="application/json", headers=()):
        body = content if isinstance(content, bytes) else json.dumps(content).encode()
        self.send_response(status)
        for name, value in (("Content-Type", kind), ("Content-Length", str(len(body))), *headers):
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        if not self.path.endswith("/processes/reanalysis-era5-pressure-levels-timeseries/execution"):
            problems.append("wrong address " + self.path)
        if self.headers.get("PRIVATE-TOKEN") != KEY:
            problems.append("no key in the request")
        if body["inputs"]["location"] != {"latitude": 50.0, "longitude": 14.75}:
            problems.append("wrong place")
        if self.case == "licence":
            self.answer(403, {"title": "required licences not accepted", "detail": "accept the licence"})
        elif self.case == "key":
            self.answer(401, {"title": "authentication failed"})
        elif self.case == "redirect":
            self.answer(302, {}, headers=(("Location", "/stolen"),))
        else:
            self.answer(201, {"jobID": "job-1", "status": "accepted"})

    def do_GET(self):
        if self.path == "/stolen":
            problems.append("the key followed a redirection")
        if self.path == "/file.zip":
            if "PRIVATE-TOKEN" in self.headers:
                problems.append("the key went to the file server")
            archive = io.BytesIO()
            with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
                z.writestr("era5.csv", "valid_time,pressureLevel,z,q,t,latitude,longitude\n" + ROWS)
            self.answer(200, archive.getvalue(), "application/zip")
        elif self.path.endswith("/results"):
            if self.case == "failed":
                self.answer(400, {"title": "job failed", "traceback": "no data for this day"})
            else:
                self.answer(200, {"asset": {"value": {"href": f"http://127.0.0.1:{self.server.server_port}/file.zip"}}})
        else:
            Handler.polls += 1
            done = "failed" if self.case == "failed" else "successful"
            self.answer(200, {"jobID": "job-1", "status": "running" if Handler.polls < 2 else done})


def main() -> int:
    server = HTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory() as tmp:
        rc = os.path.join(tmp, "rc")
        with open(rc, "w", encoding="ascii") as f:
            f.write(f"url: http://127.0.0.1:{server.server_port}/api\nkey: {KEY}\n")
        env = dict(os.environ, CDSAPI_RC=rc, NO_PROXY="127.0.0.1", no_proxy="127.0.0.1")
        for case, expected in (("ok", "ok"), ("licence", "Accept the licence"), ("key", "Check the key"),
                               ("failed", "no data for this day"), ("redirect", "unexpected answer")):
            Handler.case, Handler.polls = case, 0
            run = subprocess.run([sys.argv[1], "[.cds]"], env=dict(env, LOKI_CDS_EXPECTED=expected),
                                 capture_output=True, text=True, check=False)
            if run.returncode != 0:
                problems.append(f"case {case}:\n{run.stdout}{run.stderr}")
            if KEY in run.stdout + run.stderr:
                problems.append(f"case {case}: the key is in the output")
    print("\n".join(problems) or "OK")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
