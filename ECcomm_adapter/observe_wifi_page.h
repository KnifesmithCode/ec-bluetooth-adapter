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
    button, select {
      font: inherit; color: var(--text); background: var(--surface); border: 1px solid var(--line);
      border-radius: .5rem; cursor: pointer;
    }
    button:disabled { opacity: .5; cursor: default; }
    button:focus-visible, select:focus-visible, .log:focus-visible { outline: 2px solid var(--accent); outline-offset: 2px; }
    .source { padding: .8rem; text-align: left; }
    .source[aria-pressed="true"] { border-color: var(--accent); background: var(--selected); }
    .source strong, .source span { display: block; }
    .source strong { font-size: 1rem; }
    .source span { margin-top: .3rem; font-size: .85rem; color: var(--muted); }
    .notice { padding: .65rem .8rem; margin: 0 0 .85rem; border-radius: .4rem; background: var(--warning-bg); color: var(--warning); font-size: .9rem; }
    .playback:not([hidden]) { display: flex; flex-wrap: wrap; align-items: center; gap: .5rem; margin: 1rem 0; }
    .playback button { padding: .35rem .75rem; }
    #playback-status { color: var(--muted); font-size: .875rem; }
    .toolbar { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: .5rem 1rem; margin-bottom: .55rem; }
    #view-details { color: var(--muted); font-size: .85rem; }
    .controls { display: flex; flex-wrap: wrap; align-items: center; gap: .5rem 1rem; }
    .format-picker { display: flex; align-items: center; gap: .35rem; color: var(--muted); font-size: .82rem; }
    .format-picker select { padding: .3rem .45rem; }
    .pager { display: flex; gap: .35rem; }
    .pager button, #export-csv { padding: .36rem .62rem; font-size: .82rem; }
    .log { max-height: 64vh; overflow: auto; border: 1px solid var(--line); border-radius: .55rem; background: var(--surface); }
    table { border-collapse: separate; border-spacing: 0; width: 100%; white-space: nowrap; }
    th, td { padding: .48rem .65rem; text-align: right; }
    th { position: sticky; top: 0; background: var(--surface); color: var(--muted); font-size: .8rem; border-bottom: 1px solid var(--line); }
    td { font: .86rem ui-monospace, monospace; font-variant-numeric: tabular-nums; }
    tbody tr:nth-child(even) { background: var(--stripe); }
    .log[data-format="fields"] .representation, .log:not([data-format="fields"]) .field { display: none; }
    .representation { text-align: left; }
    .log[data-format="decoded"] td.representation { font: .86rem system-ui, sans-serif; }
    .raw-message { display: block; color: var(--muted); font: .8rem ui-monospace, monospace; margin-top: .15rem; }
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
    <section id="playback" class="playback" aria-label="Test tone controls" hidden>
      <strong>Test tone</strong>
      <button id="play" type="button" disabled>Play</button>
      <button id="pause" type="button" disabled>Pause</button>
      <p id="playback-status" role="status"></p>
    </section>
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
      <div class="controls">
        <label class="format-picker">Message format
          <select id="message-format">
            <option value="fields">Decimal fields</option>
            <option value="stuart">Stuart notation</option>
            <option value="hex">Datagram hex</option>
            <option value="wire">Wire bits (LSB first)</option>
            <option value="decoded">Decoded meaning</option>
          </select>
        </label>
        <button id="export-csv" type="button" title="Export all loaded frames in this view" disabled>Export to CSV</button>
        <div class="pager" aria-label="Frame pages">
          <button id="older" type="button" disabled>Older</button>
          <button id="newer" type="button" disabled>Newer</button>
          <button id="latest" type="button" disabled>Latest</button>
        </div>
      </div>
    </div>
    <div class="log" id="log" data-view="device" data-format="fields" tabindex="0" role="region" aria-label="ESP32 buffer frames">
      <table>
        <thead>
          <tr>
            <th scope="col">Frame</th><th scope="col">Boot</th><th scope="col">Since boot (s)</th>
            <th scope="col" title="RX received, TX sent by this adapter">Direction</th>
            <th scope="col" class="field">Priority</th><th scope="col" class="field">Address</th>
            <th scope="col" class="field">Byte 1</th><th scope="col" class="field">Byte 2</th>
            <th scope="col" class="field">Byte 3</th>
            <th id="message-heading" scope="col" class="representation">Message</th>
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
    const messageFormat = element('message-format');
    const statusLine = element('status');
    const gapSummary = element('gap-summary');
    const exportButton = element('export-csv');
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
    let playback = null;
    let pendingPlayback = false;
    let playbackError = '';
    let visible = { records: [], begin: 0, end: 0 };

    // Match Stuart Schmitt's text logger, which omits trailing zero bytes.
    function stuartNotation({ priority, address, payload }) {
      const count = payload[2] ? 3 : payload[1] ? 2 : 1;
      return [priority, address, ...payload.slice(0, count)].join('-');
    }

    function datagramHex({ priority, address, payload, bits }) {
      const bytes = [(address << 2) | priority, ...payload];
      return bytes.slice(0, Math.ceil(bits / 8))
        .map(byte => byte.toString(16).toUpperCase().padStart(2, '0')).join(' ');
    }

    function wireBits({ priority, address, payload, bits }) {
      const lsb = (value, count) => Array.from({ length: count }, (_, bit) => (value >> bit) & 1).join('');
      const priorityBits = lsb(priority, 2);
      const addressBits = lsb(address, 6);
      const dataCount = bits - 8;
      const dataBits = payload.slice(0, Math.ceil(dataCount / 8))
        .map((byte, index) => lsb(byte, Math.min(8, dataCount - index * 8))).join(' ');
      const parity = ((priorityBits + addressBits + dataBits).split('1').length - 1) % 2;
      return ['1', priorityBits, addressBits, dataBits || '—', parity].join(' | ');
    }

    // Selected messages documented by Schmitt. The compact raw packet is always shown.
    function decodedMeaning({ priority, address, payload }) {
      const [command, argument, extra] = payload;
      if (priority === 1 && address === 40 && command === 63 && argument <= 7 && extra === 0) {
        return ['Radio power', argument & 4 ? 'ACC on' : 'ACC off',
          argument & 1 ? 'Audio on' : 'Audio off', argument & 2 ? 'OnStar active' : 'OnStar idle'].join(' · ');
      }
      if (priority === 3 && address === 44 && argument === 0 && extra === 0) {
        if (command === 99) return 'Radio selected CD changer';
        if (command === 3) return 'Radio cleared auxiliary source';
        if (command === 127) return 'Single radio power report requested';
      }
      if (priority === 3 && address === 30 && extra === 0) {
        if (command === 153 && argument === 0) return 'CD changer presence check';
        if (command === 153 && argument === 63) return 'CD metadata upload requested';
        if (command === 9 && argument === 0) return 'CD changer status requested';
        if (command === 145 && argument === 0) return 'CD changer stop requested';
        if (command === 49 || command === 177) {
          const tens = argument >> 4;
          const ones = argument & 15;
          const track = tens <= 9 && ones <= 9 ? ' ' + (tens * 10 + ones) : '';
          return 'CD track load requested' + track + (command === 177 ? ' · from 0:00' : '');
        }
      }
      if (priority === 1 && address === 26 && extra === 0) {
        if ((command & 127) === 9) return 'CD changer mechanism status';
        if ((command & 127) === 1) {
          const flags = ['CD read status'];
          if (command & 128) flags.push('Laser on');
          if (argument & 1) flags.push('Playing');
          if (argument & 4) flags.push('Seek complete');
          if (argument & 64) flags.push('Disc data current');
          if (argument & 128) flags.push('Battery was disconnected');
          return flags.join(' · ');
        }
      }
      return 'Unmapped message';
    }

    const formats = {
      stuart: { heading: 'Priority–address–data (decimal)', text: stuartNotation },
      hex: { heading: 'Datagram bytes (hex)', text: datagramHex },
      wire: { heading: 'Start | priority | address | data | parity', text: wireBits },
      decoded: { heading: 'Meaning and raw message', text: decodedMeaning },
    };

    function addMessageCells(row, fields) {
      const [priority, address, first, second, third, bits] = fields;
      const mode = messageFormat.value;
      if (mode === 'fields') {
        for (const value of [priority, address, first, second, third]) {
          const cell = row.insertCell();
          cell.className = 'field';
          cell.textContent = value;
        }
      } else {
        const message = { priority, address, payload: [first, second, third], bits };
        const cell = row.insertCell();
        cell.className = 'representation';
        cell.textContent = formats[mode].text(message);
        if (mode === 'decoded') {
          const raw = document.createElement('span');
          raw.className = 'raw-message';
          raw.textContent = stuartNotation(message);
          cell.appendChild(raw);
        }
      }
      row.insertCell().textContent = bits;
    }

    function frameRange(first, last) {
      return first === last ? '#' + number.format(first)
        : '#' + number.format(first) + '–#' + number.format(last);
    }

    function recordPage(page) {
      page.frames.forEach(([time, priority, address, first, second, third, bits, transmitted], index) => {
        const sequence = page.first + index;
        const gap = sequence > after + 1 ? [after + 1, sequence - 1] : null;
        const previous = historyFrames[historyFrames.length - 1];
        if (gap) missed += sequence - after - 1;
        historyFrames.push({
          ordinal: ++received, session, sequence, time, transmitted, gap,
          fields: [priority, address, first, second, third, bits],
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

    function onDeviceBuffer(frame) {
      return frame.session === session && frame.sequence >= oldest && frame.sequence <= latest;
    }

    function frameLocation(frame) {
      if (!onDeviceBuffer(frame)) return 'Browser only';
      if (!online) return 'Last seen on ESP32';
      return view === 'device' ? 'ESP32 buffer' : 'ESP32 + browser';
    }

    function render() {
      renderPlayback();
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
      exportButton.disabled = records.length === 0;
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
                             (frame.time / 1000000).toFixed(6), frame.transmitted ? 'TX' : 'RX']) {
          row.insertCell().textContent = value;
        }
        addMessageCells(row, frame.fields);
        if (view === 'browser') {
          const location = row.insertCell();
          location.className = online && onDeviceBuffer(frame) ? 'location retained' : 'location';
          location.textContent = frameLocation(frame);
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
      const messageColumns = messageFormat.value === 'fields' ? 5 : 1;
      cell.colSpan = 5 + messageColumns + (view === 'browser' ? 1 : 0);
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

    function exportCsv() {
      const rows = ['boot_id,frame,time_us,direction,priority,address,byte_1,byte_2,byte_3,bits,held_in,missing_from,missing_to'];
      for (const frame of visible.records) {
        const gap = view === 'browser' && frame.gap;
        // These fields contain only numbers, hex boot IDs, and fixed labels.
        rows.push(['0x' + frame.session, frame.sequence, frame.time, frame.transmitted ? 'TX' : 'RX',
                   ...frame.fields, frameLocation(frame), ...(gap || ['', ''])].join(','));
      }
      const file = new Blob([rows.join('\r\n') + '\r\n'], { type: 'text/csv;charset=utf-8' });
      const url = URL.createObjectURL(file);
      const link = document.createElement('a');
      const source = view === 'device' ? 'esp32-buffer' : 'browser-history';
      const timestamp = new Date().toISOString().replace(/[:.]/g, '-');
      link.href = url;
      link.download = 'ec-' + source + '-' + timestamp + '.csv';
      document.body.appendChild(link);
      link.click();
      link.remove();
      setTimeout(() => URL.revokeObjectURL(url), 1000);
    }

    element('device').onclick = () => show('device');
    element('browser').onclick = () => show('browser');
    exportButton.onclick = exportCsv;
    messageFormat.onchange = () => {
      const mode = messageFormat.value;
      log.dataset.format = mode;
      if (mode !== 'fields') element('message-heading').textContent = formats[mode].heading;
      render();
    };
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

    function renderPlayback() {
      element('playback').hidden = playback === null;
      const playable = online && !pendingPlayback;
      element('play').disabled = !playable || !['stopped', 'paused'].includes(playback);
      element('pause').disabled = !playable || !['starting', 'playing'].includes(playback);
      const labels = { stopped: 'Stopped', starting: 'Starting…', playing: 'Playing', paused: 'Paused',
        unavailable: 'Audio unavailable', 'accessory-off': 'Accessory power off' };
      const status = pendingPlayback ? 'Sending command…' : playbackError || labels[playback] || '';
      const line = element('playback-status');
      if (line.textContent !== status) line.textContent = status;
    }

    async function sendPlayback(command) {
      const boot = session;
      pendingPlayback = true;
      playbackError = '';
      renderPlayback();
      const controller = new AbortController();
      const timeout = setTimeout(() => controller.abort(), 3000);
      try {
        const response = await fetch('/api/playback', {
          method: 'POST', headers: { 'X-EC-Boot': boot }, body: command, signal: controller.signal,
        });
        if (!response.ok) throw new Error('Playback command rejected');
      } catch {
        if (boot === session) playbackError = 'Could not confirm command. Check the connection and try again.';
      } finally {
        clearTimeout(timeout);
        pendingPlayback = false;
        renderPlayback();
      }
    }

    element('play').onclick = () => sendPlayback('play');
    element('pause').onclick = () => sendPlayback('pause');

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
        const nextPlayback = page.playback ?? null;
        if (nextPlayback !== playback || session !== page.session) playbackError = '';
        playback = nextPlayback;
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
