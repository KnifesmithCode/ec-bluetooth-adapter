#pragma once

namespace ec {
namespace observe_wifi {

constexpr char observePage[] = R"HTML(<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>E&C bus log</title>
  <style>
    :root { color-scheme: light dark; font: 16px system-ui, sans-serif; }
    body { margin: 0; }
    main { max-width: 52rem; margin: auto; padding: 1rem; }
    h1 { margin: 0 0 .35rem; font-size: 1.5rem; }
    p { margin: 0 0 1rem; }
    .log { max-height: 75vh; overflow: auto; border: 1px solid GrayText; border-radius: .35rem; }
    table { border-collapse: collapse; width: 100%; white-space: nowrap; }
    th, td { padding: .45rem .55rem; text-align: right; }
    th { position: sticky; top: 0; background: Canvas; border-bottom: 1px solid GrayText; }
    td { font: .875rem ui-monospace, monospace; font-variant-numeric: tabular-nums; }
    tbody tr:nth-child(even) { background: color-mix(in srgb, CanvasText 6%, Canvas); }
  </style>
</head>
<body>
  <main>
    <h1>E&amp;C bus log</h1>
    <p id="status" role="status">Connecting to adapter…</p>
    <div class="log" id="log" tabindex="0" aria-label="Captured E&amp;C frames">
      <table>
        <thead>
          <tr>
            <th scope="col">Frame</th><th scope="col">Since boot (s)</th>
            <th scope="col">Priority</th><th scope="col">Address</th>
            <th scope="col">Byte 1</th><th scope="col">Byte 2</th><th scope="col">Byte 3</th>
            <th scope="col">Bits</th>
          </tr>
        </thead>
        <tbody id="frames"></tbody>
      </table>
    </div>
  </main>
  <script>
    const log = document.getElementById('log');
    const frameRows = document.getElementById('frames');
    const statusLine = document.getElementById('status');
    let session = null;
    let after = 0;
    let lost = 0;

    function setStatus(message) {
      if (statusLine.textContent !== message) statusLine.textContent = message;
    }

    async function update() {
      const controller = new AbortController();
      const timeout = setTimeout(() => controller.abort(), 3000);
      let delay = 750;
      try {
        const response = await fetch('/api/frames?after=' + after,
                                     { cache: 'no-store', signal: controller.signal });
        if (!response.ok) throw new Error('Log request failed');
        const page = await response.json();
        if (session !== null && session !== page.session) {
          session = page.session;
          after = 0;
          lost = 0;
          frameRows.textContent = '';
          setStatus('Adapter restarted. Loading frames…');
          delay = 0;
          return;
        }
        session = page.session;
        lost += page.lost;
        const following = log.scrollHeight - log.scrollTop - log.clientHeight < 20;
        const rows = document.createDocumentFragment();
        page.frames.forEach(([time, ...data], index) => {
          const row = document.createElement('tr');
          after = page.first + index;
          for (const value of [after, (time / 1000000).toFixed(6), ...data]) {
            row.insertCell().textContent = value;
          }
          rows.appendChild(row);
        });
        frameRows.appendChild(rows);
        while (frameRows.rows.length > 256) frameRows.deleteRow(0);
        if (following) log.scrollTop = log.scrollHeight;
        setStatus(lost ? 'Live · ' + lost + ' frames expired from history'
                       : after ? 'Live' : 'Live · waiting for bus traffic');
        if (page.more) delay = 0;
      } catch {
        setStatus('Connection lost. Retrying…');
      } finally {
        clearTimeout(timeout);
        setTimeout(update, delay);
      }
    }

    update();
  </script>
</body>
</html>
)HTML";

}  // namespace observe_wifi
}  // namespace ec
