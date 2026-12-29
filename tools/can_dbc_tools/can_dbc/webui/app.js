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
  if (res.state && (!state || state.path !== res.state.path || state.fresh !== res.state.fresh)) {
    $("#hwUds").value = "auto";
    $("#rxBudget").value = String(res.state.rxBudget);
    $("#hwChannel").value = "";
    $("#hwDirection").value = "";
    $("#hwSearch").value = "";
  }
  if (res.state) render(res.state);
  if (activeTab === "hardware" && !res.showPreview) await loadHardware();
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
    <td class="name-cell">${esc(f.name)}${f.requestLatest ? " · 最新状态加发" : ""}${f.alternatePeriod ? ` · 可切换 ${f.alternatePeriod} ms` : ""}</td>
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

let hwData = null;

function controllerFields(port) {
  if (!state.hardwareProfile || !port.controller) return "";
  const labels = {
    baud: "波特率", sample_point: "目标采样点",
    tx_mailboxes: "TX 邮箱数", irq_priority: "中断优先级"
  };
  const index = state.buses.findIndex(b => b.channel === port.channel);
  const fields = Object.entries(labels).map(([key, label]) => {
    const choices = state.controllerOptions[key].map(value => {
      let text = String(value);
      if (key === "baud") text = value / 1000 + " kbit/s";
      if (key === "sample_point") text = value / 100 + "%";
      if (key === "irq_priority") text += value === 2 ? " · 普通" : " · 低";
      const selected = port.controller[key] === value ? " selected" : "";
      return `<option value="${value}"${selected}>${text}</option>`;
    }).join("");
    return `<label>${label}<select class="select" data-bus="${index}" data-controller="${key}"
      aria-label="CAN${port.channel} ${label}">${choices}</select></label>`;
  });
  const pin = ["PTC1", "PTE13", "PTE23", "PTE0"][port.channel];
  return `<div class="hw-controller">${fields.join("")}
    <span title="板级固定接线，低电平正常，高电平待机">STB · ${pin}（固定）</span></div>`;
}


function stackSummary(port, probe) {
  const cfg = port.stack;
  if (!cfg) return "";
  let nm = "无 NM";
  if (cfg.nm) {
    const hex = n => "0x" + n.toString(16).toUpperCase();
    const rx = probe?.rows.find(row => row.nm && row.direction === "rx");
    const slot = rx?.mailbox == null ? "未分配" : "MB" + rx.mailbox;
    nm = `台架 NM · RX ${hex(cfg.nm.rx_id)} (${slot}) · TX ${hex(cfg.nm.tx_id)} · ${cfg.nm.cycle_ms} ms`;
  }
  return `<div class="hw-stack">TJA1042 · CanSM ${cfg.stop_budget_ms} ms · ComM ${cfg.probe_user}　${nm}
    <button class="btn" data-stack="${port.channel}">配置通信栈</button></div>`;
}

function editStack(port) {
  const dialog = $("#stackEditor");
  const form = $("#stackForm");
  const cfg = port.stack;
  const index = state.buses.findIndex(b => b.channel === port.channel);
  const field = (key, label, value) => `<label>${label}<input name="${key}" required
    pattern="(0[xX][0-9a-fA-F]+|[0-9]+)" value="${value}"></label>`;
  const hex = n => "0x" + n.toString(16).toUpperCase();
  $("#stackTitle").textContent = "CAN" + port.channel + " · 受管通信配置";
  $("#stackError").textContent = "";
  let html = `<p>CanTrcv · TJA1042　STB ${["PTC1","PTE13"][port.channel]} 固定，高电平待机。</p>
    <fieldset><legend>CanSM / ComM</legend><div class="stack-grid">
    ${field("stop_budget_ms", "停机事务超时 (ms)", cfg.stop_budget_ms)}
    <label>受管探针请求用户<select name="probe_user"><option>APP</option><option>POWER</option></select></label>
    </div></fieldset>`;
  if (cfg.nm) {
    const labels = {rx_id:"对端 RX ID", tx_id:"本机 TX ID", local_node:"本机节点号", peer_node:"对端节点号",
      cycle_ms:"发送周期 (ms)", repeat_ms:"重复窗口 (ms)", quiet_ms:"静默时间 (ms)", prepare_ms:"准备时间 (ms)"};
    html += '<fieldset><legend>CanNm · 标准帧 / DLC 8</legend><div class="stack-grid">' +
      Object.entries(labels).map(([k, label]) => field(k, label, k.endsWith("_ms") ? cfg.nm[k] : hex(cfg.nm[k]))).join("") +
      '</div></fieldset><p>NM 仅在 NM 探针构建中启用。应用时会同时检查报文冲突、硬件邮箱与 CanIf 路由。</p>';
  } else {
    html += "<p>当前通道不参与 NM。收发与滤波仍由 DBC 配置。</p>";
  }
  $("#stackFields").innerHTML = html;
  form.elements.probe_user.value = cfg.probe_user;
  $("#stackCancel").onclick = () => dialog.close();
  form.onsubmit = e => {
    e.preventDefault();
    const data = new FormData(form);
    const values = {transceiver:cfg.transceiver, probe_user:data.get("probe_user"),
      stop_budget_ms:Number(data.get("stop_budget_ms"))};
    if (cfg.nm) values.nm = Object.fromEntries(Object.keys(cfg.nm).map(k => [k, Number(data.get(k))]));
    enqueue(async () => {
      const reply = await call("set_stack", index, values);
      if (!reply) return;
      if (reply.state.status.error) {
        $("#stackError").textContent = reply.state.status.text;
        return;
      }
      dialog.close();
      await applyReply(reply);
    });
  };
  dialog.showModal();
}

