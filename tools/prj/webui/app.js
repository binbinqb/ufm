const el = id => document.getElementById(id);
let mode = "new";
let plan = null;
let tab = "files";
let revision = 0;
let timer;
let busy = false;
let catalog = [];
let chosen = new Set();
let required = [];
let pinCatalog = [];
let pinOrder = "lqfp";
let pinDraft = [];
let pinCurrent = null;

function currentName() {
  return mode === "new" ? el("name").value : el("projects").value;
}

function message(text, error = false) {
  el("status").textContent = text;
  el("status").classList.toggle("error", error);
}

function item(text, label = "", group = false) {
  const row = document.createElement("div");
  row.className = group ? "item group" : "item";
  row.textContent = text;
  if (label) {
    const state = document.createElement("small");
    state.textContent = label;
    if (label === "新建" || label === "更新") state.className = "newfile";
    row.append(state);
  }
  el("tree").append(row);
}

function render() {
  el("files").classList.toggle("selected", tab === "files");
  el("sources").classList.toggle("selected", tab === "sources");
  el("tree").replaceChildren();
  if (!plan) return;
  if (tab === "sources") {
    for (const [title, paths] of Object.entries(plan.groups)) {
      item(title, String(paths.length), true);
      for (const path of paths) item(path);
    }
    return;
  }
  const paths = [...plan.created, ...plan.managed].sort();
  for (const path of paths) {
    let label = "不变";
    if (mode === "new") label = "新建";
    else if (plan.changed.includes(path)) label = "更新";
    item(path, label);
  }
  for (const path of plan.can_files || []) item(path, "CAN 工具");
  if (mode === "refresh") item("src/ · board/ · config/", "保留", true);
}

function enabledOptions() {
  if (mode !== "new") return null;
  return catalog.filter(item => chosen.has(item.key)).map(item => item.option);
}

function showModules() {
  const paired = mode === "new" ? el("role").value.startsWith("cvm0146_") : plan?.paired;
  const box = el("modules");
  box.replaceChildren();
  for (const item of catalog) {
    const row = document.createElement("label");
    row.className = "mod";
    const input = document.createElement("input");
    input.type = "checkbox";
    const fixed = paired && required.includes(item.key);
    input.checked = fixed || chosen.has(item.key);
    input.disabled = busy || (paired && item.key !== "crc");
    input.onchange = async () => {
      if (busy) return;
      if (mode === "new") {
        if (input.checked) chosen.add(item.key);
        else chosen.delete(item.key);
        schedule();
      } else {
        const result = await pywebview.api.set_option(currentName(), item.option, input.checked ? "y" : "n");
        if (result.error) return message(result.error, true);
        schedule();
      }
    };
    const text = document.createElement("span");
    text.textContent = fixed ? item.name.replace("（独立工程）", "") + "（必选）" : item.name;
    row.append(input, text);
    box.append(row);
  }
}

function showRole() {
  const hints = {
    cvm0146: "独立冷启动，占用完整 Flash。",
    cvm0146_bootloader: "EVB 可写 Boot · CAN0 免按键升级、S2 恢复、PFlash 擦写。不会自动下载。",
    cvm0146_app: "继承 Boot 时钟，需配套引导程序启动。"
  };
  const role = el("role").value;
  el("bootHint").textContent = plan && !plan.paired && role !== "cvm0146"
    ? "旧版启动模板，刷新不会增加升级功能。" : hints[role] || "";
}

function schedule(delay = 0) {
  clearTimeout(timer);
  if (mode === "refresh") el("role").value = "";
  showRole();
  el("flash").textContent = "—";
  revision++;
  plan = null;
  render();
  el("generate").hidden = false;
  el("generate").disabled = true;
  el("keil").hidden = el("folder").hidden = true;
  el("path").textContent = el("sizes").textContent = "—";
  message("正在检查…");
  timer = setTimeout(preview, delay, revision);
}

async function preview(ticket) {
  const name = currentName();
  if (!name) {
    message(mode === "new" ? "请输入工程名称" : "尚无标准工程，请先新建。");
    return;
  }
  try {
    const result = await pywebview.api.preview(name, mode, el("role").value, enabledOptions());
    if (ticket !== revision) return;
    if (result.error) return message(result.error, true);
    plan = result;
    chosen = new Set(plan.modules);
    showModules();
    el("role").value = plan.role;
    el("flash").textContent = plan.flash;
    showRole();
    el("path").textContent = plan.path;
    el("sizes").textContent = plan.stack + " B / " + plan.heap + " B";
    render();
    const count = plan.created.length + plan.changed.length;
    el("generate").disabled = count === 0;
    el("generate").hidden = count === 0;
    el("folder").hidden = mode === "new";
    el("keil").hidden = count !== 0;
    message(count ? "检查通过，" + count + " 个文件待写入" : "检查通过，工程已是最新");
  } catch (error) {
    if (ticket === revision) message(String(error), true);
  }
}

