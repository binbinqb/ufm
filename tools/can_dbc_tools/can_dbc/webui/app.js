"use strict";

/* The page is a pure view of the snapshot returned by Session.snapshot().
   Every mutation goes through window.pywebview.api and returns a new snapshot. */

const $ = (sel, root = document) => root.querySelector(sel);
const $$ = (sel, root = document) => Array.from(root.querySelectorAll(sel));

let state = null;
let selectedName = null;
let lastBus = null;
let lastSignalName = null;
let activeTab = "signals";
let preview = { files: {}, name: "" };
let previewToken = 0;
let chain = Promise.resolve();
let started = false;

/* ---------- utilities ---------- */
function esc(value) {
  return String(value).replace(/[&<>"']/g, (c) => (
    { "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]
  ));
}

function fmtNumber(value) {
  return typeof value === "number" ? String(value) : String(value ?? "");
}

function readUint(el) {
  const raw = String(el.value).trim();
  if (!/^\d+$/.test(raw)) return null;
  const value = Number(raw);
  return Number.isInteger(value) && value >= 0 && value <= 65535 ? value : null;
}

/* All API calls run one after another, in the order the DOM events happened.
   That way a change event fired by blur finishes before the click that caused it. */
function enqueue(task) {
  const run = chain.then(task, task);
  chain = run.catch(() => {});
  return run;
}

async function call(method, ...args) {
  try {
    return await window.pywebview.api[method](...args);
  } catch (err) {
    showLocalStatus(err && err.message ? err.message : String(err), true);
    return null;
  }
}

function showLocalStatus(text, error) {
  const el = $("#status");
  el.classList.toggle("error", !!error);
  el.classList.toggle("ok", !error);
  $("#statusText").textContent = text;
  el.title = text;
}

/* ---------- replies ---------- */
async function applyReply(res) {
  if (!res) return;
  const hasFiles = Object.prototype.hasOwnProperty.call(res, "files");
  if (res.state) render(res.state);
  if (hasFiles) {
    setPreviewFiles(res.files);
    if (res.showPreview) setTab("preview");
    return;
  }
  if (res.showPreview) {
    setTab("preview");
    await loadPreview();
    return;
  }
  if (activeTab === "preview") await loadPreview();
}

async function loadPreview() {
  const token = ++previewToken;
  const res = await call("preview");
  if (token !== previewToken || !res) return;
  await applyReply(res);
}

/* ---------- rendering ---------- */
function render(next) {
  state = next;
  if (state.selectedBus !== lastBus) {
    lastBus = state.selectedBus;
    selectedName = null;
  }
  renderHeader();
  renderBusList();
  renderBusForm();
  renderSummary();
  renderMessages();
  renderSignals();
}

function renderHeader() {
  $("#projectName").textContent = state.name;
  $("#projectPath").textContent = state.path;
  $("#projectPath").title = state.path;
  $("#dirtyMark").classList.toggle("hidden", !state.dirty);
  $("#outputDir").value = state.output;
  document.title = (state.dirty ? "● " : "") + state.name + " — CAN DBC 工作台";
  renderStatus(state.status);
}

function renderStatus(status) {
  const el = $("#status");
  el.classList.toggle("error", !!(status && status.error));
  el.classList.toggle("ok", !!(status && !status.error && status.text && status.text !== "就绪"));
  $("#statusText").textContent = status ? status.text : "";
  el.title = status ? status.text : "";
}

function renderBusList() {
  const list = $("#busList");
  const total = state.buses.length;
  $("#busCount").textContent = total ? `${total} 路` : "";
  if (!total) {
    list.innerHTML = '<div class="side-empty">尚无通道</div>';
  } else {
    list.innerHTML = state.buses.map((b, i) => `
      <button class="bus-item${i === state.selectedBus ? " active" : ""}" type="button" data-bus="${i}">
        <span class="bus-top"><span>CAN${b.channel}</span><span class="bus-node">${esc(b.node)}</span></span>
        <span class="bus-file" title="${esc(b.dbc)}">${esc(b.dbcName)}</span>
      </button>`).join("");
  }
  $("#removeDbc").disabled = state.selectedBus < 0;
}

function renderBusForm() {
  const bus = state.selectedBus >= 0 ? state.buses[state.selectedBus] : null;
  const cur = state.current;
  $("#busForm").classList.toggle("hidden", !bus);
  $("#resetMessages").classList.toggle("hidden", !bus);
  $("#noBus").classList.toggle("hidden", !!bus);
  if (!bus) return;
  const channel = $("#busChannel");
  if (channel.options.length !== 4) {
    channel.innerHTML = [0, 1, 2, 3].map((i) => `<option value="${i}">CAN${i}</option>`).join("");
  }
  channel.value = String(bus.channel);
  $("#busEncoding").value = bus.encoding;
  const node = $("#busNode");
  node.innerHTML = ((cur && cur.nodes) || []).map((n) => `<option value="${esc(n)}">${esc(n)}</option>`).join("");
  node.value = bus.node;
  $("#busTimeout").value = bus.timeout_ms;
  $("#busReserved").value = bus.reservedText;
  $("#busFile").textContent = bus.dbcName;
  $("#replaceDbc").title = bus.dbc;
}

function renderSummary() {
  const el = $("#summary");
  const cur = state.current;
  if (state.selectedBus < 0 || !cur) {
    el.innerHTML = '<span class="summary-hint">添加 DBC 文件以开始配置</span>';
    return;
  }
  if (cur.error) {
    el.innerHTML = '<span class="summary-error">当前 DBC 无法解析</span>';
    return;
  }
  const c = cur.counts;
  el.innerHTML = `<span class="total">${cur.frames.length} 条报文</span>
    <span class="chip rx">RX <b>${c.rx}</b></span>
    <span class="chip tx">TX <b>${c.tx}</b></span>
    <span class="chip off">OFF <b>${c.off}</b></span>`;
}

function visibleFrames() {
  const cur = state.current;
  if (!cur || cur.error) return [];
  const q = ($("#filter").value || "").trim().toLowerCase();
  return cur.frames
    .map((f, i) => ({ f, i }))
    .filter(({ f }) => !q || `${f.name} ${f.id}`.toLowerCase().includes(q));
}

function messageRow(f) {
  const dirs = ["rx", "tx", "off"]
    .map((d) => `<option value="${d}"${f.direction === d ? " selected" : ""}>${d}</option>`)
    .join("");
  const selected = f.name === selectedName ? " selected" : "";
  return `<tr data-name="${esc(f.name)}" class="${selected}">
    <td class="name-cell">${esc(f.name)}</td>
    <td class="id-cell">${esc(f.id)}</td>
    <td>${f.extended ? "扩展" : "标准"}</td>
    <td class="num">${f.dlc}</td>
    <td><select class="cell-input" data-key="direction" data-name="${esc(f.name)}" aria-label="${esc(f.name)} 方向">${dirs}</select></td>
    <td class="num"><input class="cell-input" type="number" min="0" max="65535" step="1" value="${f.period}" data-key="period_ms" data-name="${esc(f.name)}" ${f.direction === "tx" ? "" : "disabled"} aria-label="${esc(f.name)} 周期 ms"></td>
    <td class="num"><input class="cell-input" type="number" min="0" max="65535" step="1" value="${f.timeout}" data-key="timeout_ms" data-name="${esc(f.name)}" ${f.direction === "rx" ? "" : "disabled"} aria-label="${esc(f.name)} 超时 ms"></td>
    <td class="num">${f.signalCount}</td>
  </tr>`;
}

function renderMessages() {
  const rows = $("#messageRows");
  const cur = state.current;
  if (state.selectedBus < 0 || !cur) {
    rows.innerHTML = '<tr><td class="empty-cell" colspan="8">添加 DBC 文件以开始配置</td></tr>';
    selectedName = null;
    return;
  }
  if (cur.error) {
    rows.innerHTML = `<tr><td class="empty-cell error" colspan="8">${esc(cur.error)}</td></tr>`;
    selectedName = null;
    return;
  }
  const visible = visibleFrames();
  if (!visible.some(({ f }) => f.name === selectedName)) {
    selectedName = visible.length ? visible[0].f.name : null;
  }
  if (!visible.length) {
    rows.innerHTML = `<tr><td class="empty-cell" colspan="8">${cur.frames.length ? "没有匹配的报文" : "DBC 中没有报文"}</td></tr>`;
    return;
  }
  rows.innerHTML = visible.map(({ f }) => messageRow(f)).join("");
}

function findFrame(name) {
  const cur = state && state.current;
  if (!cur || !cur.frames) return null;
  return cur.frames.find((f) => f.name === name) || null;
}

function renderSignals() {
  const rows = $("#signalRows");
  const frame = selectedName ? findFrame(selectedName) : null;
  if (lastSignalName !== selectedName) {
    lastSignalName = selectedName;
    const scroll = $(".table-scroll");
    if (scroll) scroll.scrollTop = 0;
  }
  if (!frame) {
    const text = state && state.selectedBus >= 0 && state.current && !state.current.error
      ? "选择一条报文查看信号"
      : "暂无信号";
    rows.innerHTML = `<tr><td class="empty-cell" colspan="8">${text}</td></tr>`;
    return;
  }
  if (!frame.signals.length) {
    rows.innerHTML = '<tr><td class="empty-cell" colspan="8">该报文没有信号</td></tr>';
    return;
  }
  rows.innerHTML = frame.signals.map((s) => `<tr>
      <td class="mono">${esc(s.name)}</td>
      <td class="num">${s.start}</td>
      <td class="num">${s.length}</td>
      <td>${esc(s.byteOrder)}</td>
      <td>${esc(s.type)}</td>
      <td class="num">${esc(fmtNumber(s.scale))}</td>
      <td class="num">${esc(fmtNumber(s.offset))}</td>
      <td>${esc(s.unit)}</td>
    </tr>`).join("");
}

function setPreviewFiles(files) {
  preview.files = files && typeof files === "object" ? files : {};
  const names = Object.keys(preview.files);
  if (!preview.name || !names.includes(preview.name)) {
    preview.name = names.includes("dbc_bindings.c") ? "dbc_bindings.c" : (names[0] || "");
  }
  renderPreview();
}

function renderPreview() {
  const names = Object.keys(preview.files).sort();
  const sel = $("#previewFile");
  sel.innerHTML = names.map((n) => `<option value="${esc(n)}">${esc(n)}</option>`).join("");
  sel.disabled = !names.length;
  if (preview.name && names.includes(preview.name)) sel.value = preview.name;
  const has = names.length > 0;
  $(".preview-bar").classList.toggle("hidden", !has);
  $("#code").classList.toggle("hidden", !has);
  $("#previewEmpty").classList.toggle("hidden", has);
  if (has) {
    $("#code").textContent = preview.files[preview.name] || "";
    $("#previewInfo").textContent = `${names.length} 个文件`;
    $("#code").scrollTop = 0;
    $("#code").scrollLeft = 0;
  } else {
    $("#previewInfo").textContent = "";
    const failed = state && state.status && state.status.error;
    $("#previewEmpty").textContent = failed ? state.status.text : "校验通过后可预览生成代码。";
  }
}

function setTab(tab) {
  activeTab = tab;
  $$(".tab").forEach((b) => b.classList.toggle("active", b.dataset.tab === tab));
  $("#signalsPane").classList.toggle("hidden", tab !== "signals");
  $("#previewPane").classList.toggle("hidden", tab !== "preview");
  if (tab !== "preview") previewToken++;
}

function selectMessage(name) {
  if (!name || name === selectedName) return;
  selectedName = name;
  $$("#messageRows tr[data-name]").forEach((tr) => tr.classList.toggle("selected", tr.dataset.name === name));
  renderSignals();
}

function refreshMessageView() {
  if (!state) return;
  renderMessages();
  renderSignals();
}

/* ---------- events ---------- */
function invalidField(el, current, message) {
  el.value = current;
  showLocalStatus(message, true);
}

function bind() {
  $(".toolbar").addEventListener("click", (e) => {
    const btn = e.target.closest("[data-command]");
    if (!btn) return;
    const method = btn.dataset.command;
    enqueue(async () => {
      const res = await call(method);
      if (res) await applyReply(res);
    });
  });

  $("#busList").addEventListener("click", (e) => {
    const item = e.target.closest("[data-bus]");
    if (!item) return;
    const index = Number(item.dataset.bus);
    if (index === state.selectedBus) return;
    enqueue(async () => {
      const res = await call("select_bus", index);
      if (res) await applyReply(res);
    });
  });

  const command = (selector, method, ...args) => {
    $(selector).addEventListener("click", () => enqueue(async () => {
      const res = await call(method, ...args.map((a) => (typeof a === "function" ? a() : a)));
      if (res) await applyReply(res);
    }));
  };
  command("#addDbc", "add_dbc");
  command("#removeDbc", "remove_bus", () => state.selectedBus);
  command("#replaceDbc", "replace_dbc", () => state.selectedBus);
  command("#resetMessages", "reset_messages", () => state.selectedBus);
  command("#browseOutput", "choose_output");

  const setBus = (key, value) => enqueue(async () => {
    const res = await call("set_bus_field", state.selectedBus, key, value);
    if (res) await applyReply(res);
  });
  $("#busChannel").addEventListener("change", (e) => setBus("channel", Number(e.target.value)));
  $("#busEncoding").addEventListener("change", (e) => setBus("encoding", e.target.value));
  $("#busNode").addEventListener("change", (e) => setBus("node", e.target.value));
  $("#busTimeout").addEventListener("change", (e) => {
    const value = readUint(e.target);
    if (value === null) {
      invalidField(e.target, state.buses[state.selectedBus].timeout_ms, "默认超时需为 0..65535 的整数");
      return;
    }
    if (value === state.buses[state.selectedBus].timeout_ms) return;
    setBus("timeout_ms", value);
  });
  $("#busReserved").addEventListener("change", (e) => enqueue(async () => {
    const res = await call("set_reserved", state.selectedBus, e.target.value);
    if (res) await applyReply(res);
  }));
  $("#outputDir").addEventListener("change", (e) => enqueue(async () => {
    const res = await call("set_output", e.target.value);
    if (res) await applyReply(res);
  }));

  $("#filter").addEventListener("input", refreshMessageView);

  $("#messageRows").addEventListener("click", (e) => {
    const tr = e.target.closest("tr[data-name]");
    if (tr) selectMessage(tr.dataset.name);
  });

  $("#messageRows").addEventListener("change", (e) => {
    const el = e.target.closest("[data-key]");
    if (!el) return;
    const name = el.dataset.name;
    const key = el.dataset.key;
    const frame = findFrame(name);
    if (!frame) return;
    let value;
    if (key === "direction") {
      value = el.value;
    } else {
      value = readUint(el);
      if (value === null) {
        invalidField(el, key === "period_ms" ? frame.period : frame.timeout, "周期/超时需为 0..65535 的整数");
        return;
      }
    }
    const currentValue = key === "direction" ? frame.direction : key === "period_ms" ? frame.period : frame.timeout;
    if (value === currentValue) return;
    enqueue(async () => {
      const res = await call("set_message", state.selectedBus, name, key, value);
      if (res) await applyReply(res);
    });
  });

  $$(".tab").forEach((btn) => btn.addEventListener("click", () => enqueue(async () => {
    if (activeTab === btn.dataset.tab) return;
    setTab(btn.dataset.tab);
    if (activeTab === "preview") await loadPreview();
  })));

  $("#previewFile").addEventListener("change", (e) => {
    preview.name = e.target.value;
    renderPreview();
  });

  window.addEventListener("keydown", (e) => {
    if ($("#rte").open) {
      if (e.ctrlKey && ["s", "o"].includes(e.key.toLowerCase())) e.preventDefault();
      return;
    }
    if (!e.ctrlKey || e.altKey) return;
    const key = e.key.toLowerCase();
    if (key === "s") {
      e.preventDefault();
      const method = e.shiftKey ? "save_as" : "save";
      enqueue(async () => {
        const res = await call(method);
        if (res) await applyReply(res);
      });
    } else if (key === "o") {
      e.preventDefault();
      enqueue(async () => {
        const res = await call("open_project");
        if (res) await applyReply(res);
      });
    }
  });
}

function start() {
  if (started) return;
  started = true;
  bind();
  enqueue(async () => {
    const res = await call("state");
    if (res) await applyReply(res);
  });
}

window.addEventListener("pywebviewready", start);
if (window.pywebview && window.pywebview.api) start();