/* Hold the command queue until the review closes; no project actions can
   overtake this decision. The backend also rechecks the audited inputs. */
function reviewDbc(audit) {
  const dialog = $("#dbcReview");
  const apply = $("#dbcReviewApply");
  const cancel = $("#dbcReviewCancel");
  const errors = audit.errors || [];
  const changes = audit.changes || [];
  $("#dbcReviewSource").textContent =
    `CAN${audit.channel} / ${audit.node}\n${audit.oldPath} → ${audit.path}`;
  const summary = $("#dbcReviewSummary");
  summary.textContent = audit.samePath
    ? "同一路径无法确认磁盘文件的历史版本。请保留旧版 DBC，以不同路径选择新版文件进行比较。"
    : `${changes.length} 项差异。请核对物理含义、线格式、发送时序与业务映射；校验通过仅说明可生成，不代表新旧行为等价。`;
  if (errors.length) summary.textContent += " 存在阻塞问题，当前替换不会应用。";
  const errorList = $("#dbcReviewErrors");
  errorList.replaceChildren();
  for (const error of errors) {
    const li = document.createElement("li");
    li.textContent = error;
    errorList.append(li);
  }

  const rows = $("#dbcReviewRows");
  rows.replaceChildren();
  const format = value => {
    if (value === null || value === undefined) return "—";
    return typeof value === "string" ? value : JSON.stringify(value);
  };
  const categories = {wire:"线格式 wire", contract:"语义 contract"};
  const fields = {
    frame_id:"帧 ID", extended:"扩展帧", dlc:"数据长度", start:"起始位",
    byte_order:"字节序", senders:"发送节点", dbc_direction:"DBC 方向",
    direction:"实际方向", dbc_period_ms:"DBC 周期", period_ms:"实际周期",
    length:"位长度", signed:"符号类型", float:"浮点类型", scale:"缩放",
    offset:"偏移", unit:"单位", minimum:"最小值", maximum:"最大值",
    choices:"枚举含义", receivers:"接收节点", presence:"存在性",
    raw_initial:"原始初值", raw_invalid:"原始无效值"
  };
  for (const change of changes) {
    const row = document.createElement("tr");
    const category = categories[change.category] || change.category;
    const field = fields[change.field] ? fields[change.field] + " " + change.field : change.field;
    for (const value of [category, change.subject, field,
      change.before, change.after, (change.affected || []).join("\n")]) {
      const cell = document.createElement("td");
      cell.textContent = format(value);
      row.append(cell);
    }
    rows.append(row);
  }
  const check = $("#dbcReviewConfirm");
  $("#dbcReviewConfirmBox").hidden = !audit.requiresMappingReview;
  check.checked = false;
  const blocked = !!errors.length || !!audit.samePath || !audit.token;
  const syncApply = () => {
    apply.disabled = blocked || (!!audit.requiresMappingReview && !check.checked);
  };
  check.onchange = syncApply;
  syncApply();
  dialog.returnValue = "";
  return new Promise(resolve => {
    const finish = accepted => {
      resolve({accepted, mappingReviewed:check.checked});
      dialog.close();
    };
    cancel.onclick = () => finish(false);
    apply.onclick = () => {
      if (!apply.disabled) finish(true);
    };
    dialog.oncancel = event => {
      event.preventDefault();
      finish(false);
    };
    dialog.onclose = () => {
      if (!dialog.open) resolve({accepted:false, mappingReviewed:false});
    };
    dialog.showModal();
  });
}

async function replaceDbc() {
  const index = state.selectedBus;
  const reply = await call("replace_dbc", index);
  if (!reply) return;
  if (!reply.audit) {
    if (reply.state) await applyReply(reply);
    return;
  }
  const decision = await reviewDbc(reply.audit);
  if (decision.accepted) {
    await applyReply(await call("accept_dbc", index, reply.audit.path, reply.audit.token,
      decision.mappingReviewed));
  }
}