async function switchMode(next, selected = "") {
  if (busy) return;
  mode = next;
  const creating = mode === "new";
  const isPins = mode === "pins";
  el("new").classList.toggle("active", creating);
  el("refresh").classList.toggle("active", mode === "refresh");
  el("pins").classList.toggle("active", isPins);
  document.body.classList.toggle("pinmode", isPins);
  el("title").textContent = isPins ? "板级引脚" : (creating ? "新建工程" : "已有工程");
  if (isPins) {
    el("nameLabel").textContent = "选择标准工程";
    el("nameLabel").htmlFor = "projects";
    el("name").hidden = true;
    el("projects").hidden = false;
    el("role").disabled = true;
    revision++;
    clearTimeout(timer);
    el("folder").hidden = el("keil").hidden = el("generate").hidden = true;
    const state = await pywebview.api.workspace();
    if (mode !== next) return;
    el("root").textContent = state.path;
    el("projects").replaceChildren();
    for (const name of state.projects) el("projects").add(new Option(name, name));
    if (selected) el("projects").value = selected;
    return loadPins();
  }
  el("nameLabel").textContent = creating ? "工程名称" : "选择标准工程";
  el("nameLabel").htmlFor = creating ? "name" : "projects";
  el("nameLabel").textContent = creating ? "工程名称" : "选择标准工程";
  el("nameLabel").htmlFor = creating ? "name" : "projects";
  el("role").disabled = !creating;
  if (creating && !el("role").value) el("role").value = "cvm0146";
  el("name").hidden = !creating;
  el("projects").hidden = creating;
  el("hint").textContent = creating ? "字母开头，支持数字和下划线，最多 48 位。" : "只列出本工作区内的标准工程。";
  el("notice").textContent = creating ? "创建后，业务代码和板级文件由你维护。" : "只刷新生成文件，保留源码、配置和调试设置。";
  el("generate").textContent = creating ? "生成工程" : "刷新工程";
  el("generate").disabled = true;
  revision++;
  clearTimeout(timer);
  el("folder").hidden = el("keil").hidden = true;
  const state = await pywebview.api.workspace();
  if (mode !== next) return;
  el("root").textContent = state.path;
  el("projects").replaceChildren();
  for (const name of state.projects) el("projects").add(new Option(name, name));
  if (selected) el("projects").value = selected;
  schedule();
}

async function generate() {
  if (busy || !plan) return;
  const name = currentName();
  busy = true;
  message("正在生成…");
  for (const id of ["generate", "role", "name", "projects", "review"]) el(id).disabled = true;
  showModules();
  try {
    const result = await pywebview.api.generate(name, mode, el("role").value, enabledOptions());
    if (result.error) return message(result.error, true);
    busy = false;
    await switchMode("refresh", name);
  } catch (error) {
    message(String(error), true);
  } finally {
    busy = false;
    el("role").disabled = mode !== "new";
    for (const id of ["name", "projects", "review"]) el(id).disabled = false;
    showModules();
  }
}

async function openResult(kind) {
  const result = await pywebview.api.open_result(currentName(), kind);
  if (result.error) message(result.error, true);
}

async function loadPins() {
  const state = await pywebview.api.pins_catalog(pinOrder);
  if (state.error) return message(state.error, true);
  pinCatalog = state.pins;
  el("sortLqfp").classList.toggle("selected", pinOrder === "lqfp");
  el("sortPort").classList.toggle("selected", pinOrder === "port");
  const name = el("projects").value;
  if (name) {
    const result = await pywebview.api.get_pins(name);
    if (result.error) return message(result.error, true);
    pinDraft = result.pins || [];
  } else pinDraft = [];
  pinCurrent = null;
  renderPinList();
  renderPinSelection();
  message("点击左侧引脚，选择复用功能后加入配置");
}

function renderPinList() {
  const box = el("pinList");
  box.replaceChildren();
  const used = new Map(pinDraft.map(item => [item.pin, item]));
  for (const pin of pinCatalog) {
    const row = document.createElement("div");
    row.className = "pinrow" + (pinCurrent === pin.lqfp ? " active" : "") + (used.has(pin.pin) ? " used" : "");
    const idx = document.createElement("span");
    idx.textContent = pin.lqfp;
    const name = document.createElement("strong");
    name.textContent = pin.pin;
    const fn = document.createElement("small");
    fn.className = "pinfn";
    fn.textContent = used.has(pin.pin) ? "已选 " + used.get(pin.pin).mux : pin.functions.join(" / ");
    const def = document.createElement("small");
    def.textContent = pin.default === "DISABLED" ? "" : pin.default;
    row.append(idx, name, fn, def);
    row.onclick = () => selectPin(pin.lqfp);
    box.append(row);
  }
}

