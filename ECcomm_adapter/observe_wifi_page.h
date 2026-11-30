#pragma once

namespace ec {
namespace observe_wifi {

constexpr char observePage[] = R"HTML(<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>E&amp;C bus log</title>
  <style>
    :root {
      color-scheme: light dark;
      font: 16px system-ui, sans-serif;
      --bg: #eef2f6; --surface: #fff; --text: #182638; --muted: #53657a;
      --line: #cbd6e2; --stripe: #f5f8fb; --accent: #075985; --selected: #e5f3fa;
      --warning-bg: #fff4dc; --warning: #744703; --live: #116340;
    }
    @media (prefers-color-scheme: dark) {
      :root {
        --bg: #131b26; --surface: #1c2736; --text: #ecf2f8; --muted: #adbed1;
        --line: #425469; --stripe: #233143; --accent: #8ad1ff; --selected: #17384b;
        --warning-bg: #392e20; --warning: #ffdb99; --live: #9adcb7;
      }
    }
    * { box-sizing: border-box; }
    body { margin: 0; background: var(--bg); color: var(--text); }
    main { max-width: 68rem; margin: auto; padding: clamp(.85rem, 4vw, 2.25rem); }
    header { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: .55rem 1rem; }
    h1 { margin: 0; font-size: clamp(1.6rem, 5vw, 2.25rem); line-height: 1.1; }
    p { margin: 0; }
    #status { color: var(--muted); font-size: .875rem; }
    #status[data-online="true"] { color: var(--live); }
    .sources { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: .7rem; margin: 1rem 0; }
    button {
      font: inherit; color: var(--text); background: var(--surface); border: 1px solid var(--line);
      border-radius: .5rem; cursor: pointer;
    }
    button:disabled { opacity: .5; cursor: default; }
    button:focus-visible, .log:focus-visible { outline: 2px solid var(--accent); outline-offset: 2px; }
    .source { padding: .8rem; text-align: left; }
    .source[aria-pressed="true"] { border-color: var(--accent); background: var(--selected); }
    .source strong, .source span { display: block; }
    .source strong { font-size: 1rem; }
    .source span { margin-top: .3rem; font-size: .85rem; color: var(--muted); }
    .notice { padding: .65rem .8rem; margin: 0 0 .85rem; border-radius: .4rem; background: var(--warning-bg); color: var(--warning); font-size: .9rem; }
    .toolbar { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: .5rem 1rem; margin-bottom: .55rem; }
    #view-details { color: var(--muted); font-size: .85rem; }
    .pager { display: flex; gap: .35rem; }
    .pager button { padding: .36rem .62rem; font-size: .82rem; }
    .log { max-height: 64vh; overflow: auto; border: 1px solid var(--line); border-radius: .55rem; background: var(--surface); }
    table { border-collapse: separate; border-spacing: 0; width: 100%; white-space: nowrap; }
    th, td { padding: .48rem .65rem; text-align: right; }
    th { position: sticky; top: 0; background: var(--surface); color: var(--muted); font-size: .8rem; border-bottom: 1px solid var(--line); }
    td { font: .86rem ui-monospace, monospace; font-variant-numeric: tabular-nums; }
    tbody tr:nth-child(even) { background: var(--stripe); }
    .log[data-view="device"] .location { display: none; }
    .location { color: var(--muted); text-align: left; }
    .location.retained { color: var(--live); }
    .gap td, .boot td, .empty td { white-space: normal; text-align: left; font: .85rem system-ui, sans-serif; }
    .gap td { background: var(--warning-bg); color: var(--warning); }
    .boot td, .empty td { background: var(--stripe); color: var(--muted); }
  </style>
</head>
<body>
  <main>
    <header>
      <h1>E&amp;C bus log</h1>
      <p id="status" role="status">Connecting to ESP32…</p>
    </header>
    <nav class="sources" aria-label="Log source">
      <button id="device" class="source" aria-pressed="true" aria-controls="log" type="button">
        <strong>ESP32 buffer</strong>
        <span id="device-details">Waiting for the device buffer range</span>
      </button>
      <button id="browser" class="source" aria-pressed="false" aria-controls="log" type="button">
        <strong>Browser history</strong>
        <span id="browser-details">0 frames in this tab · limit 8,192</span>
      </button>
    </nav>
    <p id="gap-summary" class="notice" hidden></p>
    <div class="toolbar">
      <p id="view-details"></p>
      <div class="pager" aria-label="Frame pages">
        <button id="older" type="button" disabled>Older</button>
        <button id="newer" type="button" disabled>Newer</button>
        <button id="latest" type="button" disabled>Latest</button>
      </div>
    </div>
    <div class="log" id="log" data-view="device" tabindex="0" role="region" aria-label="ESP32 buffer frames">
      <table>
        <thead>
          <tr>
            <th scope="col">Frame</th><th scope="col">Boot</th><th scope="col">Since boot (s)</th>
            <th scope="col">Priority</th><th scope="col">Address</th>
            <th scope="col">Byte 1</th><th scope="col">Byte 2</th><th scope="col">Byte 3</th>
            <th scope="col">Bits</th><th scope="col" class="location">Held in</th>
          </tr>
        </thead>
        <tbody id="frames"></tbody>
      </table>
    </div>
  </main>
  <script>
    const browserLimit = 8192;
    const pageSize = 32;
    const number = new Intl.NumberFormat('en-US');
    const element = id => document.getElementById(id);
    const log = element('log');
    const frameRows = element('frames');
    const statusLine = element('status');
    const gapSummary = element('gap-summary');
    const historyFrames = [];
    const anchors = { device: null, browser: null };
    let view = 'device';
    let session = null;
    let after = 0;
    let oldest = 0;
    let latest = 0;
    let received = 0;
    let missed = 0;
    let online = false;
    let visible = { records: [], begin: 0, end: 0 };