async function loadHardware() {
  hwData = null;
  $("#applyBudget").disabled = true;
  $("#hwMode").textContent = "";
  const area = $("#hardwareResult");
  $("#exportHardware").disabled = true;
  area.textContent = "正在核对通道和过滤规则…";
  const result = await call("hardware", Number($("#rxBudget").value), $("#hwUds").value);
  if (!result || result.error) {
    area.textContent = result?.error || "无法读取硬件预览";
    return;
  }
  hwData = result;
  drawHardware();
}

function drawHardware() {
  if (!hwData) return;
  const result = hwData;
  const area = $("#hardwareResult");
  const channel = $("#hwChannel").value;
  const kind = $("#hwDirection").value;
  const q = $("#hwSearch").value.trim().toLowerCase();
  const product = state.hardwareProfile;
  const editable = ["cvm0146_evb", "evb_body_demo"].includes(product);
  const trial = $("#hwUds").value !== "auto" || result.budget !== state.rxBudget;
  $("#hwMode").textContent = (product || "候选工程") +
    (editable ? " · 工程预算 " + state.rxBudget : "") +
    (trial || !product ? " · 临时试算" : " · 工程配置") + (state.dirty ? " · 未保存" : "");
  $("#applyBudget").disabled = !editable || !result.valid ||
    $("#hwUds").value !== "auto" || result.budget === state.rxBudget;
  const hex = (n) => "0x" + n.toString(16).toUpperCase();
  const note = result.diagnostics ? "已纳入 CAN0 诊断" : "仅 DBC，未计入诊断";
  const scope = result.probe ? " · 下表为普通矩阵，NM 台架邮箱按工程预算单列" : "";
  let html = '<div class="hw-note">' + note + scope + ' · IDE / RTR 分开匹配 · 点击报文编辑方向与时序 · 候选导出不改工程</div>';
  if (trial && product) {
    html += '<div class="hw-trial">仅预算和诊断为试算。控制器参数直接修改工程草稿。</div>';
  }
  if (result.productError) {
    html += '<div class="hw-error" role="alert">正式硬件配置未通过 · ' + esc(result.productError) + '</div>';
  }
  if (!result.valid) {
    const failed = result.ports.filter(p => p.error).map(p => "CAN" + p.channel);
    html += `<div class="hw-error">预算不足 · ${failed.join("、")} 未分配 RX 邮箱，请增加预算。</div>`;
  }
  for (const port of result.ports) {
    if (channel !== "" && Number(channel) !== port.channel) continue;
    if (!port.configured && channel === "") continue;
    const summary = port.configured
      ? `RX ${port.rx}　TX ${port.tx}　过滤规则 ${port.rules} / ${result.budget}`
      : "未配置";
    const node = state.buses.find(b => b.channel === port.channel)?.node || "";
    const txLast = 15 + (port.controller?.tx_mailboxes || 16);
    const slots = Array.from({length: 16}, (_, i) => {
      const ids = port.rows.filter(r => r.mailbox === i).map(r => hex(r.id));
      const cls = i >= result.budget ? "outside" : ids.length > 1 ? "merged" : ids.length ? "used" : "";
      const tip = ids.join(" / ") || (cls ? "超出预算" : "空闲");
      return `<button class="hw-slot ${cls}" data-mb="MB${i}" title="MB${i} · ${tip}" ${ids.length ? "" : "disabled"}>${i}</button>`;
    }).join("");
    html += `<div class="hw-title" id="hwPort${port.channel}">CAN${port.channel}　${esc(node)}　${summary}</div>`;
    html += controllerFields(port) + stackSummary(port, result.probe);
    if (port.configured && !port.error) html += `<div class="hw-strip" data-channel="${port.channel}">RX MB ${slots}<span>TX 16–${txLast} 共享</span></div>`;
    if (port.error) html += `<div class="hw-error">${esc(port.error)}</div>`;
    if (!port.rows.length) continue;
    html += '<table class="table signal-table"><thead><tr><th>方向</th><th>CAN ID</th><th>格式</th><th>DLC</th><th>报文</th><th>硬件邮箱</th><th>基值 / 掩码</th><th>来源</th></tr></thead><tbody>';
    for (const r of port.rows) {
      const rx = r.direction === "rx";
      const mb = rx ? (r.mailbox == null ? "未分配" : "MB" + r.mailbox) : `MB16–${txLast} 共享`;
      const shared = rx && r.mailbox != null && port.rows.some(other => other !== r && other.mailbox === r.mailbox);
      if (kind === "diag" && !r.exclusive) continue;
      if (kind === "shared" && !shared) continue;
      if ((kind === "rx" || kind === "tx") && r.direction !== kind) continue;
      if (q && !(/^mb\d+$/.test(q) ? mb.toLowerCase() === q :
          [hex(r.id), r.name, mb, r.source].join(" ").toLowerCase().includes(q))) continue;
      const label = r.exclusive ? "UDS · " + esc(r.name) :
        `<button type="button" class="hw-link" data-channel="${port.channel}" data-name="${esc(r.name)}">${esc(r.name)}</button>`;
      const rule = rx ? hex(r.base) + " / " + hex(r.mask) : "—";
      html += `<tr><td>${rx ? "RX" : "TX"}</td><td class="mono">${hex(r.id)}</td>
        <td>${r.extended ? "EXT" : "STD"}</td><td>${esc(r.dlc)}</td><td>${label}</td>
        <td>${mb}${shared ? " · 合并" : ""}</td><td class="mono">${rule}</td><td>${esc(r.source)}</td></tr>`;
    }
    html += "</tbody></table>";
  }
  area.innerHTML = html;
  for (const body of $$("tbody", area)) {
    if (!body.rows.length) body.innerHTML = '<tr><td colspan="8" class="muted">本通道没有匹配的报文</td></tr>';
  }
  area.scrollTop = 0;
  $("#exportHardware").disabled = !result.valid;
}