function selectPin(lqfp) {
  const pin = pinCatalog.find(item => item.lqfp === lqfp);
  if (!pin) return;
  pinCurrent = lqfp;
  const saved = pinDraft.find(item => item.pin === pin.pin);
  const detail = el("pinDetail");
  detail.replaceChildren();
  for (const [key, value] of [["LQFP 序号", pin.lqfp], ["引脚", pin.pin],
                              ["DEFAULT", pin.default || "-"], ["PAD", pin.pad || "-"]]) {
    const dt = document.createElement("dt"); dt.textContent = key;
    const dd = document.createElement("dd"); dd.textContent = String(value);
    detail.append(dt, dd);
  }
  const mux = el("pinMux");
  mux.replaceChildren();
  for (const value of [pin.pin + " (GPIO)"] .concat(pin.functions)) {
    const raw = value === pin.pin + " (GPIO)" ? pin.pin : value;
    mux.add(new Option(value, raw));
  }
  if (saved) mux.value = saved.mux;
  el("pinAlias").value = saved ? saved.alias : "";
  el("pinInit").value = saved ? saved.init : "";
  renderPinList();
}

function renderPinSelection() {
  const box = el("pinSelected");
  box.replaceChildren();
  el("pinCount").textContent = pinDraft.length;
  for (const item of pinDraft) {
    const row = document.createElement("div");
    row.className = "selrow";
    row.textContent = item.lqfp + " · " + item.pin + " → " + item.mux +
      (item.alias ? " [" + item.alias + "]" : "") + (item.init ? " =" + item.init : "");
    box.append(row);
  }
  pywebview.api.pins_text(pinDraft, "define").then(result => {
    el("pinText").value = result.text || result.error || "";
  });
}

window.addEventListener("pywebviewready", async () => {
  const state = await pywebview.api.catalog();
  catalog = state.modules;
  required = state.required;
  showModules();
  el("new").onclick = () => switchMode("new");
  el("refresh").onclick = () => switchMode("refresh");
  el("pins").onclick = () => switchMode("pins");
  el("projects").onchange = () => { if (mode === "pins") loadPins(); else schedule(); };
  el("sortLqfp").onclick = () => { pinOrder = "lqfp"; loadPins(); };
  el("sortPort").onclick = () => { pinOrder = "port"; loadPins(); };
  el("pinAdd").onclick = () => {
    const pin = pinCatalog.find(item => item.lqfp === pinCurrent);
    if (!pin) return message("请先点击左侧引脚", true);
    const item = {lqfp: pin.lqfp, pin: pin.pin, mux: el("pinMux").value,
                  alias: el("pinAlias").value.trim(), init: el("pinInit").value};
    pinDraft = pinDraft.filter(entry => entry.pin !== pin.pin);
    pinDraft.push(item);
    pinDraft.sort((a, b) => a.lqfp - b.lqfp);
    renderPinList();
    renderPinSelection();
    message("已加入 " + pin.pin + " → " + item.mux + "，可写入配置或复制文本");
  };
  el("pinRemove").onclick = () => {
    const pin = pinCatalog.find(item => item.lqfp === pinCurrent);
    if (!pin) return;
    pinDraft = pinDraft.filter(entry => entry.pin !== pin.pin);
    renderPinList();
    renderPinSelection();
    message("已移除 " + pin.pin);
  };
  el("pinSave").onclick = async () => {
    const name = el("projects").value;
    if (!name) return message("请先选择标准工程", true);
    const result = await pywebview.api.set_pins(name, pinDraft);
    if (result.error) return message(result.error, true);
    await switchMode("refresh", name);
    message("已写入 config/board.json，点击“刷新工程”生成引脚头文件");
  };
  for (const [id, fmt] of [["pinCopyDef", "define"], ["pinCopyTable", "table"]]) {
    el(id).onclick = async () => {
      const result = await pywebview.api.pins_text(pinDraft, fmt);
      if (result.error) return message(result.error, true);
      el("pinText").value = result.text;
      el("pinText").select();
      try { await navigator.clipboard.writeText(result.text); message("已复制到剪贴板"); }
      catch (error) { document.execCommand("copy"); message("已选中文本，可按 Ctrl+C 复制"); }
    };
  }
  el("name").oninput = () => schedule(200);
  el("role").onchange = () => {
    chosen = new Set();
    schedule();
    showModules();
  };
  el("review").onclick = () => schedule();
  el("generate").onclick = generate;
  for (const key of ["files", "sources"]) el(key).onclick = () => { tab = key; render(); };
  for (const key of ["folder", "keil"]) el(key).onclick = () => openResult(key);
  switchMode("new").catch(error => message(String(error), true));
});