    function frameRange(first, last) {
      return first === last ? '#' + number.format(first)
        : '#' + number.format(first) + '–#' + number.format(last);
    }

    function recordPage(page) {
      page.frames.forEach(([time, ...fields], index) => {
        const sequence = page.first + index;
        const gap = sequence > after + 1 ? [after + 1, sequence - 1] : null;
        const previous = historyFrames[historyFrames.length - 1];
        if (gap) missed += sequence - after - 1;
        historyFrames.push({
          ordinal: ++received, session, sequence, time, fields, gap,
          newBoot: previous && previous.session !== session,
        });
        after = sequence;
      });
      if (historyFrames.length > browserLimit) {
        historyFrames.splice(0, historyFrames.length - browserLimit);
      }
    }

    function deviceFrames() {
      if (latest === 0) return [];
      let begin = historyFrames.length;
      while (begin > 0) {
        const frame = historyFrames[begin - 1];
        if (frame.session !== session || frame.sequence < oldest) break;
        --begin;
      }
      return historyFrames.slice(begin);
    }

    function render() {
      const onDevice = deviceFrames();
      const retained = latest === 0 ? 0 : latest - oldest + 1;
      const deviceStatus = session === null ? 'Waiting for the device buffer range'
        : retained ? number.format(retained) + ' of 256 retained · ' + frameRange(oldest, latest)
        : '0 of 256 retained · waiting for bus traffic';
      element('device-details').textContent = deviceStatus;
      element('browser-details').textContent = number.format(historyFrames.length)
        + ' frames in this tab · limit ' + number.format(browserLimit);
      if (missed) {
        gapSummary.textContent = number.format(missed) + (missed === 1 ? ' numbered frame was' : ' numbered frames were')
          + ' missed by this tab. Gaps are marked in Browser history.';
      }
      gapSummary.hidden = !missed;

      const records = view === 'device' ? onDevice : historyFrames;
      const anchor = anchors[view];
      const anchorEnd = anchor === null || records.length === 0 ? records.length
        : anchor - records[0].ordinal + 1;
      const end = Math.min(records.length, anchorEnd > 0 ? anchorEnd : pageSize);
      const begin = Math.max(0, end - pageSize);
      visible = { records, begin, end };
      element('older').disabled = begin === 0;
      element('newer').disabled = end === records.length;
      element('latest').disabled = anchor === null;
      const details = view === 'device' ? (online ? 'Current ESP32 snapshot' : 'Last received ESP32 snapshot')
        + ' · ' + number.format(onDevice.length) + ' of ' + number.format(retained) + ' loaded'
        : 'Frames received by this tab, across ESP32 boots';
      element('view-details').textContent = details;

      const rows = document.createDocumentFragment();
      if (end === 0) {
        addNotice(rows, 'empty', view === 'browser' ? 'No frames received by this tab yet.'
          : 'Waiting for frames from the ESP32.');
      }
      for (let index = end - 1; index >= begin; --index) {
        const frame = records[index];
        const row = document.createElement('tr');
        row.className = 'frame';
        for (const value of ['#' + number.format(frame.sequence), frame.session,
                             (frame.time / 1000000).toFixed(6), ...frame.fields]) {
          row.insertCell().textContent = value;
        }
        if (view === 'browser') {
          const onBuffer = frame.session === session && frame.sequence >= oldest && frame.sequence <= latest;
          const location = row.insertCell();
          location.className = onBuffer && online ? 'location retained' : 'location';
          location.textContent = !onBuffer ? 'Browser only'
            : online ? 'ESP32 + browser' : 'Last seen on ESP32';
        }
        rows.appendChild(row);
        if (view === 'browser' && frame.gap) {
          addNotice(rows, 'gap', 'Missing ' + frameRange(...frame.gap)
            + ' · these frames expired before this tab received them.');
        }
        if (view === 'browser' && frame.newBoot) {
          addNotice(rows, 'boot', 'ESP32 restarted here. Any further frames from the previous boot are unknown.');
        }
      }
      const scroll = log.scrollTop;
      frameRows.replaceChildren(rows);
      log.scrollTop = scroll;
    }

