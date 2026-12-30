#!/usr/bin/env python3
import argparse
import http.server
import json
import socket
import os
import urllib.parse
import base64
from io import BytesIO
import time

DEFAULT_HTTP_PORT = 8000
DEFAULT_MODE_FILE = '/tmp/sensorstream_driver_mode.txt'

def get_local_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(('8.8.8.8', 80))
        ip = s.getsockname()[0]
    except Exception:
        ip = '127.0.0.1'
    finally:
        s.close()
    return ip


# Try to import local QR generator (optional). If not available, fall back to remote API.
try:
    import qrcode
    from PIL import Image  # noqa: F401

    def make_qr_data_uri(endpoint: str) -> str:
        img = qrcode.make(endpoint)
        buf = BytesIO()
        img.save(buf, format='PNG')
        b = base64.b64encode(buf.getvalue()).decode('ascii')
        return f"data:image/png;base64,{b}"

    QR_LOCAL = True
except Exception:
    QR_LOCAL = False


def qr_src_for(endpoint: str) -> str:
    if QR_LOCAL:
        try:
            return make_qr_data_uri(endpoint)
        except Exception:
            pass
    # remote fallback
    return f"https://api.qrserver.com/v1/create-qr-code/?size=280x280&data={urllib.parse.quote(endpoint, safe='')}"


class SensorStreamHandler(http.server.SimpleHTTPRequestHandler):
    mode_file = DEFAULT_MODE_FILE

    def do_GET(self):
        if self.path == '/mode.txt':
            mode = 'waiting_for_iphone'
            try:
                with open(self.mode_file, 'r', encoding='utf-8') as f:
                    mode = f.read().strip() or mode
            except Exception:
                pass

            payload = (mode + '\n').encode('utf-8')
            self.send_response(200)
            self.send_header('Content-Type', 'text/plain; charset=utf-8')
            self.send_header('Content-Length', str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)
            return

        if self.path == '/events':
            # Server-Sent Events (SSE) endpoint that streams mode changes.
            self.send_response(200)
            self.send_header('Content-Type', 'text/event-stream')
            self.send_header('Cache-Control', 'no-cache')
            self.send_header('Connection', 'keep-alive')
            self.end_headers()

            last_mode = None
            try:
                while True:
                    mode = 'waiting_for_iphone'
                    try:
                        with open(self.mode_file, 'r', encoding='utf-8') as f:
                            mode = f.read().strip() or mode
                    except Exception:
                        pass

                    if mode != last_mode:
                        payload = f"data: {mode}\n\n".encode('utf-8')
                        try:
                            self.wfile.write(payload)
                            self.wfile.flush()
                        except BrokenPipeError:
                            break
                        last_mode = mode

                    time.sleep(0.5)
            except Exception:
                pass
            return

        return super().do_GET()


def run(wifi_port, mode_file, http_port=DEFAULT_HTTP_PORT):
    webdir = os.path.join(os.getcwd(), 'qr_web')
    os.makedirs(webdir, exist_ok=True)
    ip = get_local_ip()
    endpoint = f"{ip}:{wifi_port}"
    endpoint_json = json.dumps(endpoint)
    qr_src = qr_src_for(endpoint)

    html_template = '''<!doctype html>
<html>
    <head>
        <meta charset="utf-8" />
        <title>SensorStream QR</title>
        <style>
            body { font-family: sans-serif; margin: 2rem; text-align: center; background: #0f1318; color: #e9eef3; }
            .card { display: inline-block; background: #161c24; padding: 1.5rem; border-radius: 14px; }
            img { background: white; padding: 10px; border-radius: 10px; }
            code { font-size: 1.1rem; }
            .state { margin-top: 0.75rem; opacity: 0.9; }
            .state b { color: #7ee787; }
        </style>
    </head>
    <body>
        <div class="card">
            <h2>SensorStream WiFi Endpoint</h2>
            <p><code>__ENDPOINT__</code></p>
            <img alt="SensorStream QR" src="__QR_SRC__" />
            <p class="state">Backend state: <b id="mode">waiting_for_iphone</b></p>
            <p>Scan this from your iPhone SensorStream app.</p>
        </div>
        <script>
            console.log('SensorStream endpoint', __ENDPOINT_JSON__);
            function setModeText(mode) {
                const el = document.getElementById('mode');
                el.textContent = mode;
                if (mode === 'wifi_live' || mode === 'usb_live') {
                    el.style.color = '#7ee787';
                } else if (mode === 'waiting_for_iphone') {
                    el.style.color = '#f7d869';
                } else {
                    el.style.color = '#f16b6b';
                }
            }

            if (!!window.EventSource) {
                const es = new EventSource('/events');
                es.onmessage = function(e) {
                    setModeText(e.data.trim());
                };
                es.onerror = function() {
                    // fallback polling after error
                    setTimeout(() => location.reload(), 5000);
                };
            } else {
                // Fallback polling
                async function refreshMode() {
                    try {
                        const res = await fetch('/mode.txt', { cache: 'no-store' });
                        const text = await res.text();
                        const mode = text.trim() || 'waiting_for_iphone';
                        setModeText(mode);
                    } catch (err) {
                        setModeText('waiting_for_iphone');
                    }
                }
                refreshMode();
                setInterval(refreshMode, 1000);
            }
        </script>
    </body>
</html>
'''

    html = html_template.replace('__ENDPOINT__', endpoint).replace('__QR_SRC__', qr_src).replace('__ENDPOINT_JSON__', endpoint_json)
    with open(os.path.join(webdir, 'index.html'), 'w') as f:
        f.write(html)
    os.chdir(webdir)
    SensorStreamHandler.mode_file = mode_file

    # Try to bind to the configured HTTP port; if it's in use, try the next few ports.
    def serve_on_port(start_port):
        import socketserver
        for p in range(start_port, start_port + 10):
            try:
                with socketserver.ThreadingTCPServer(('', p), SensorStreamHandler) as httpd:
                    print(f'QR server listening on {ip} {p}')
                    httpd.serve_forever()
                    return
            except OSError as e:
                if e.errno == 98:  # Address already in use
                    print(f'Port {p} already in use, trying next port...')
                    continue
                raise
        raise RuntimeError(f'Could not bind QR server in range {start_port}-{start_port+9}')

    serve_on_port(http_port)