function setTab(tab) {
  activeTab = tab;
  $(".editor").classList.toggle("hw-active", tab === "hardware");
  $$(".tab").forEach((b) => b.classList.toggle("active", b.dataset.tab === tab));
  $("#signalsPane").classList.toggle("hidden", tab !== "signals");
  $("#hardwarePane").classList.toggle("hidden", tab !== "hardware");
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
  $("#replaceDbc").addEventListener("click", () => {
    const button = $("#replaceDbc");
    if (button.disabled) return;
    button.disabled = true;
    enqueue(async () => {
      try {
        await replaceDbc();
      } finally {
        button.disabled = false;
      }
    });
  });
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

  for (let n = 16; n >= 1; --n) $("#rxBudget").add(new Option(String(n), String(n)));
  $("#exportHardware").addEventListener("click", () => enqueue(async () => {
    const result = await call("export_hardware", Number($("#rxBudget").value), $("#hwUds").value);
    if (result?.error) showLocalStatus(result.error, true);
    if (result?.folder) showLocalStatus("已导出 4 个候选文件 · " + result.folder, false);
  }));
  for (const id of ["#hwChannel", "#hwDirection", "#hwSearch"]) {
    $(id).addEventListener("input", drawHardware);
  }
  $("#applyBudget").addEventListener("click", () => {
    const budget = Number($("#rxBudget").value);
    enqueue(async () => applyReply(await call("apply_rx_budget", budget)));
  });
  $("#resetBudget").addEventListener("click", () => enqueue(async () => {
    $("#rxBudget").value = String(state.rxBudget);
    $("#hwUds").value = "auto";
    await loadHardware();
  }));
  $("#hardwareResult").addEventListener("change", (e) => {
    const field = e.target.closest("select[data-controller]");
    if (!field) return;
    const args = [Number(field.dataset.bus), field.dataset.controller, Number(field.value)];
    enqueue(async () => applyReply(await call("set_controller", ...args)));
  });
  $("#hardwareResult").addEventListener("click", (e) => {
    const button = e.target.closest("button");
    if (!button) return;
    if (button.dataset.stack !== undefined) {
      editStack(hwData.ports.find(p => p.channel === Number(button.dataset.stack)));
      return;
    }
    if (button.dataset.mb) {
      $("#hwChannel").value = button.parentElement.dataset.channel;
      $("#hwDirection").value = "rx";
      $("#hwSearch").value = button.dataset.mb;
      drawHardware();
      return;
    }
    const index = state.buses.findIndex(b => b.channel === Number(button.dataset.channel));
    if (index < 0) return;
    enqueue(async () => {
      $("#filter").value = "";
      await applyReply(await call("select_bus", index));
      selectMessage(button.dataset.name);
      const row = $("#messageRows .selected");
      row?.scrollIntoView({block: "nearest"});
      row?.querySelector("select")?.focus({preventScroll: true});
    });
  });
  for (const sel of ["#rxBudget", "#hwUds"]) {
    $(sel).addEventListener("change", () => enqueue(loadHardware));
  }
  $$(".tab").forEach((btn) => btn.addEventListener("click", () => enqueue(async () => {
    if (activeTab === btn.dataset.tab) return;
    setTab(btn.dataset.tab);
    if (activeTab === "hardware") await loadHardware();
    if (activeTab === "preview") await loadPreview();
  })));

  $("#previewFile").addEventListener("change", (e) => {
    preview.name = e.target.value;
    renderPreview();
  });

  window.addEventListener("keydown", (e) => {
    if (document.querySelector("dialog[open]")) {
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
