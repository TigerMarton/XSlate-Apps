// Daybook Web UI Companion Plugin for XSlate
// Reads and writes /.crosspoint/app-data/daybook/{events,tasks,feeds}.txt
(function () {
  const BASE = '/.crosspoint/app-data/daybook';
  const LISTS = ['General', 'Work', 'Personal', 'Shopping'];

  async function readText(file) {
    try {
      const r = await fetch('/download?path=' + encodeURIComponent(BASE + '/' + file));
      if (!r.ok) return '';
      return await r.text();
    } catch (e) {
      return '';
    }
  }

  async function writeText(api, file, text) {
    // Prefer standard /upload endpoint so /.crosspoint/app-data/daybook is created if needed
    const fd = new FormData();
    fd.append('file', new Blob([text], { type: 'text/plain' }), file);
    const r = await fetch('/upload?path=' + encodeURIComponent(BASE), { method: 'POST', body: fd });
    if (!r.ok && api && typeof api.writeFile === 'function') {
      await api.writeFile(BASE + '/' + file, text);
    }
  }

  function esc(s) {
    return String(s || '').replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
  }

  window.CrossPoint.registerPlugin(async function (container, api) {
    let feeds = [];
    let events = [];
    let tasks = [];
    let statusMsg = '';

    async function loadAll() {
      const fRaw = await readText('feeds.txt');
      feeds = fRaw.split(/\r?\n/).filter(Boolean).map(line => {
        const idx = line.indexOf('\t');
        return idx >= 0 ? { name: line.slice(0, idx), url: line.slice(idx + 1) } : { name: 'Calendar', url: line };
      });

      const eRaw = await readText('events.txt');
      events = eRaw.split(/\r?\n/).filter(Boolean).map(line => {
        const p = line.split('\t');
        return p.length >= 4 ? { ymd: p[0], hhmm: p[1], rep: p[2], title: p.slice(3).join(' ') } : null;
      }).filter(Boolean);

      const tRaw = await readText('tasks.txt');
      tasks = tRaw.split(/\r?\n/).filter(Boolean).map(line => {
        const p = line.split('\t');
        return p.length >= 5 ? { list: Number(p[0]) || 0, done: p[1] === '1', star: p[2] === '1', due: p[3], title: p.slice(4).join(' ') } : null;
      }).filter(Boolean);
    }

    async function saveFeeds() {
      const txt = feeds.map(f => f.name.replace(/\t/g, ' ') + '\t' + f.url.trim()).join('\n') + (feeds.length ? '\n' : '');
      await writeText(api, 'feeds.txt', txt);
    }

    async function saveEvents() {
      const txt = events.map(e => [e.ymd, e.hhmm, e.rep, e.title.replace(/\t/g, ' ')].join('\t')).join('\n') + (events.length ? '\n' : '');
      await writeText(api, 'events.txt', txt);
    }

    async function saveTasks() {
      const txt = tasks.map(t => [t.list, t.done ? 1 : 0, t.star ? 1 : 0, t.due || 0, t.title.replace(/\t/g, ' ')].join('\t')).join('\n') + (tasks.length ? '\n' : '');
      await writeText(api, 'tasks.txt', txt);
    }

    function render() {
      const today = new Date().toISOString().slice(0, 10);
      container.innerHTML = `
        <h2>Daybook Calendar &amp; To-Do</h2>
        <p style="opacity:0.8">Add Google Calendar (Secret iCal) or Apple iCloud (Public Calendar) <code>.ics</code> feeds, or edit events &amp; tasks from your browser.</p>
        ${statusMsg ? `<p style="padding:8px 12px;border:1px solid currentColor;border-radius:6px"><b>${esc(statusMsg)}</b></p>` : ''}

        <h3>1. Google &amp; iCloud Calendar Feeds (.ics)</h3>
        <div style="display:flex;flex-wrap:wrap;gap:8px;margin-bottom:10px">
          <input id="db-feed-name" placeholder="Name (e.g. Personal)" style="flex:1;min-width:120px;padding:8px" />
          <input id="db-feed-url" placeholder="https://... or webcal://..." style="flex:2;min-width:220px;padding:8px" />
          <button id="db-add-feed" class="btn">Add Feed</button>
        </div>
        <ul style="list-style:none;padding:0;margin:0 0 18px">
          ${feeds.length === 0 ? '<li style="opacity:0.7">No feeds added yet.</li>' : feeds.map((f, i) => `
            <li style="display:flex;align-items:center;gap:8px;padding:6px 0;border-bottom:1px solid var(--border-color)">
              <span style="flex:1;overflow:hidden;text-overflow:ellipsis"><b>${esc(f.name)}</b><br><small>${esc(f.url)}</small></span>
              <button data-del-feed="${i}" class="btn">Remove</button>
            </li>`).join('')}
        </ul>

        <h3>2. Quick Add Event</h3>
        <div style="display:flex;flex-wrap:wrap;gap:8px;margin-bottom:10px">
          <input id="db-ev-date" type="date" value="${today}" style="padding:8px" />
          <input id="db-ev-time" type="time" style="padding:8px" />
          <input id="db-ev-title" placeholder="Event title" style="flex:2;min-width:180px;padding:8px" />
          <button id="db-add-ev" class="btn">Add Event</button>
        </div>
        <ul style="list-style:none;padding:0;margin:0 0 18px">
          ${events.slice(-8).reverse().map((e, ri) => {
            const idx = events.length - 1 - ri;
            return `<li style="display:flex;align-items:center;gap:8px;padding:4px 0;border-bottom:1px solid var(--border-color)">
              <span style="flex:1"><code>${esc(e.ymd)}</code> ${e.hhmm !== '-1' ? esc(e.hhmm) : 'All-day'} — <b>${esc(e.title)}</b></span>
              <button data-del-ev="${idx}" class="btn">Del</button>
            </li>`;
          }).join('')}
        </ul>

        <h3>3. Quick Add To-Do Task</h3>
        <div style="display:flex;flex-wrap:wrap;gap:8px;margin-bottom:10px">
          <select id="db-tk-list" style="padding:8px">${LISTS.map((n, i) => `<option value="${i}">${n}</option>`).join('')}</select>
          <input id="db-tk-title" placeholder="Task title" style="flex:2;min-width:180px;padding:8px" />
          <button id="db-add-tk" class="btn">Add Task</button>
        </div>
        <ul style="list-style:none;padding:0;margin:0">
          ${tasks.slice(-10).reverse().map((t, ri) => {
            const idx = tasks.length - 1 - ri;
            return `<li style="display:flex;align-items:center;gap:8px;padding:4px 0;border-bottom:1px solid var(--border-color)">
              <span style="flex:1">[${esc(LISTS[t.list] || 'General')}] ${t.done ? '<s>' + esc(t.title) + '</s>' : esc(t.title)}</span>
              <button data-del-tk="${idx}" class="btn">Del</button>
            </li>`;
          }).join('')}
        </ul>
      `;

      container.querySelector('#db-add-feed').onclick = async () => {
        const name = (container.querySelector('#db-feed-name').value || 'Calendar').trim();
        let url = (container.querySelector('#db-feed-url').value || '').trim();
        if (!url) return;
        if (url.startsWith('webcal://')) url = 'https://' + url.slice(9);
        feeds.push({ name, url });
        await saveFeeds();
        statusMsg = 'Saved feed! Open Daybook -> FEEDS -> SYNC FEEDS on your XSlate.';
        render();
      };
      container.querySelectorAll('[data-del-feed]').forEach(btn => {
        btn.onclick = async () => {
          feeds.splice(Number(btn.dataset.delFeed), 1);
          await saveFeeds();
          statusMsg = 'Removed feed.';
          render();
        };
      });
      container.querySelector('#db-add-ev').onclick = async () => {
        const d = (container.querySelector('#db-ev-date').value || '').replace(/-/g, '');
        const tm = (container.querySelector('#db-ev-time').value || '').replace(':', '');
        const title = (container.querySelector('#db-ev-title').value || '').trim();
        if (!d || !title) return;
        events.push({ ymd: d, hhmm: tm ? String(Number(tm)) : '-1', rep: '0', title });
        await saveEvents();
        statusMsg = 'Event saved to XSlate.';
        render();
      };
      container.querySelectorAll('[data-del-ev]').forEach(btn => {
        btn.onclick = async () => {
          events.splice(Number(btn.dataset.delEv), 1);
          await saveEvents();
          statusMsg = 'Deleted event.';
          render();
        };
      });
      container.querySelector('#db-add-tk').onclick = async () => {
        const list = Number(container.querySelector('#db-tk-list').value) || 0;
        const title = (container.querySelector('#db-tk-title').value || '').trim();
        if (!title) return;
        tasks.push({ list, done: false, star: false, due: '0', title });
        await saveTasks();
        statusMsg = 'Task saved to XSlate.';
        render();
      };
      container.querySelectorAll('[data-del-tk]').forEach(btn => {
        btn.onclick = async () => {
          tasks.splice(Number(btn.dataset.delTk), 1);
          await saveTasks();
          statusMsg = 'Deleted task.';
          render();
        };
      });
    }

    await loadAll();
    render();
  });
})();