def generate_index_only(wifi_port, mode_file):
    # Write the index.html file into the current workspace qr_web directory
    webdir = os.path.join(os.getcwd(), 'qr_web')
    os.makedirs(webdir, exist_ok=True)
    ip = get_local_ip()
    endpoint = f"{ip}:{wifi_port}"
    qr_src = qr_src_for(endpoint)
    html_template = '''<!doctype html>
<html>
    <head>
        <meta charset="utf-8" />
        <title>SensorStream QR</title>
        <style>
            body { font-family: sans-serif; margin: 2rem; text-align: center; background: #0f1318; color: #e9eef3; }
            .card { display: inline-block; background: #161c24; padding: 1.5rem; border-radius: 14px; }
            img { background: white; padding: 10px; border-radius: 10px; }
            code { font-size: 1.1rem; }
            .state { margin-top: 0.75rem; opacity: 0.9; }
            .state b { color: #7ee787; }
        </style>
    </head>
    <body>
        <div class="card">
            <h2>SensorStream WiFi Endpoint</h2>
            <p><code>__ENDPOINT__</code></p>
            <img alt="SensorStream QR" src="__QR_SRC__" />
            <p class="state">Backend state: <b id="mode">waiting_for_iphone</b></p>
            <p>Scan this from your iPhone SensorStream app.</p>
        </div>
        <script>
            console.log('SensorStream endpoint', __ENDPOINT_JSON__);
            function setModeText(mode) {
                const el = document.getElementById('mode');
                el.textContent = mode;
                if (mode === 'wifi_live' || mode === 'usb_live') {
                    el.style.color = '#7ee787';
                } else if (mode === 'waiting_for_iphone') {
                    el.style.color = '#f7d869';
                } else {
                    el.style.color = '#f16b6b';
                }
            }

            if (!!window.EventSource) {
                const es = new EventSource('/events');
                es.onmessage = function(e) {
                    setModeText(e.data.trim());
                };
                es.onerror = function() {
                    // fallback polling after error
                    setTimeout(() => location.reload(), 5000);
                };
            } else {
                // Fallback polling
                async function refreshMode() {
                    try {
                        const res = await fetch('/mode.txt', { cache: 'no-store' });
                        const text = await res.text();
                        const mode = text.trim() || 'waiting_for_iphone';
                        setModeText(mode);
                    } catch (err) {
                        setModeText('waiting_for_iphone');
                    }
                }
                refreshMode();
                setInterval(refreshMode, 1000);
            }
        </script>
    </body>
</html>
'''

    html = html_template.replace('__ENDPOINT__', endpoint).replace('__QR_SRC__', qr_src).replace('__ENDPOINT_JSON__', json.dumps(endpoint))
    with open(os.path.join(webdir, 'index.html'), 'w') as f:
        f.write(html)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description='Serve QR code for SensorStream endpoint')
    parser.add_argument('--wifi-port', type=int, default=5678)
    parser.add_argument('--mode-file', default=DEFAULT_MODE_FILE)
    parser.add_argument('--http-port', type=int, default=DEFAULT_HTTP_PORT)
    parser.add_argument('--generate-only', action='store_true', help='Only generate index.html and exit')
    args = parser.parse_args()

    ip = get_local_ip()
    print('Starting QR server on', ip, args.http_port)
    if QR_LOCAL:
        print('Generating QR images locally (qrcode available)')
    else:
        print('Using remote QR service as fallback')
    print('Open http://{}:{}/ and scan endpoint {}:{}'.format(ip, args.http_port, ip, args.wifi_port))
    print('Reading backend state from', args.mode_file)
    if args.generate_only:
        generate_index_only(args.wifi_port, args.mode_file)
        print('index.html generated in', os.path.join(os.getcwd(), 'qr_web'))
    else:
        run(args.wifi_port, args.mode_file, args.http_port)