    function addNotice(rows, className, message) {
      const row = document.createElement('tr');
      row.className = className;
      const cell = row.insertCell();
      cell.colSpan = view === 'device' ? 9 : 10;
      cell.textContent = message;
      rows.appendChild(row);
    }

    function show(source) {
      view = source;
      element('device').setAttribute('aria-pressed', view === 'device');
      element('browser').setAttribute('aria-pressed', view === 'browser');
      log.dataset.view = view;
      log.setAttribute('aria-label', view === 'device' ? 'ESP32 buffer frames' : 'Browser history frames');
      log.scrollTop = 0;
      render();
    }

    element('device').onclick = () => show('device');
    element('browser').onclick = () => show('browser');
    element('older').onclick = () => {
      anchors[view] = visible.records[visible.begin - 1].ordinal;
      show(view);
    };
    element('newer').onclick = () => {
      const end = Math.min(visible.end + pageSize, visible.records.length);
      anchors[view] = end === visible.records.length ? null : visible.records[end - 1].ordinal;
      show(view);
    };
    element('latest').onclick = () => {
      anchors[view] = null;
      show(view);
    };

    function setConnection(message, connected) {
      online = connected;
      statusLine.dataset.online = connected;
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
        oldest = page.oldest;
        latest = page.latest;
        if (session !== null && session !== page.session) {
          session = page.session;
          after = 0;
          anchors.device = null;
          setConnection('ESP32 restarted. Loading its new buffer…', true);
          delay = 0;
          return;
        }
        session = page.session;
        recordPage(page);
        setConnection('Connected · ESP32 boot ' + session, true);
        if (page.more) delay = 0;
      } catch {
        setConnection('Disconnected · ESP32 range is last confirmed', false);
      } finally {
        clearTimeout(timeout);
        render();
        setTimeout(update, delay);
      }
    }

    render();
    update();
  </script>
</body>
</html>
)HTML";

}  // namespace observe_wifi
}  // namespace ec
